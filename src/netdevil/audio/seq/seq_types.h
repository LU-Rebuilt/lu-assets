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

// One sound of the sequence (148 bytes). The names are the labels of NetDevil's
// SequenceEditor.exe, which wrote these files; see README.md.
struct SeqSound {
    // wchar_t[64]: the sound's name without folder or extension, its NUL, then filler
    // (0xFD bytes from the debug heap, or zeros). Kept so the file comes back unchanged.
    std::array<uint16_t, 64> name_raw{};
    float start_time = 0.0f;         // +0x80 seconds; 0 in nearly every file
    float frequency = 100.0f;        // +0x84 "Frequency Base", percent
    float frequency_random = 0.0f;   // +0x88 "Freq. Random Amount"
    float volume = 100.0f;           // +0x8c "Volume Base", percent
    float volume_random = 0.0f;      // +0x90 "Volume Random Amount"

    std::string name() const;             // UTF-8
    void set_name(const std::string& s);  // UTF-8, zero-fills the rest; throws past 63 units
};

// Sound sequence (.seq): how one or more sounds play, from before the game moved to FMOD
// event projects.
struct SeqFile {
    uint32_t version = 1;                  // +0x00 1 in every file
    uint32_t saved_pointer_04 = 0;         // +0x04 an address of the editor
    uint32_t kind = 1;                     // +0x08 0 free slot, 1 sound, 2 sound with a
                                           // position, 3 "Music Script"; see README.md
    std::array<float, 3> position{};       // +0x0c world position; set in 12 files
    float loop_restart_delay = 0.0f;       // +0x18 "Looping delay restart time"
    float loop_random_delay = 0.0f;        // +0x1c "Looping delay random time"
    float saved_start_time = 0.0f;         // +0x20 state of a sequence saved while playing
    float length = 0.0f;                   // +0x24 seconds
    std::array<float, 4> saved_state_28{}; // +0x28 state while playing; set in volcano1 only
    float saved_next_start = 0.0f;         // +0x38 state while playing; set in 14 files
    uint32_t loop = 0;                     // +0x3c "Looping Sequence"
    float inner_cone = 0.0f;               // +0x40 "Inner sound cone"
    float outer_cone = 0.0f;               // +0x44 "Outer sound cone"
    uint32_t saved_pointer_48 = 0;         // +0x48 an address of the editor
    std::vector<SeqSound> sounds;          // the rest of the file; the count is not stored
};

} // namespace lu::assets
