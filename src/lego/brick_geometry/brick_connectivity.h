#pragma once
#include "lego/brick_geometry/brick_geometry_types.h"

#include <cstdint>
#include <vector>

namespace lu::assets {

// The connectivity-dependent faces of a brick (.g option 0x08). The records split the
// whole mesh, in order and without gaps, into parts that can be left out when a connected
// brick covers them. The layout was worked out from the files: all 28,186 BG01 files
// decode to the last byte and encode back to the same bytes. The names of the kinds and
// fields come from what the records point at (see README.md), not from the client's code.

enum class BrickPartKind : uint32_t {
    Stud = 1,       // a stud on top
    Main = 2,       // the body; exactly one per file, except one file with two
    Underside = 4,  // the inside of a stud's or the bottom's hollow
    Tube = 8,       // a tube or pin on the underside
};

// One point of a connector.
struct BrickConnectionPoint {
    uint32_t point = 0;    // index into the comma-separated values of the Custom2DField
    uint32_t value = 0;    // 1 or 2; always 2 for studs
    uint32_t zero = 0;     // 0 in every file
    uint32_t flag = 0;     // 0 or 1; always 0 for studs, always 1 for undersides
};

struct BrickConnectorRef {
    uint32_t connector = 0;  // index among all children of <Connectivity> in the brick's XML
    std::vector<BrickConnectionPoint> points;
};

struct BrickReplacementMesh {
    std::vector<BrickVertex> vertices;  // UVs are stored only if the file has them (0x01)
    std::vector<uint32_t> indices;      // into `vertices`
    std::vector<uint32_t> tail;         // none, or 2 words per index; 0 in every file
};

struct BrickFacePart {
    BrickPartKind kind = BrickPartKind::Main;
    uint32_t first_vertex = 0;
    uint32_t vertex_count = 0;
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    std::vector<std::vector<BrickConnectorRef>> groups;  // 0, 1 or 2 groups
    bool has_replacement = false;
    BrickReplacementMesh replacement;  // a simpler mesh for the same place
};

// Throws BrickGeometryError if the stream does not follow the layout. Empty when the file
// has no such block.
std::vector<BrickFacePart> brick_connectivity_faces(const BrickGeometry& g);

// Encodes the parts into the geometry's stream, count and 0x08 flag. The geometry's
// has_uvs decides whether replacement meshes are stored with UVs.
void brick_set_connectivity_faces(BrickGeometry& g, const std::vector<BrickFacePart>& parts);

} // namespace lu::assets
