#pragma once
#include "lego/brick_geometry/brick_geometry_types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace lu::assets {

// The connectivity-dependent faces of a brick (.g option 0x08). The records split the
// whole mesh, in order and without gaps, into parts that can be left out when a connected
// brick covers them. The layout was worked out from the files: all 28,186 BG01 files
// decode to the last byte and encode back to the same bytes. The kinds are named after what
// the records point at; how the client uses the points comes from its code (see README.md).

enum class BrickPartKind : uint32_t {
    Stud = 1,       // a stud on top
    Main = 2,       // the body; exactly one per file, except one file with two
    Underside = 4,  // the inside of a stud's or the bottom's hollow
    Tube = 8,       // a tube or pin on the underside
};

// How much of a part is drawn. The client works with these numbers and compares them.
enum class BrickPartShown : uint32_t { Hidden = 0, Replacement = 1, Full = 2 };

// One point of a connector, and what is drawn when something is attached to it. The low two
// bits of the attached point's flags pick the entry (LEGO::ConnectionFieldPlanar, 0x0098e120).
// A point with nothing attached shows the part in full.
struct BrickConnectionPoint {
    uint32_t point = 0;                       // index into the values of the Custom2DField
    std::array<uint32_t, 3> shown{};          // for attached kinds 0, 1 and 2: 0 hidden,
                                              // 1 the replacement mesh, 2 or more in full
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
    std::vector<std::vector<BrickConnectorRef>> groups;  // 0, 1 or 2 groups,
                                                         // see brick_part_shown
    bool has_replacement = false;
    BrickReplacementMesh replacement;  // a simpler mesh for the same place
};

// How much of a part to draw. attached(connector, point) gives the kind of point attached
// there (0 to 2), or -1 for none. Within a group the entry that shows the most counts;
// between groups the one that shows the least (0x00945480).
BrickPartShown brick_part_shown(const BrickFacePart& part,
                                const std::function<int(uint32_t connector, uint32_t point)>& attached);

// Throws BrickGeometryError if the stream does not follow the layout. Empty when the file
// has no such block.
std::vector<BrickFacePart> brick_connectivity_faces(const BrickGeometry& g);

// Encodes the parts into the geometry's stream, count and 0x08 flag. The geometry's
// has_uvs decides whether replacement meshes are stored with UVs.
void brick_set_connectivity_faces(BrickGeometry& g, const std::vector<BrickFacePart>& parts);

} // namespace lu::assets
