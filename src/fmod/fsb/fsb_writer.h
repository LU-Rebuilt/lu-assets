#pragma once
#include "fmod/fsb/fsb_types.h"

#include <array>
#include <span>
#include <string>
#include <string_view>

namespace lu::assets {

// Serialize an FsbFile back to decrypted FSB4 bytes. Byte-identical to the
// decrypted source for any FsbFile produced by fsb_parse(): every header field
// (including bank_checksums and header_reserved, both preserved verbatim rather
// than recomputed — see fsb_types.h for why) is written back as read.
//
// The audio sample data itself is not modeled on FsbFile (only per-sample metadata
// is), so the caller must supply `original_decrypted_data` — the same buffer that
// was passed to fsb_parse() (or the output of fsb_decrypt()) — and the writer slices
// each sample's audio bytes out of it via FsbFile::data_offset and each sample's
// compressed_size, mirroring how fsb_extract's own extraction logic locates sample
// data. This follows the same pattern as psb_write()'s `original_data` parameter.
std::vector<uint8_t> fsb_write(const FsbFile& fsb, std::span<const uint8_t> original_decrypted_data);

// Encrypt an FSB4 buffer (the inverse of fsb_decrypt) using the given key:
//   ciphertext[i] = bit_reverse(plaintext[i] XOR key[i % key_len])
// This is NOT the same operation run twice — decrypt applies bit_reverse first and
// XORs after (plaintext[i] = bit_reverse(ciphertext[i]) XOR key[i % key_len]), so
// naively calling fsb_decrypt() on plaintext does not produce valid ciphertext (the
// two operations only coincidentally agree ~7% of the time per-byte). Encrypts the
// entire buffer (header and audio data alike), matching fsb_decrypt()'s full-file
// coverage. Round-trips: fsb_decrypt(fsb_encrypt(data)) == data.
std::vector<uint8_t> fsb_encrypt(std::span<const uint8_t> decrypted_data,
                                  std::string_view key = FSB_LU_KEY);

// Serialize an FsbFile whose audio comes as one buffer per sample (each sample's
// encoded bytes, as fsb_sample_data returns them): each is padded with zeros to a
// multiple of 32 bytes, as Designer lays them out. compressed_size and data_size
// must already agree with the buffers (checked). With the header fields as read and
// the samples from fsb_sample_data, the output equals fsb_write's.
std::vector<uint8_t> fsb_write_samples(const FsbFile& fsb, const std::vector<std::vector<uint8_t>>& samples);

// The checksums FMOD Designer 4.32 writes into an FSB4 header, from its FSB
// writer (fsbank_file.cpp in fmod_designercl.exe: FUN_00402840 builds the bank,
// FUN_004039b0 the bank checksum, FUN_00403420 the header).

// The name Designer derives from a source file: no folders, no extension. The
// sample header keeps its first 29 characters; the bank checksum all of it.
std::string fsb_sample_name(std::string_view source_file);

// Whether a bank sample was built from `source_file`: its header name is the file's
// fsb_sample_name cut to 29 characters (Designer 4.32), or the file name with its
// extension cut to the 30-byte field (older Designer builds); case is ignored. A FEV
// waveform whose sound definition no event plays keeps a stale sample index, whose
// sample was built from another file (see fdp/README.md).
bool fsb_sample_built_from(const FsbSampleHeader& sample, std::string_view source_file);

// Header offset 24 (FsbFile::bank_checksums, also the FEV bank's fsb_checksum):
// the first 8 bytes of the MD5 of every sample's name (fsb_sample_name of its
// source file, in bank order) run together. (A subsound built from several files
// adds "_et_al" to its name; LU has none.) Checked on every bank of the 1.10.64 FEVs
// whose sample names the FEV holds.
std::array<uint32_t, 2> fsb_bank_checksum(std::span<const std::string> source_files);

// Header offset 32 (FsbFile::header_reserved): the MD5 of the sample headers (as
// written, without the padding after them), then of the 48-byte header with its
// checksum fields (offsets 24-47) zero. The audio is not part of it. Matches all
// 98 1.10.64 FSBs and every pre-release 1.11 FSB.
std::array<uint8_t, 16> fsb_header_md5(const FsbFile& fsb);

} // namespace lu::assets
