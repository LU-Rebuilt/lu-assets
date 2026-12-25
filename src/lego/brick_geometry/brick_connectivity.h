#pragma once
#include "lego/brick_geometry/brick_geometry_types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace lu::assets {

// The connectivity-dependent faces of a brick (.g option 0x08). The records split the
// whole mesh, in order and without gaps, into parts that can be left out when a connected
// brick covers them. LEGO::GeometryAccum::Accumulate (0x00945480) walks them; every field it
// reads and every one it does not are the ones below. All 28,186 BG01 files decode to the
// last byte and encode back to the same bytes. The kinds are named after what the records
// point at (see README.md).

// The client draws the parts whose kind is in a mask it is given; the game always gives 0xf,
// all four (BrickKitImplementation::GetRigidElementMeshes, 0x00908bb0). No file has another.
enum class BrickPartKind : uint32_t {
    Stud = 1,       // a stud on top
    Main = 2,       // the body: one per file, except 7 files with two and 6 with none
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
    // Per index, as in the file's own 0x20 and 0x10 blocks: which average normal and which
    // round-edge texel the corner reads (0x00945480 points at them after the indices, in
    // this order). Both or neither are there. No file with replacement meshes has those two
    // blocks, so the client reads neither, and they are 0 in all 14,497 meshes that have them.
    std::vector<uint32_t> average_normal_indices;
    std::vector<uint32_t> round_edge_indices;
};

// What `attached` returns for a point of kind 1 whose brick is not in line with this one:
// it belongs to another rigid body, or their X axes are more than 1 degree away from both
// parallel and perpendicular. The client looks at this only for points of kind 1 on an
// underside field (type 22), and then shows the replacement mesh where `shown[1]` says to
// hide the part, as the other brick does not cover it exactly (0x0098e120).
inline constexpr int BRICK_ATTACHED_ASKEW = 0x101;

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
// there (0 to 2, or BRICK_ATTACHED_ASKEW), or -1 for none and for one that must not hide
// anything (either brick transparent, or the other one hidden: 0x0098e120 tests flags 0x100
// on both points and 0x200 on the other). Within a group the entry that shows the most counts;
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
