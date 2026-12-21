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

enum class ConnectorFamily { Field, Axel, Hinge, Fixed, Ball, Slider, Gear, Rail };

// Sites use the connector's Y axis (Z for gears) and X tangent. Fields retain
// the individual cell code separately from the field polarity (22 or 23).
struct BrickConnector {
    int type{};
    BrickVector position{}, axis{0,1,0};
    float length{};
    ConnectorFamily family{ConnectorFamily::Field};
    BrickVector tangent{1,0,0};
    int cell{-1};
    float radius{};
    int teeth{}, axes{};
    bool oriented{}, grabbing{}, require_grabbing{}, start_capped{}, end_capped{};
};

std::vector<uint8_t> brick_definition(std::span<const uint8_t> archive, int design, size_t max_bytes);
std::vector<BrickCollider> brick_colliders(std::span<const uint8_t> xml);
std::vector<BrickConnector> brick_connectors(std::span<const uint8_t> xml);
} // namespace lu::assets
