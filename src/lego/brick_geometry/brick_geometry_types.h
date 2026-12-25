#pragma once

#include "netdevil/zone/luz/luz_types.h"

#include <cstdint>
#include <vector>
#include <stdexcept>
#include <utility>

namespace lu::assets {

// References:
//   - Ghidra RE of legouniverse.exe 1.10.64, the source for everything below:
//     LEGO::BrickGeometry::ParseGeometryArrays (0x00982cf0) reads the file, and the
//     BrickGeometry struct names its fields (vertices, normals, tex, packedAverageNormals,
//     packedAverageNormalIndices, packedRoundEdgeData, packedRoundEdgeIndices, indices,
//     weights, weightsLookup, weightsStreamSize, connectivityDependentFaces,
//     connectivityDependentFacesCount, connectivityDependentFaceStreamSize). The names
//     used here follow those.
//   - lu-toolbox (github.com/Squareville/lu-toolbox) and lcdr/lu_formats g.ksy: Blender
//     import and Kaitai references. Both had the UV and normal bits swapped or combined.

// Brick geometry (.g) file format. Every shipped .g/.g1-.g8 (28,186 distinct BG01 files
// across the client history) round-trips byte for byte.
//
// Binary format:
//   [u32 magic]        = 1111961649 (0x42473031, "BG01"; the bytes on disk read "10GB")
//   [u32 vertex_count]
//   [u32 index_count]  (total indices, triangles = index_count / 3)
//   [u32 options]      independent bit flags, each gating its own block:
//       0x01: texture coordinates (per-vertex UV)
//       0x02: normals
//       0x04: skinning weights (flexible parts: hoses, chains, minifig hair...)
//       0x08: connectivity-dependent faces (in 0x0A, the flags nearly every brick has)
//       0x10: packed round-edge data
//       0x20: packed average normals
//   [vertex_count * 3 * f32]: positions, always present
//   if 0x02: [vertex_count * 3 * f32]: normals
//   if 0x01: [vertex_count * 2 * f32]: texture coordinates (u, v)
//   [index_count * u32]: triangle indices, always present
//   if 0x10: [u32 count][count * u32 round-edge data][index_count * u32 per-index offsets]
//   if 0x20: [u32 count][count * Vec3 average normals][index_count * u32 per-index indices]
//   if 0x04: [u32 size][size bytes weights stream][vertex_count * u32 per-vertex offsets]
//   if 0x08: [u32 face count][u32 stream size][stream bytes]
//
// The client reads the 0x10 and 0x20 blocks only when it wants packed data; otherwise it
// skips them. RoundEdgeDataTextureCreator::CreatePackedRoundEdgeDataTexture (0x009ef240)
// uploads the 0x10 words as float RGBA texels (count / 4 texels), and the per-index
// values say which texel each triangle corner reads. They are shader inputs for the
// rounded-edge look, not bone data.
//
// The 0x04 weights stream: each per-vertex value is a byte offset into the stream, where
//   [u32 n][n x (u32 bone, f32 weight)]
// gives that vertex's bones and blend weights. LEGO::SkinGeometry (0x0094d010) blends a
// vertex as the sum over its entries of weight * (bone matrix applied to the vertex).
//
// The 0x08 stream splits the mesh into parts (body, each stud, each tube, ...) and says
// which connection points decide whether a part is needed. It is kept as bytes here;
// brick_connectivity_faces (brick_connectivity.h) decodes all of it, and
// brick_set_connectivity_faces encodes it again.

// The brick database in the 0.179.12 alpha's COP/Assets/db.zip (dated 2009) holds .g,
// .g0-.g4 files from before BG01. No LU executable reads them: that client's
// BrickDatabase loads only the Primitives/*.xml beside them (Ghidra, 0.179.12
// LEGO_MMOG_alpha.exe, BrickDatabase load @ 010ba170; no ".g" path string exists in it).
// The layout below is what every one of the 1,038 files holds, checked to the last byte:
//
//   Sectioned (1,036 files):
//     [u32 vertex_count, u32 index_count] x 3 sections: the body, (0/0 in every file),
//                            and the underside: tubes, pins and ribs
//     [u32 options]          0x02 normals, 0x01 UVs: the BG01 meanings; only 2 and 3 occur
//     positions, then normals, then UVs of all sections' vertices, one array each
//     indices of all sections, one array, indexing that shared vertex array
//     In all of these arrays the LAST section comes first: underside, then body.
//   Plain (StandardKnob.g, TechnicKnob.g):
//     [u32 vertex_count, u32 index_count, u32 options], then the same arrays
//
// Read in that order, every section's indices stay within its own vertices in all 418 files
// that have a third section, and what it holds is plain: 1,194 of its pieces are the
// same tube of 72 triangles, 0.66 wide and 0.21 high, 315 the same pin. No studs are in the
// files; two templates have them (below), so the always empty section may have been theirs.
enum class BrickGeometryFormat : uint8_t {
    BG01,            // the client format, magic "BG01"
    PRE_BG01,        // the sectioned 7-word header
    PRE_BG01_PLAIN,  // the 3-word header (the two knob templates)
};

struct BrickGeometryError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline constexpr uint32_t BRICK_GEOM_MAGIC = 1111961649; // 0x42473031 = "BG01" (little-endian bytes 31 30 47 42)

struct BrickVertex {
    Vec3 position;
    Vec3 normal;
    float u = 0, v = 0;
};

// The 0x10 block: packed round-edge data.
struct BrickRoundEdgeData {
    std::vector<uint32_t> data;     // packedRoundEdgeData: float RGBA texels, kept as raw words
    std::vector<uint32_t> indices;  // packedRoundEdgeIndices: one per triangle index
};

// The 0x20 block: packed average normals.
struct BrickAverageNormals {
    std::vector<Vec3>     normals;  // packedAverageNormals
    std::vector<uint32_t> indices;  // packedAverageNormalIndices: one per triangle index
};

// One entry of a vertex's record in the 0x04 weights stream.
struct BrickVertexWeight {
    uint32_t bone = 0;
    float weight = 0;
};

struct BrickGeometry {
    BrickGeometryFormat format = BrickGeometryFormat::BG01;
    // PRE_BG01 only: (vertex_count, index_count) of each of the three sections, in header
    // order; their sums are vertices.size() and indices.size().
    uint32_t section_counts[3][2] = {};

    uint32_t options = 0;
    bool has_uvs                  = false; // 0x01
    bool has_normals              = false; // 0x02
    bool has_weights              = false; // 0x04
    bool has_connectivity_faces   = false; // 0x08
    bool has_round_edge_data      = false; // 0x10
    bool has_average_normals      = false; // 0x20

    std::vector<BrickVertex> vertices;
    std::vector<uint32_t> indices;      // Triangle indices (groups of 3)

    BrickRoundEdgeData round_edge_data;   // 0x10
    BrickAverageNormals average_normals;  // 0x20

    std::vector<uint8_t> weights;          // 0x04: the weights stream
    std::vector<uint32_t> weights_lookup;  // 0x04: per-vertex byte offset into `weights`

    uint32_t connectivity_face_count = 0;          // 0x08
    std::vector<uint8_t> connectivity_faces;       // 0x08: the face stream

    // PRE_BG01 only: (first, count) of section s in `vertices` and in `indices`.
    std::pair<uint32_t, uint32_t> section_vertices(int s) const { return section_range(s, 0); }
    std::pair<uint32_t, uint32_t> section_indices(int s) const { return section_range(s, 1); }

    // Decode vertex `v`'s entries from the weights stream. Empty when the file has no
    // weights. Throws BrickGeometryError if the offset or entry count runs past the
    // stream.
    std::vector<BrickVertexWeight> vertex_weights(size_t v) const;

private:
    std::pair<uint32_t, uint32_t> section_range(int s, int what) const {
        uint32_t first = 0;
        for (int later = 2; later > s; --later) first += section_counts[later][what];
        return {first, section_counts[s][what]};
    }
};

} // namespace lu::assets
