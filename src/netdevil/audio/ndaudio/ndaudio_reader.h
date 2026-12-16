#pragma once
#include "netdevil/audio/ndaudio/ndaudio_types.h"

#include <span>

namespace lu::assets {

// Parse NDAudioMixer.dat. Throws NdAudioError on truncation, an unknown effect type,
// or bytes left over after the program list.
NdMixerFile ndmixer_parse(std::span<const uint8_t> data);

// Parse NDAudioMetaEvents.dat. Throws NdAudioError on truncation or trailing bytes.
NdMetaEventsFile ndmetaevents_parse(std::span<const uint8_t> data);

} // namespace lu::assets
