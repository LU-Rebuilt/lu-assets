#pragma once
#include "fmod/fev/fev_types.h"
#include "fmod/fsb/fsb_types.h"

#include <functional>
#include <vector>

namespace lu::assets {

// What of a project plays one sample of a bank.
struct FevSampleUse {
    std::vector<size_t> definitions;       // places in FevFile::sound_definitions
    std::vector<uint32_t> segments;        // IDs of music segments
};

// `sample` is the bank's header for it: a waveform whose definition no event plays can have the
// place of a sample that is not its own (fsb_sample_built_from), and is left out.
FevSampleUse fev_sample_use(const FevFile& fev, const std::string& bank, uint32_t index, const FsbSampleHeader& sample);

// Writes what the project notes about a sample's length, as Designer does when it builds: the
// length of its waveforms in milliseconds, rounded down, and the length of music segments, which
// is their longest file's in whole beats. `seconds` gives a bank's sample its length, for this
// sample the new one. Bank names are compared without case. Nothing else changes.
void fev_set_sample_length(FevFile& fev, const std::string& bank, uint32_t index, const FsbSampleHeader& sample, uint32_t frames,
                           uint32_t rate, const std::function<double(const std::string& bank, uint32_t index)>& seconds);

} // namespace lu::assets
