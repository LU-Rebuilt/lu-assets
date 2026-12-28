#include "lego/brick_assembly/brick_assembly.h"
#include "lego/brick_assembly/brick_definition.h"
#include "lego/lxfml/lxfml_corrections.h"

#include <array>
#include <cmath>
#include <string>
#include <sstream>

namespace lu::assets {

namespace {

// Parse "21" or "26,1" into vector of ints.
std::vector<int> parse_material_ids(const std::string& s) {
    std::vector<int> ids;
    std::istringstream ss(s);
    int v;
    while (ss >> v) {
        ids.push_back(v);
        if (ss.peek() == ',') ss.ignore();
    }
    return ids;
}

// Apply a 4x3 transform matrix [n11,n12,n13, n21,n22,n23, n31,n32,n33, n41,n42,n43]
// to a point (x,y,z). Uses column-major multiply matching lu-toolbox's Point3D.transform():
//   x_new = n11*x + n21*y + n31*z + n41
//   y_new = n12*x + n22*y + n32*z + n42
//   z_new = n13*x + n23*y + n33*z + n43
void apply_transform(const float m[12], float& x, float& y, float& z) {
    float ox = m[0]*x + m[3]*y + m[6]*z + m[9];
    float oy = m[1]*x + m[4]*y + m[7]*z + m[10];
    float oz = m[2]*x + m[5]*y + m[8]*z + m[11];
    x = ox; y = oy; z = oz;
}

// Apply rotation part only (no translation) for normals.
void apply_rotation(const float m[12], float& nx, float& ny, float& nz) {
    float ox = m[0]*nx + m[3]*ny + m[6]*nz;
    float oy = m[1]*nx + m[4]*ny + m[7]*nz;
    float oz = m[2]*nx + m[5]*ny + m[8]*nz;
    // Normalize
    float len = std::sqrt(ox*ox + oy*oy + oz*oz);
    if (len > 1e-8f) { ox /= len; oy /= len; oz /= len; }
    nx = ox; ny = oy; nz = oz;
}

// Assemble one part: load all .g sub-files, apply bone transforms, merge.
void assemble_part(const LxfmlPart& part,
                   const BrickGeometryLoader& loader,
                   AssembledBrick& out) {
    // A bone is written as a matrix or as an axis and an angle.
    std::vector<std::array<float, 12>> bones;
    for (const auto& b : part.bones) {
        const BrickTransform t = bone_transform(b);
        bones.push_back({t.a[0], t.a[1], t.a[2], t.b[0], t.b[1], t.b[2],
                         t.c[0], t.c[1], t.c[2], t.t[0], t.t[1], t.t[2]});
    }

    // Load all geometry sub-parts (.g, .g1, .g2, ...)
    for (int pi = 0; ; ++pi) {
        BrickGeometry geom;
        try {
            geom = loader(part.design_id, pi);
        } catch (...) {
            break;
        }
        if (geom.vertices.empty()) break;

        // Flexible parts carry per-vertex bone weights in the 0x04 block. The client
        // (LEGO::SkinGeometry, legouniverse.exe 1.10.64 @ 0x0094d010) places each vertex
        // at the sum over its entries of weight * (bone matrix applied to the vertex), and
        // blends normals the same way with the rotation only. Here the bone matrix is the
        // LXFML bone transform. The client also folds a second per-bone matrix into each
        // bone's before blending, which this does not model; for rigid parts (one bone,
        // or no weights) the result is the first bone's transform, as before.
        const bool skinned = geom.has_weights && bones.size() > 1;

        uint32_t base_vertex = static_cast<uint32_t>(out.vertices.size() / 3);

        for (size_t vi = 0; vi < geom.vertices.size(); ++vi) {
            const auto& src = geom.vertices[vi];
            float px = src.position.x, py = src.position.y, pz = src.position.z;
            float nx = src.normal.x, ny = src.normal.y, nz = src.normal.z;

            std::vector<BrickVertexWeight> weights;
            if (skinned) {
                try {
                    weights = geom.vertex_weights(vi);
                } catch (const BrickGeometryError&) {
                    weights.clear();
                }
            }

            float bx = 0, by = 0, bz = 0, bnx = 0, bny = 0, bnz = 0, total = 0;
            for (const auto& w : weights) {
                if (w.bone >= bones.size()) continue;
                float x = src.position.x, y = src.position.y, z = src.position.z;
                float ox = src.normal.x, oy = src.normal.y, oz = src.normal.z;
                apply_transform(bones[w.bone].data(), x, y, z);
                apply_rotation(bones[w.bone].data(), ox, oy, oz);
                bx += w.weight * x; by += w.weight * y; bz += w.weight * z;
                bnx += w.weight * ox; bny += w.weight * oy; bnz += w.weight * oz;
                total += w.weight;
            }

            if (total > 0) {
                px = bx; py = by; pz = bz;
                float len = std::sqrt(bnx * bnx + bny * bny + bnz * bnz);
                if (len > 1e-8f) { bnx /= len; bny /= len; bnz /= len; }
                nx = bnx; ny = bny; nz = bnz;
            } else if (!bones.empty()) {
                apply_transform(bones[0].data(), px, py, pz);
                apply_rotation(bones[0].data(), nx, ny, nz);
            }

            out.vertices.push_back(px);
            out.vertices.push_back(py);
            out.vertices.push_back(pz);
            out.normals.push_back(nx);
            out.normals.push_back(ny);
            out.normals.push_back(nz);
        }

        for (uint32_t idx : geom.indices) {
            out.indices.push_back(base_vertex + idx);
        }
    }
}

} // anonymous namespace

AssemblyResult assemble_lxfml(const LxfmlFile& lxfml, const BrickGeometryLoader& loader) {
    AssemblyResult result;

    for (const auto& brick : lxfml.bricks) {
        AssembledBrick ab;
        ab.brick_ref_id = brick.ref_id;
        ab.design_id = brick.design_id;
        ab.label = "Brick " + std::to_string(brick.ref_id) +
                   " (design " + std::to_string(brick.design_id) + ")";

        // Get primary material color from the first part
        BrickColor primary_color = {0.6f, 0.6f, 0.6f, 1.0f};
        if (!brick.parts.empty()) {
            auto mats = parse_material_ids(brick.parts[0].materials);
            if (!mats.empty()) {
                primary_color = brick_color_lookup(mats[0]);
            }
        }
        ab.color = primary_color;

        // Assemble all parts of this brick
        for (const auto& part : lxfml_client_brick(lxfml, brick).parts) {
            assemble_part(part, loader, ab);
        }

        if (ab.vertices.empty()) {
            result.bricks_missing++;
            continue;
        }

        result.total_vertices += static_cast<uint32_t>(ab.vertices.size() / 3);
        result.total_triangles += static_cast<uint32_t>(ab.indices.size() / 3);
        result.bricks_loaded++;
        result.bricks.push_back(std::move(ab));
    }

    return result;
}

} // namespace lu::assets
