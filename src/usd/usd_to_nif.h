#pragma once
// usd_to_nif.h — Build a Gamebryo NIF model from a Universal Scene Description stage.
//
// Phase 2 of the USD content-authoring bridge (the inverse of nif_to_usd):
// import a USD stage back into a NIF the LU client accepts and renders.
//
// Fidelity bar: unlike the byte-perfect round-trip work elsewhere in this
// library, USD->NIF cannot be byte-identical — USD does not carry Gamebryo's
// exact raw-block layout, block ordering, or the many optional fields an
// original exporter wrote. Success here means "produces a valid NIF whose
// geometry/materials the client loads and draws the same," not byte-for-byte.
//
// What is imported in Phase 2:
//   - Every UsdGeomMesh on the stage becomes a NiTriShape + NiTriShapeData,
//     triangulated, with positions, normals, the primary UV set (st) and
//     authored vertex colors (displayColor/displayOpacity) when present.
//     Values per face corner (as Blender writes them) split the vertices.
//   - A mesh that is invisible on the stage, such as the LOD levels the "LOD"
//     variant set hides, is imported with its hidden flag set.
//   - A NiMaterialProperty per mesh from the bound UsdPreviewSurface's
//     constant inputs; when the surface's diffuse is textured, a
//     NiTexturingProperty + NiSourceTexture carry the texture file path.
//   - A single root NiNode parents every shape. Per-mesh local transforms are
//     baked into vertices on export, so shapes use identity transforms here.
//
// Scope of this importer: it reconstructs render geometry + materials only.
// USD->animation (back to KF) and USD->collision (back to HKX) import are not
// implemented — the export direction covers those (kf_to_usd, hkx_to_usd), but
// the reverse is a separate effort. Skeletons/skinning, LOD nodes and
// multi-level scene-graph hierarchy are likewise not reconstructed here: a flat
// root-node scene is emitted. The lu:* custom attributes nif_to_usd writes are
// not read.
//
// Material values USD has no place for are not kept: ambient is always 0.25,
// glossiness 10, and specular a grey made from the surface's roughness.

#include "gamebryo/nif/nif_types.h"

#include <string>

namespace lu::assets {

struct UsdToNifOptions {
    // Target NIF version: 20.3.0.9 (LU's usual version, the default) or
    // 20.2.0.8. The user version is always 0, as in every LU file.
    uint32_t version = 0x14030009;
    // NIF geometry is Y-up. A stage whose upAxis is Z is turned to Y-up; this
    // treats any stage as Z-up, for files with a missing or wrong upAxis.
    bool force_z_up_from_y = false;
};

// Build a NifFile from the USD stage at usd_path. Throws NifError on read or
// construction failure. The returned NifFile can be serialized with nif_write.
NifFile usd_to_nif(const std::string& usd_path, const UsdToNifOptions& options = {});

} // namespace lu::assets
