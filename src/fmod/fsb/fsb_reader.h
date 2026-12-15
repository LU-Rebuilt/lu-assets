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
