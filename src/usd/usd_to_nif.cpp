#include "usd/usd_to_nif.h"
#include "gamebryo/nif/nif_object.h"
#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_writer.h"

#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/vt/array.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace lu::assets {

namespace {

// ---------------------------------------------------------------------------
// Little-endian byte emitter for hand-building NIF block payloads. NIF is
// little-endian on every version LU ships (endian flag == 1).
// ---------------------------------------------------------------------------
struct ByteWriter {
    std::vector<uint8_t> bytes;

    void u8(uint8_t v) { bytes.push_back(v); }
    void u16(uint16_t v) { bytes.push_back(v & 0xFF); bytes.push_back((v >> 8) & 0xFF); }
    void u32(uint32_t v) {
        bytes.push_back(v & 0xFF);
        bytes.push_back((v >> 8) & 0xFF);
        bytes.push_back((v >> 16) & 0xFF);
        bytes.push_back((v >> 24) & 0xFF);
    }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void f32(float v) {
        uint32_t bits;
        std::memcpy(&bits, &v, 4);
        u32(bits);
    }
    void vec3(float x, float y, float z) { f32(x); f32(y); f32(z); }
};

// A NIF string table de-duplicator: NIF version 20.3.0.9 references all names
// by index into the header string table.
struct StringTable {
    std::vector<std::string> entries;
    std::map<std::string, int32_t> lookup;

    // Returns the index for a name, adding it if new. Empty name -> -1 (no name),
    // matching how NiObjectNET encodes "unnamed".
    int32_t intern(const std::string& s) {
        if (s.empty()) return -1;
        auto it = lookup.find(s);
        if (it != lookup.end()) return it->second;
        int32_t idx = static_cast<int32_t>(entries.size());
        entries.push_back(s);
        lookup[s] = idx;
        return idx;
    }
};

// One geometry mesh pulled from the USD stage, already triangulated and in the
// coordinate space we will write to the NIF.
struct ImportMesh {
    std::string name;
    std::vector<GfVec3f> positions;
    std::vector<GfVec3f> normals;
    std::vector<GfVec2f> uvs;
    std::vector<GfVec3f> colors;
    std::vector<float> opacities;
    bool has_colors = false;
    std::vector<uint32_t> indices; // triangle list
    bool hidden = false;           // invisible on the stage, e.g. the LOD levels not selected

    // Material (constant inputs off the bound UsdPreviewSurface).
    GfVec3f diffuse{0.7f, 0.7f, 0.7f};
    GfVec3f emissive{0.0f, 0.0f, 0.0f};
    GfVec3f specular{0.0f, 0.0f, 0.0f};
    float glossiness = 10.0f;
    float alpha = 1.0f;
    std::string diffuse_texture; // asset path, empty if untextured
};

// Read the bound material's UsdPreviewSurface constant inputs into `mesh`.
void read_material(const UsdPrim& mesh_prim, ImportMesh& mesh) {
    UsdShadeMaterialBindingAPI binding(mesh_prim);
    UsdShadeMaterial material = binding.ComputeBoundMaterial();
    if (!material) return;

    UsdShadeShader surface;
    if (UsdShadeOutput out = material.GetSurfaceOutput()) {
        UsdShadeConnectableAPI src;
        TfToken srcName;
        UsdShadeAttributeType srcType;
        if (out.GetConnectedSource(&src, &srcName, &srcType)) {
            surface = UsdShadeShader(src.GetPrim());
        }
    }
    if (!surface) return;

    auto get_color = [&](const char* name, GfVec3f& dst) {
        if (UsdShadeInput in = surface.GetInput(TfToken(name))) {
            GfVec3f v;
            if (in.Get(&v)) dst = v;
        }
    };
    get_color("diffuseColor", mesh.diffuse);
    get_color("emissiveColor", mesh.emissive);
    if (UsdShadeInput in = surface.GetInput(TfToken("opacity"))) {
        float a;
        if (in.Get(&a)) mesh.alpha = a;
    }
    if (UsdShadeInput in = surface.GetInput(TfToken("roughness"))) {
        float rough;
        if (in.Get(&rough)) {
            // Inverse of the export approximation (specular luminance -> 1-rough).
            const float spec = std::clamp(1.0f - rough, 0.0f, 1.0f);
            mesh.specular = GfVec3f(spec, spec, spec);
        }
    }

    // Diffuse texture: follow diffuseColor's connection to a UsdUVTexture's file.
    if (UsdShadeInput diff = surface.GetInput(TfToken("diffuseColor"))) {
        UsdShadeConnectableAPI src;
        TfToken srcName;
        UsdShadeAttributeType srcType;
        if (diff.GetConnectedSource(&src, &srcName, &srcType)) {
            UsdShadeShader tex(src.GetPrim());
            if (UsdShadeInput file = tex.GetInput(TfToken("file"))) {
                SdfAssetPath path;
                if (file.Get(&path)) {
                    mesh.diffuse_texture = path.GetAssetPath();
                }
            }
        }
    }
}

// What one element of a USD attribute belongs to.
enum class Per { None, Mesh, Face, Point, Corner };

// None if the element count does not fit the interpolation.
Per element_of(const TfToken& interpolation, size_t count, size_t points, size_t faces, size_t corners) {
    if (count == 0) return Per::None;
    if (interpolation == UsdGeomTokens->constant) return Per::Mesh;
    if (interpolation == UsdGeomTokens->uniform) return count == faces ? Per::Face : Per::None;
    if (interpolation == UsdGeomTokens->faceVarying) return count == corners ? Per::Corner : Per::None;
    return count == points ? Per::Point : Per::None;  // vertex and varying
}

// Fan-triangulate a UsdGeomMesh's arbitrary polygons into a triangle list,
// resolving points/normals/uvs/colors to per-vertex arrays. NIF keeps one
// normal and one UV per vertex; Blender and others write them per face corner,
// so a point whose corners differ becomes several vertices. Meshes exported by
// nif_to_usd are per vertex already and keep their vertices as they are.
bool extract_mesh(const UsdGeomMesh& gmesh, const GfMatrix4d& world,
                  ImportMesh& out) {
    VtArray<GfVec3f> points;
    gmesh.GetPointsAttr().Get(&points);
    if (points.empty()) return false;

    VtArray<int> face_counts, face_indices;
    gmesh.GetFaceVertexCountsAttr().Get(&face_counts);
    gmesh.GetFaceVertexIndicesAttr().Get(&face_indices);
    size_t corners = 0;
    for (int count : face_counts) corners += count > 0 ? static_cast<size_t>(count) : 0;
    if (corners == 0 || corners > face_indices.size()) return false;
    for (int idx : face_indices) {
        if (idx < 0 || static_cast<size_t>(idx) >= points.size()) return false;
    }
    const auto per = [&](const TfToken& interpolation, size_t count) {
        return element_of(interpolation, count, points.size(), face_counts.size(), face_indices.size());
    };

    UsdGeomPrimvarsAPI primvars(gmesh.GetPrim());
    VtArray<GfVec3f> normals;
    Per normals_per = Per::None;
    if (UsdGeomPrimvar pv = primvars.GetPrimvar(TfToken("normals")); pv && pv.HasValue()) {
        pv.ComputeFlattened(&normals);  // takes precedence over the attribute
        normals_per = per(pv.GetInterpolation(), normals.size());
    } else {
        gmesh.GetNormalsAttr().Get(&normals);
        normals_per = per(gmesh.GetNormalsInterpolation(), normals.size());
    }
    // st primvar (first UV set).
    VtArray<GfVec2f> uvs;
    Per uvs_per = Per::None;
    if (UsdGeomPrimvar st = primvars.GetPrimvar(TfToken("st"))) {
        st.ComputeFlattened(&uvs);
        uvs_per = per(st.GetInterpolation(), uvs.size());
    }
    VtArray<GfVec3f> disp_colors;
    VtArray<float> disp_opacity;
    Per colors_per = Per::None, opacity_per = Per::None;
    if (UsdGeomPrimvar dc = primvars.GetPrimvar(TfToken("displayColor"))) {
        dc.ComputeFlattened(&disp_colors);
        colors_per = per(dc.GetInterpolation(), disp_colors.size());
    }
    if (UsdGeomPrimvar da = primvars.GetPrimvar(TfToken("displayOpacity"))) {
        da.ComputeFlattened(&disp_opacity);
        opacity_per = per(da.GetInterpolation(), disp_opacity.size());
    }
    // One color for the whole mesh is a display hint, not vertex colors.
    out.has_colors = colors_per != Per::None && colors_per != Per::Mesh;

    // Transform points/normals by the prim's world matrix so the flat NIF
    // scene (all shapes under one identity-transform root) matches the USD
    // layout. Normals use the inverse-transpose to stay correct under scale.
    const GfMatrix4d normal_mat = world.GetInverse().GetTranspose();

    const auto add_vertex = [&](size_t point, size_t face, size_t corner) {
        const auto index = [&](Per p) {
            return p == Per::Corner ? corner : p == Per::Point ? point : p == Per::Face ? face : size_t{0};
        };
        out.positions.push_back(GfVec3f(world.Transform(GfVec3d(points[point]))));
        GfVec3f n(0, 0, 0);
        if (normals_per != Per::None) {
            n = GfVec3f(normal_mat.TransformDir(GfVec3d(normals[index(normals_per)])));
            n.Normalize();
        }
        out.normals.push_back(n);
        // Undo the V-flip nif_to_usd applies (NIF/D3D top-left origin).
        const GfVec2f uv = uvs_per != Per::None ? uvs[index(uvs_per)] : GfVec2f(0, 1);
        out.uvs.push_back(GfVec2f(uv[0], 1.0f - uv[1]));
        if (out.has_colors) {
            out.colors.push_back(disp_colors[index(colors_per)]);
            out.opacities.push_back(opacity_per != Per::None ? disp_opacity[index(opacity_per)] : 1.0f);
        }
    };

    // The vertex each face corner uses.
    std::vector<uint32_t> corner_vertex(face_indices.begin(), face_indices.end());
    const auto splits = [](Per p) { return p == Per::Face || p == Per::Corner; };
    if (splits(normals_per) || splits(uvs_per) || splits(colors_per) || splits(opacity_per)) {
        // Corners of one point with the same values share a vertex.
        std::map<std::pair<int, std::array<float, 9>>, uint32_t> seen;
        size_t corner = 0;
        for (size_t face = 0; face < face_counts.size(); ++face) {
            for (int k = 0; k < face_counts[face]; ++k, ++corner) {
                const int point = face_indices[corner];
                add_vertex(static_cast<size_t>(point), face, corner);
                std::array<float, 9> key{};
                for (int i = 0; i < 3; ++i) key[i] = out.normals.back()[i];
                for (int i = 0; i < 2; ++i) key[3 + i] = out.uvs.back()[i];
                if (out.has_colors) {
                    for (int i = 0; i < 3; ++i) key[5 + i] = out.colors.back()[i];
                    key[8] = out.opacities.back();
                }
                const auto next = static_cast<uint32_t>(out.positions.size() - 1);
                const auto [it, added] = seen.try_emplace({point, key}, next);
                corner_vertex[corner] = it->second;
                if (!added) {
                    out.positions.pop_back();
                    out.normals.pop_back();
                    out.uvs.pop_back();
                    if (out.has_colors) {
                        out.colors.pop_back();
                        out.opacities.pop_back();
                    }
                }
            }
        }
    } else {
        for (size_t i = 0; i < points.size(); ++i) add_vertex(i, 0, 0);
    }

    // NIF triangles turn counter-clockwise around their normal, as USD's
    // rightHanded meshes do. leftHanded ones, and those a mirroring transform
    // turned over, need the other order.
    TfToken orientation;
    gmesh.GetOrientationAttr().Get(&orientation);
    const bool flip = (orientation == UsdGeomTokens->leftHanded) != (world.GetDeterminant3() < 0);

    // Triangulate. Skip degenerate faces (< 3 corners).
    size_t cursor = 0;
    for (int count : face_counts) {
        for (int k = 1; k + 1 < count; ++k) {
            out.indices.push_back(corner_vertex[cursor]);
            out.indices.push_back(corner_vertex[cursor + k + (flip ? 1 : 0)]);
            out.indices.push_back(corner_vertex[cursor + k + (flip ? 0 : 1)]);
        }
        cursor += count > 0 ? count : 0;
    }

    if (normals_per == Per::None) {
        // None on the stage: average the triangles around each vertex.
        for (size_t t = 0; t + 2 < out.indices.size(); t += 3) {
            const GfVec3f& a = out.positions[out.indices[t]];
            const GfVec3f n = GfCross(out.positions[out.indices[t + 1]] - a, out.positions[out.indices[t + 2]] - a);
            for (int k = 0; k < 3; ++k) out.normals[out.indices[t + k]] += n;
        }
        for (GfVec3f& n : out.normals) n.Normalize();
    }
    return !out.indices.empty();
}

// Compute a bounding sphere (center + radius) over positions — NiTriShapeData
// stores one and the client uses it for culling.
void bounding_sphere(const std::vector<GfVec3f>& pts, GfVec3f& center, float& radius) {
    center = GfVec3f(0, 0, 0);
    for (const auto& p : pts) center += p;
    if (!pts.empty()) center /= static_cast<float>(pts.size());
    radius = 0.0f;
    for (const auto& p : pts) {
        radius = std::max(radius, (p - center).GetLength());
    }
}

} // namespace

NifFile usd_to_nif(const std::string& usd_path, const UsdToNifOptions& options) {
    UsdStageRefPtr stage = UsdStage::Open(usd_path);
    if (!stage) {
        throw NifError("usd_to_nif: failed to open USD stage " + usd_path);
    }

    // LU NIF geometry is Y-up, and nif_to_usd authors Y-up stages, so a Y-up
    // stage maps straight back to NIF coordinates with no rotation. Only a stage
    // that was explicitly baked to Z-up (upAxis = Z, from nif_to_usd's
    // convert_to_z_up) needs the inverse -90° X rotation to restore Y-up NIF
    // coords: (x, y, z) -> (x, z, -y).
    const bool z_up_stage =
        UsdGeomGetStageUpAxis(stage) == UsdGeomTokens->z || options.force_z_up_from_y;
    GfMatrix4d up_fix(1.0);
    if (z_up_stage) {
        up_fix.SetRow(0, GfVec4d(1, 0, 0, 0));
        up_fix.SetRow(1, GfVec4d(0, 0, -1, 0));
        up_fix.SetRow(2, GfVec4d(0, 1, 0, 0));
        up_fix.SetRow(3, GfVec4d(0, 0, 0, 1));
    }

    std::vector<ImportMesh> meshes;
    UsdGeomXformCache xform_cache;
    for (const UsdPrim& prim : stage->Traverse()) {
        if (!prim.IsA<UsdGeomMesh>()) continue;
        UsdGeomMesh gmesh(prim);
        GfMatrix4d world = xform_cache.GetLocalToWorldTransform(prim);
        if (z_up_stage) world = world * up_fix;

        ImportMesh im;
        im.name = prim.GetName().GetString();
        if (!extract_mesh(gmesh, world, im)) continue;
        if (im.positions.size() > 0xFFFF || im.indices.size() / 3 > 0xFFFF) {
            throw NifError("usd_to_nif: mesh " + im.name + " has more vertices or triangles than a NIF can hold (65535)");
        }
        im.hidden = gmesh.ComputeVisibility() == UsdGeomTokens->invisible;
        read_material(prim, im);
        meshes.push_back(std::move(im));
    }

    if (meshes.empty()) {
        throw NifError("usd_to_nif: no usable UsdGeomMesh geometry on stage " + usd_path);
    }

    // -----------------------------------------------------------------------
    // Assemble the NIF. Block layout (indices):
    //   0: NiNode "Scene Root"
    //   then per mesh, in order:
    //     NiTriShape, NiTriShapeData, NiMaterialProperty,
    //     [NiTexturingProperty, NiSourceTexture]  (only when textured)
    // -----------------------------------------------------------------------
    NifFile nif;
    nif.version = options.version;
    if (!nif_object_version_supported(options.version)) {
        throw NifError("usd_to_nif: only NIF versions 20.2.0.8 and 20.3.0.9 are supported");
    }
    nif.user_version = 0;  // LU's client reads no user_version_2 / export info
    nif.endian = 1;
    nif.header_line = "Gamebryo File Format, Version " +
                      std::to_string(options.version >> 24) + "." +
                      std::to_string((options.version >> 16) & 0xff) + "." +
                      std::to_string((options.version >> 8) & 0xff) + "." +
                      std::to_string(options.version & 0xff) + "\n";

    StringTable strings;

    // Reserve block index 0 for the root node; compute child indices as we go.
    std::vector<std::string> block_types;
    std::vector<std::vector<uint8_t>> block_data;

    // First pass: allocate block indices so shapes can reference their data.
    struct MeshBlocks {
        int32_t shape = -1, data = -1, material = -1, texturing = -1, source = -1;
    };
    std::vector<MeshBlocks> layout(meshes.size());
    int32_t next = 1; // 0 = root node
    for (size_t i = 0; i < meshes.size(); ++i) {
        layout[i].shape = next++;
        layout[i].data = next++;
        layout[i].material = next++;
        if (!meshes[i].diffuse_texture.empty()) {
            layout[i].texturing = next++;
            layout[i].source = next++;
        }
    }
    const int32_t total_blocks = next;

    block_types.resize(total_blocks);
    block_data.resize(total_blocks);

    // --- Block 0: NiNode "Scene Root" ---
    {
        ByteWriter w;
        w.i32(strings.intern("Scene Root")); // name
        w.u32(0);                              // num extra data
        w.i32(-1);                             // controller
        w.u16(14);                             // flags (typical NiNode default)
        w.vec3(0, 0, 0);                       // translation
        // identity 3x3 rotation, row-major
        w.f32(1); w.f32(0); w.f32(0);
        w.f32(0); w.f32(1); w.f32(0);
        w.f32(0); w.f32(0); w.f32(1);
        w.f32(1.0f);                           // scale
        w.u32(0);                              // num properties
        w.i32(-1);                             // collision
        w.u32(static_cast<uint32_t>(meshes.size())); // num children
        for (const auto& mb : layout) w.i32(mb.shape);
        w.u32(0);                              // num effects
        block_types[0] = "NiNode";
        block_data[0] = std::move(w.bytes);
    }

    for (size_t i = 0; i < meshes.size(); ++i) {
        const ImportMesh& m = meshes[i];
        const MeshBlocks& mb = layout[i];
        const bool textured = mb.texturing >= 0;
        const uint16_t vcount = static_cast<uint16_t>(m.positions.size());
        const uint16_t tcount = static_cast<uint16_t>(m.indices.size() / 3);

        // --- NiTriShape ---
        {
            ByteWriter w;
            w.i32(strings.intern(m.name));     // name
            w.u32(0);                          // num extra data
            w.i32(-1);                         // controller
            w.u16(m.hidden ? 15 : 14);         // flags; bit 0 hides the shape
            w.vec3(0, 0, 0);                   // translation (baked into verts)
            w.f32(1); w.f32(0); w.f32(0);
            w.f32(0); w.f32(1); w.f32(0);
            w.f32(0); w.f32(0); w.f32(1);
            w.f32(1.0f);                       // scale
            // properties: material (+ texturing when present)
            const uint32_t nprops = textured ? 2u : 1u;
            w.u32(nprops);
            w.i32(mb.material);
            if (textured) w.i32(mb.texturing);
            w.i32(-1);                         // collision
            w.i32(mb.data);                    // data ref
            w.i32(-1);                         // skin instance ref
            w.u32(0);                          // num materials
            w.i32(-1);                         // active material
            w.u8(0);                           // material needs update (v>=20.2.0.7)
            block_types[mb.shape] = "NiTriShape";
            block_data[mb.shape] = std::move(w.bytes);
        }

        // --- NiTriShapeData ---
        {
            ByteWriter w;
            w.u32(0);                          // group id (v>=10.1.0.114)
            w.u16(vcount);                     // num vertices
            w.u16(0);                          // keep flags (v>=10.1.0.0)
            w.u8(1);                           // has vertices
            for (const auto& p : m.positions) w.vec3(p[0], p[1], p[2]);
            // vector flags: low 6 bits = UV set count (1), no tangent space.
            w.u16(1);
            w.u8(1);                           // has normals
            for (const auto& n : m.normals) w.vec3(n[0], n[1], n[2]);
            GfVec3f center; float radius;
            bounding_sphere(m.positions, center, radius);
            w.vec3(center[0], center[1], center[2]);
            w.f32(radius);
            w.u8(m.has_colors ? 1 : 0);        // has vertex colors
            if (m.has_colors) {
                for (size_t v = 0; v < m.positions.size(); ++v) {
                    w.f32(m.colors[v][0]);
                    w.f32(m.colors[v][1]);
                    w.f32(m.colors[v][2]);
                    w.f32(m.opacities[v]);
                }
            }
            // UV set 0.
            for (const auto& uv : m.uvs) { w.f32(uv[0]); w.f32(uv[1]); }
            w.u16(0);                          // consistency flags (v>=10.0.1.0)
            w.i32(-1);                         // additional data (v>=20.0.0.4)
            w.u16(tcount);                     // num triangles
            w.u32(static_cast<uint32_t>(m.indices.size())); // num triangle points
            w.u8(1);                           // has triangles
            for (uint32_t idx : m.indices) w.u16(static_cast<uint16_t>(idx));
            w.u16(0);                          // num match groups
            block_types[mb.data] = "NiTriShapeData";
            block_data[mb.data] = std::move(w.bytes);
        }

        // --- NiMaterialProperty ---
        {
            ByteWriter w;
            w.i32(strings.intern(m.name + "_mat")); // name
            w.u32(0);                          // num extra data
            w.i32(-1);                         // controller
            // NiProperty::Flags (u16) is only present for version <= 10.0.0.0;
            // absent at LU's 20.3.0.9, so it is intentionally not written here —
            // writing it would shift every colour field by two bytes.
            w.vec3(0.25f, 0.25f, 0.25f);       // ambient
            w.vec3(m.diffuse[0], m.diffuse[1], m.diffuse[2]);
            w.vec3(m.specular[0], m.specular[1], m.specular[2]);
            w.vec3(m.emissive[0], m.emissive[1], m.emissive[2]);
            w.f32(m.glossiness);
            w.f32(m.alpha);
            block_types[mb.material] = "NiMaterialProperty";
            block_data[mb.material] = std::move(w.bytes);
        }

        if (textured) {
            // --- NiTexturingProperty --- (base slot only)
            // Layout is version-specific; these fields match how the reader
            // parses version 20.3.0.9 (see parse_texturing_property /
            // read_tex_desc in nif_reader.cpp):
            //   NiObjectNET, u16 flags, u32 texture_count, then per slot a bool
            //   presence flag followed (when present) by a texture descriptor.
            //   Apply Mode is absent at this version (only < 20.1.0.1). The base
            //   descriptor at 20.3.0.9 is: i32 source_ref, u16 map_flags (low 2
            //   bits = clamp mode), bool has_texture_transform.
            // texture_count = 7 activates the base..normal slot booleans without
            // reaching the decal thresholds (> 8) at this version.
            {
                ByteWriter w;
                w.i32(-1);                     // name (unnamed)
                w.u32(0);                      // num extra data
                w.i32(-1);                     // controller
                w.u16(0);                      // flags
                w.u32(7);                      // texture count
                w.u8(1);                       // has base texture
                w.i32(mb.source);              //   descriptor: source ref
                w.u16(0x0003);                 //   map flags: clamp mode 3 (wrap S, wrap T)
                w.u8(0);                       //   has texture transform = false
                w.u8(0);                       // has dark
                w.u8(0);                       // has detail
                w.u8(0);                       // has gloss
                w.u8(0);                       // has glow
                w.u8(0);                       // has bump   (texture_count > 5)
                w.u8(0);                       // has normal (texture_count > 6, v>=20.2.0.5)
                // No decals: count 7 <= decal base threshold 8 at v>=20.2.0.5.
                w.u32(0);                       // num shader textures (u32, unconditional v>=10.0.1.0)
                block_types[mb.texturing] = "NiTexturingProperty";
                block_data[mb.texturing] = std::move(w.bytes);
            }
            // --- NiSourceTexture ---
            {
                ByteWriter w;
                w.i32(-1);                     // name
                w.u32(0);                      // num extra data
                w.i32(-1);                     // controller
                w.u8(1);                       // use external
                w.i32(strings.intern(m.diffuse_texture)); // file name (string index at this version)
                w.i32(-1);                     // pixel data (a NiPixelData block): none
                w.u32(1);                      // pixel layout
                w.u32(1);                      // use mipmaps
                w.u32(1);                      // alpha format
                w.u8(1);                       // is static
                w.u8(1);                       // direct render
                w.u8(1);                       // persist render data
                block_types[mb.source] = "NiSourceTexture";
                block_data[mb.source] = std::move(w.bytes);
            }
        }
    }

    // Build the header block-type table + per-block index.
    std::map<std::string, uint16_t> type_index;
    for (const std::string& t : block_types) {
        if (!type_index.count(t)) {
            uint16_t idx = static_cast<uint16_t>(nif.block_types.size());
            nif.block_types.push_back(t);
            type_index[t] = idx;
        }
    }
    nif.block_type_indices.resize(total_blocks);
    for (int32_t i = 0; i < total_blocks; ++i) {
        nif.block_type_indices[i] = type_index[block_types[i]];
    }

    nif.num_blocks = static_cast<uint32_t>(total_blocks);
    nif.block_data = std::move(block_data);
    nif.string_table = strings.entries;
    nif.string_table_max_len = 0;
    for (const std::string& s : nif.string_table) {
        nif.string_table_max_len =
            std::max<uint32_t>(nif.string_table_max_len, static_cast<uint32_t>(s.size()));
    }
    // Root: the scene node (block 0).
    nif.roots = {0};

    // Block sizes are recomputed by nif_write from block_data. Write the file
    // and parse it back: nif_parse decodes every block with the client's layout
    // and rejects leftover or missing bytes, so a block built wrongly here fails
    // now instead of in the client. It also fills the typed views and objects.
    try {
        return nif_parse(nif_write(nif));
    } catch (const NifError& e) {
        throw NifError(std::string("usd_to_nif: built an invalid NIF: ") + e.what());
    }
}

} // namespace lu::assets
