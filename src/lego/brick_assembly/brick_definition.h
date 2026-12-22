#pragma once
#include "lego/lxfml/lxfml_types.h"
#include <array>

namespace lu::assets {
// Extract bounded LXF or plain XML and reject unsafe nesting before parsing.
void check_brick_xml(std::span<const uint8_t> xml, size_t max_bytes);
std::vector<uint8_t> brick_xml(std::span<const uint8_t> source, size_t max_bytes);
// Geometry-only view of checked XML. Keep original bytes for authoring metadata.
LxfmlFile placed_bricks(std::span<const uint8_t> xml);

using BrickVector = std::array<float,3>;

// Columns follow the LXFML bone order. Coordinates stay in source units.
struct BrickTransform {
    BrickVector a{1,0,0}, b{0,1,0}, c{0,0,1}, t{};
    BrickVector direction(BrickVector v) const;
    BrickVector point(BrickVector v) const;
    BrickTransform compose(const BrickTransform& local) const;
};
BrickTransform bone_transform(const LxfmlBone& bone);

struct BrickCollider {
    enum Kind { Box, Sphere } kind;
    BrickTransform frame;
    BrickVector half_extents{};
    float radius{};
};

// Attachment sites, as the LU client uses them. type 6: a holder for a 3.2 mm bar; 7: a bar.
// type 23: a stud, code 0-3. type 22: a place that takes studs. By the client's table of codes
// (0x98ce70): 5, 6, 7, 8, 14, 15 and 17 take every stud, 9 and 11 take 1 and 3 only (hollow
// studs), 16 takes 2 and 3 only.
struct BrickConnector {
    int type;
    BrickVector position, axis;
    float length;
    int code = -1;  // types 22 and 23
};

std::vector<uint8_t> brick_definition(std::span<const uint8_t> archive, int design, size_t max_bytes);
std::vector<BrickCollider> brick_colliders(std::span<const uint8_t> xml);
std::vector<BrickConnector> brick_connectors(std::span<const uint8_t> xml);
} // namespace lu::assets
