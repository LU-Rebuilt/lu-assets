#pragma once
#include "fmod/fsb/fsb_types.h"

namespace lu::assets {

// Decrypt an FSB file in-place using the given key string.
//
// FMOD cipher (fmodex.dll FUN_10040d7e):
//   plaintext[i] = bit_reverse(ciphertext[i]) XOR key[i % key_len]
//
// The encrypted region is the 48-byte main header plus all sample headers
// (bytes 0 .. 48+shdrsize). Audio data beyond that is plaintext.
// Returns true if decryption produced a valid FSB4/FSB5 magic; on false, data is
// left unchanged.
bool fsb_decrypt(std::vector<uint8_t>& data, std::string_view key = FSB_LU_KEY);

// Decrypt with whichever known LU key (FSB_LU_KEYS) yields a valid magic. Returns
// the key used, or an empty view if none did (data is then unchanged).
std::string_view fsb_decrypt_any(std::vector<uint8_t>& data);

// Parse a decrypted FSB file (call fsb_decrypt first if encrypted).
FsbFile fsb_parse(std::span<const uint8_t> data);

// The audio bytes of sample `index`: samples follow each other from data_offset,
// each compressed_size bytes padded with zeros to a multiple of 32 bytes (checked on
// all 1,962 LU FSBs). Throws FsbError if the sample runs past the data.
std::span<const uint8_t> fsb_sample_data(const FsbFile& fsb, std::span<const uint8_t> decrypted,
                                         size_t index);

// The source file a sample was built from, as far as the bank and FEV record it:
// its length, and the loop region it marked (a WAV smpl loop), if any.
struct FsbSource {
    uint32_t frames = 0;
    bool has_loop = false;
    uint32_t loop_start = 0, loop_end = 0;   // source frames, end inclusive
};

// What Designer 4.32 did with the source (checked against fmod_designercl.exe 4.32.09):
// - The encoder pads the audio to whole MPEG frames (1152 samples), so the source had
//   between length_samples - 1151 and length_samples frames; length_ms, the FEV
//   waveform's length in whole milliseconds (rounded down), narrows that further.
// - A sample a one-shot sound plays keeps the source's loop points: its own loop
//   region, or else 0 to the source's last frame. So loop_end + 1 is the source
//   length when no region was marked.
// - A sample a looping sound plays (loop mode 0 or 2) has its loop points scaled to
//   the padded length: p * length_samples / frames, rounded; no region becomes 0 to
//   length_samples - 1.
// Where the bank and FEV leave the length open, the shortest consistent length is
// used: every choice builds the same bank. `looped` says whether a looping sound
// plays the sample; pass length_ms when a FEV waveform plays it (0 for interactive
// music and unreferenced samples). Checked on the 10,506 samples of the 1.10.64 banks.
FsbSource fsb_source(const FsbSampleHeader& sample, uint32_t length_ms = 0, bool looped = false);

// An MPEG sample's audio as standalone MPEG streams, one per channel pair. A
// sample of one or two channels is one stream: Layer II frames back to back, Layer III
// frames each padded with zeros to a multiple of 4 bytes, left out here. A sample
// of more channels holds one stream per pair, their frames alternating (pair 0,
// pair 1, ..., pair 0, ...) and each frame padded with zeros to a multiple of 16
// bytes (seen on the 4- and 6-channel samples of pre-release clients). Trailing zero
// padding is dropped. Throws FsbError on data that is not whole frames.
std::vector<std::vector<uint8_t>> fsb_mpeg_streams(std::span<const uint8_t> sample_data, uint16_t channels);

// The size of the MPEG audio frame whose header starts data[at], or 0 if none does.
size_t fsb_mpeg_frame_size(std::span<const uint8_t> data, size_t at);

// The first MPEG audio frame header of an MPEG sample (FSB sample mode bit 0x200):
// layer (1-3) and bitrate in kbit/s. Returns false if the data starts with no frame.
struct FsbMpegInfo { int layer = 0; int bitrate_kbps = 0; int version = 0; };
bool fsb_mpeg_info(std::span<const uint8_t> sample_data, FsbMpegInfo& out);

// Read the two u32 bank checksums from a decrypted FSB4 header.
// These are the 8 bytes at offset 24 (the "reserved" field in FSB4).
// They match verbatim the fsb_checksum[2] field stored in the paired FEV bank.
//
// Returns {0, 0} if the data is too short or not FSB4.
std::array<uint32_t, 2> fsb_read_bank_checksums(std::span<const uint8_t> decrypted_header);

// Decrypt FSB header (if needed) and return the bank checksums.
// Convenience wrapper: decrypts into a local buffer, extracts checksums.
std::array<uint32_t, 2> fsb_extract_bank_checksums(std::span<const uint8_t> data,
                                                    std::string_view key = FSB_LU_KEY);

} // namespace lu::assets
