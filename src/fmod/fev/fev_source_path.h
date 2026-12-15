#pragma once
// Where a FEV waveform's file sat in NetDevil's audio source tree.
//
// A waveform's file name is as the project stored it: relative to the project's
// audio source directory ("ambience/avant gardens/wind_1.wav"), relative to the
// project file ("../../source/pets/..."), or absolute on the source drive
// ("Z:\lwo\3_working\Audio\Source\..."). The wavebank listings shipped with a
// pre-release client (.lst, "C:\_depot\LWO\3_working\Audio\Source\creatures\...")
// show the root all three share: the "Audio\Source" folder.

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "fmod/fev/fev_types.h"

namespace lu::assets {

// The file's path below Audio/Source, with '/' separators ("ambience/wind_1.wav"),
// or "" when the name does not place it there (an absolute path elsewhere, a
// relative path climbing out of the project to anything but "source").
std::string fev_source_path(std::string_view waveform_filename);

// The bank samples only looping sounds play (sound instances with loop mode 0, loop
// and cut off, or 2, loop and play to end; none one-shot), as (bank name lowercased,
// sample index). Designer scales such a sample's loop points to its padded length
// (see fsb_source); a sample any one-shot sound also plays keeps them.
std::set<std::pair<std::string, uint32_t>> fev_looped_samples(const FevFile& fev);

} // namespace lu::assets
