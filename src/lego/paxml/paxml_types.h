#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct PaxmlError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct PaxmlSubMaterial {
    int32_t surface_id = 0;
    int32_t material_id = 0;

    bool operator==(const PaxmlSubMaterial&) const = default;
};

struct PaxmlDecoration {
    int32_t surface_id = 0;
    int32_t decoration_id = 0;

    bool operator==(const PaxmlDecoration&) const = default;
};

struct PaxmlBrick {
    int32_t design_id = 0;
    int32_t material_id = 0;
    int32_t quantity = 0;  // not read by the client
    std::vector<PaxmlSubMaterial> sub_materials;
    std::vector<PaxmlDecoration> decorations;  // read by the client, in no shipped file

    bool operator==(const PaxmlBrick&) const = default;
};

// LEGO brick palette (.paxml). The client has one, BrickDefaults.paxml: the materials of
// the extra surfaces of bricks that have more than one color.
struct PaxmlFile {
    int32_t version_major = 1;
    int32_t version_minor = 0;
    std::vector<std::vector<PaxmlBrick>> bags;
    std::vector<std::string> unmodeled;  // anything the model does not hold; none in the shipped files
};

} // namespace lu::assets
