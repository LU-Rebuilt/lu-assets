#pragma once
#include "fmod/fsb/fsb_types.h"
#include "fmod/fsb/fsb_writer.h"

#include <span>
#include <string>
#include <vector>

namespace lu::assets {

// Putting another sound in place of a bank's sample. fsb_replace_samples (fsb_writer.h) builds
// the bank; what is here makes a sound file's audio into a sample.

// Audio as a bank stores it, with what a sample header says about it.
struct FsbSound {
    std::vector<uint8_t> audio;
    uint32_t frames = 0;        // sample frames, all channels together one
    uint32_t rate = 0;
    uint16_t channels = 0;
    int mpeg_layer = 0;         // 2 or 3; 0: 16-bit PCM
    uint32_t loop_start = 0, loop_end = 0;  // the last frame of the loop belongs to it
};

// An .mp2 or .mp3 file's frames, not encoded again. Tags around them and the frame of
// information that encoders put first in an .mp3 are left out. Layer II frames follow each
// other as they are; each Layer III frame gets zeros up to a multiple of 4 bytes, without which
// FMOD loses its place (the banks' MPEG_PADDED4 option, 0x40). Throws FsbError with the reason
// when the file has something no bank of the game has: a changing bitrate, sample rate or number
// of channels, checksums, Layer I, MPEG 2.5, or damage.
FsbSound fsb_sound_from_mpeg(std::span<const uint8_t> file);

// Throws FsbError unless there are 1 or 2 channels of whole frames.
FsbSound fsb_sound_from_pcm16(std::span<const int16_t> samples, uint16_t channels, uint32_t rate);

// The header of a sample that gets this audio: the name and the settings of the old one, with
// length, size, loop points, frequency, channels and encoding of the new.
FsbSampleHeader fsb_header_for(const FsbSampleHeader& old, const FsbSound& sound);

// Whether FMOD Ex 4.32.06, the game's version, can play a bank whose samples are encoded like
// this. MPEG samples of either layer, any rate and any bitrate go together, but PCM and MPEG
// never do, however the bank is loaded: FMOD decodes the whole bank as its first sample is
// encoded. What comes out is noise, silence or a crash. Found by playing such banks with the
// game's own FMOD; no bank of the game has both.
bool fsb_mix_plays(std::span<const FsbSampleHeader> samples);

// ── samples added and taken out ─────────────────────────────────────────────

// The header of a new sample as Designer builds one: the values that all 10,506 samples of
// the client share. The name is cut to the 29 characters there is room for.
FsbSampleHeader fsb_new_sample(std::string_view source_file, const FsbSound& sound);

// A bank without samples, with the options of the client's banks.
FsbFile fsb_new_bank();

// A bank of these samples, with the options of `like`. `checksum`: fsb_bank_checksum of the
// samples' source files, which the project's .fev has to have too. With the samples of a bank
// that Designer built, it is that bank again.
std::vector<uint8_t> fsb_build(const FsbFile& like, std::span<const FsbSampleReplacement> samples, std::array<uint32_t, 2> checksum);

} // namespace lu::assets
