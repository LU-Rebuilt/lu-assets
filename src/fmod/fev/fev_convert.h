#pragma once
#include "fmod/fev/fev_types.h"

#include <string>
#include <vector>

namespace lu::assets {

// Version written by FMOD Designer 4.32 and read by the FMOD Ex 4.32 event system
// that LEGO Universe 1.10.64 ships (fmod_event.dll 4.32.06).
inline constexpr uint32_t FEV_VERSION_LU_1_10_64 = 0x00400000;

struct FevDowngradeOptions {
    // Which of the RIFF file's languages supplies each bank's FSB checksum. FEV1
    // holds one checksum per bank; a RIFF file holds one per language.
    uint32_t language = 0;
    // Accept settings version 0x00400000 cannot express (see fev_downgrade_to_v40)
    // and drop them, listing each in the report. Off: such a file throws FevError.
    bool allow_lossy = false;
    // Keep the global play modes of music segments, for a project that Designer 4.35 or newer
    // builds. The 4.32 runtime does not play such segments.
    bool keep_global_segment_modes = false;
};

struct FevDowngradeReport {
    // One line per setting that was dropped or changed (only with allow_lossy).
    std::vector<std::string> lossy;
    // Informational notes (e.g. which language's checksums were used).
    std::vector<std::string> notes;
};

// Convert a FevFile read from a newer FEV (the RIFF container of Designer 4.36+, version
// 0x00410000-0x00450000) to version 0x00400000, to be written as FEV1 by fev_write.
//
// The two versions are one grammar (see FevParseContext in fev_reader.cpp), so the
// conversion is exact except for what 0x00400000 has no field for:
//   - sound-definition play modes newer Designers added (packed words with no older
//     FevPlayMode; fev_play_mode_from_v41 returns false),
//   - the global play modes of music segments (written as the same mode without "global"),
//   - position_randomization_min on events and sound-definition configs,
//   - auto_distance_filtering on events (and its centre frequency),
//   - banks whose languages carry different checksums, or a non-zero per-language word.
// Anything else is carried over unchanged: STRR names become inline strings, EPRP
// points are copied into their envelopes, wavetable bank indices become bank names.
// The header's two name-pool sizes and the manifest entries that count inline
// strings (0x1a envelope names, 0x1f wavetable bank names) are recomputed the way
// Designer 4.32 computes them (Project::writeBinary, fmod_designercl.exe 4.32.09
// @ 0044f32b); every other manifest entry is the same in both versions.
FevFile fev_downgrade_to_v40(const FevFile& in, const FevDowngradeOptions& options = {},
                             FevDowngradeReport* report = nullptr);

// The two FEV1 header name-pool sizes, as Designer 4.32 computes them: per sound
// definition, align4(strlen(name) + 1) plus 24 (first) or 32 (second) bytes per
// waveform. Checked against all 42 FEV files of the 1.10.64 client.
void fev_compute_name_pool_sizes(const FevFile& fev, uint32_t& sound_def_pool,
                                 uint32_t& waveform_pool);

} // namespace lu::assets
