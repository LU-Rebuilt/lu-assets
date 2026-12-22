#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct HfvError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct HfvObject {
    int32_t lot = 0;                  // "template"
    std::string type;                 // the object's node type as in .lvl ("1", "2", "10"),
                                      // "s" for a sound, "p" for a particle effect
    std::array<float, 3> position{};
    std::array<float, 4> rotation{1.0f, 0.0f, 0.0f, 0.0f};  // w, x, y, z
    int rotation_decimals = 6;        // as written in the file; 2 for 23 of the 906 objects
    float scale = 1.0f;
    std::string config;               // LDF text, one entry per line (see common/ldf)

    bool operator==(const HfvObject&) const = default;
};

// Vignette (.hfv): a named group of objects saved from the level editor, to be placed
// again elsewhere.
struct HfvFile {
    std::string name;
    std::vector<HfvObject> objects;

    // Anything the model does not hold. Empty for every shipped file; hfv_write drops these.
    std::vector<std::string> unmodeled;
};

} // namespace lu::assets
