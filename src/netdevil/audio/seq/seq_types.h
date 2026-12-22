#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct SeqError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// One sound of the sequence (148 bytes). No client reads .seq files, so the field
// meanings come from the 466 files themselves; see README.md for the evidence.
struct SeqSound {
    // wchar_t[64]: the sound's name without folder or extension, its NUL, then filler
    // (0xFD bytes from the debug heap, or zeros). Kept so the file comes back unchanged.
    std::array<uint16_t, 64> name_raw{};
    float start_time = 0.0f;     // +0x80 seconds; 0 in nearly every file, else 0.07 to 0.84
    float volume = 100.0f;       // +0x84 percent; 100 nearly always
    float unknown_88 = 0.0f;     // +0x88 whole numbers 0 to 25
    float volume_2 = 100.0f;     // +0x8c percent; the one that is adjusted (17, 20, 40, ...)
    float unknown_90 = 0.0f;     // +0x90 whole numbers, 0 in nearly every file

    std::string name() const;             // UTF-8
    void set_name(const std::string& s);  // UTF-8, zero-fills the rest; throws past 63 units
};

// Sound sequence (.seq): how one or more sounds play, from before the game moved to FMOD
// event projects.
struct SeqFile {
    uint32_t version = 1;                  // +0x00 1 in every file
    uint32_t saved_pointer_04 = 0;         // +0x04 an address from the saving program
    uint32_t kind = 1;                     // +0x08 1 effect, 2 placed in the world, 3 music
    std::array<float, 3> position{};       // +0x0c world position; set for kind 2
    float unknown_18 = 0.0f;               // +0x18 whole numbers 0 to 13
    float unknown_1c = 0.0f;               // +0x1c whole numbers 0 to 50
    float unknown_20 = 0.0f;               // +0x20 seconds within the length
    float length = 0.0f;                   // +0x24 seconds: the sound file's own length
    std::array<float, 4> unknown_28{};     // +0x28 set in one file (volcano1)
    float unknown_38 = 0.0f;               // +0x38 set in 14 files
    uint32_t loop = 0;                     // +0x3c 1 for looping sounds
    float min_distance = 0.0f;             // +0x40
    float max_distance = 0.0f;             // +0x44
    uint32_t saved_pointer_48 = 0;         // +0x48 an address from the saving program
    std::vector<SeqSound> sounds;          // the rest of the file; the count is not stored
};

} // namespace lu::assets
