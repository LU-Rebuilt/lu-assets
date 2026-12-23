#pragma once

#include "forkparticle/effect/effect_types.h"
#include "forkparticle/psb/psb_types.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct PebError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// One emitter of a project.
struct PebEmitter {
    // The editor's slider ranges and defaults, as stored (0x1f9 bytes; 0x279 in version 114).
    std::vector<uint8_t> editor_settings;

    // The emitter, as in a .psb: settings, custom data, animation track, forces, assets,
    // shader and reference assets. Its offsets are addresses of the saving program, not
    // places in the file, and its path_curve is empty: a project has the control points
    // instead. peb_to_psb() makes a complete .psb of it.
    PsbFile psb;

    // Path control points, when psb.path_flags is not 0: 1 CONE, 2 LINE.
    std::vector<std::array<float, 3>> path_points;
    std::vector<uint32_t> path_point_objects;    // CONE: the scene object of each point
    std::array<float, 3> path_origin{};          // copied to the .psb; the game does not use it

    std::array<uint8_t, 32> name_raw{};          // the name, then leftover bytes. Version
                                                 // 114 names that are longer are cut
    std::array<float, 16> transform{};           // as an effect's TRANSFORM

    std::vector<uint8_t> force_slots;            // the editor's names and ranges of the
                                                 // forces, as stored; empty without forces
    std::array<uint8_t, 32> parent_raw{};        // "NULL" without one

    std::string name() const;
    std::string parent() const;                  // empty without one
    bool hidden() const;                         // switched off in the editor's list
};

// Particle Studio project (.peb): what an artist worked on. The game loads the .psb files
// exported from it, never the project.
struct PebFile {
    uint32_t version = 110;                      // 110, or 114 (three files, read only)
    std::array<uint8_t, 0x74> header{};          // as stored; the size in it is wrong in
                                                 // nearly every file and nothing checks it
    std::vector<PebEmitter> emitters;

    // Everything after the emitters, as stored: camera, scene objects, lights, view and
    // output settings, background picture, timeline. See README.md for its layout.
    std::vector<uint8_t> scene;
};

} // namespace lu::assets
