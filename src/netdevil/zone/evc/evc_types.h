#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct EvcError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// <maxDrawDistance> / <minDrawDistance>
struct EvcDrawDistance {
    float fog_far = 0.0f;
    float fog_near = 0.0f;
    float post_fog_fade = 0.0f;
    float post_fog_solid = 0.0f;

    bool operator==(const EvcDrawDistance&) const = default;
};

struct EvcCullData {
    int32_t cull_group_id = 0;
    float cull_max = 0.0f;
    float cull_min = 0.0f;

    bool operator==(const EvcCullData&) const = default;
};

// One named set of light, fog, draw distance and sky settings.
struct EvcConfiguration {
    std::string name;
    std::array<float, 3> ambient_light_color{};
    std::array<float, 3> directional_light_color{};
    std::array<float, 3> fog_color{};
    EvcDrawDistance max_draw_distance;
    EvcDrawDistance min_draw_distance;
    std::array<float, 3> position{};           // the light's position
    std::string skydome_filename;
    std::array<float, 3> specular_light_color{};
    std::array<float, 3> upper_hemi_color{};
    std::vector<EvcCullData> cull_settings;

    bool operator==(const EvcConfiguration&) const = default;
};

// Which configuration a scene uses.
struct EvcBinding {
    int32_t scene_id = 0;
    std::string configuration;

    bool operator==(const EvcBinding&) const = default;
};

// Environment configurations of a zone (.evc), next to the .luz. When the client can load
// it, scenes take their environment from here instead of from their .lvl.
struct EvcFile {
    std::vector<EvcBinding> bindings;
    std::vector<EvcConfiguration> configurations;
    std::string newline = "\r\n";              // "\n" in one shipped file

    // Anything the model does not hold (other elements or attributes, missing ones,
    // numbers that do not parse). Empty for every shipped file; evc_write drops these.
    std::vector<std::string> unmodeled;
};

} // namespace lu::assets
