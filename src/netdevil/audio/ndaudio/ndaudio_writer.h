#pragma once
#include "netdevil/audio/ndaudio/ndaudio_types.h"

#include <vector>

namespace lu::assets {

// Serialize NDAudioMixer.dat. Byte-identical to the input for any file from
// ndmixer_parse. Throws NdAudioError if a name does not fit its field or a keyframe
// has the wrong number of values for its effect type.
std::vector<uint8_t> ndmixer_write(const NdMixerFile& f);

// Serialize NDAudioMetaEvents.dat. Byte-identical to the input for any file from
// ndmetaevents_parse. Throws NdAudioError if a name or GUID does not fit its field.
std::vector<uint8_t> ndmetaevents_write(const NdMetaEventsFile& f);

} // namespace lu::assets
