#pragma once

#include <cstdint>
#include <span>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// SD0 (Segmented Data 0) decompression.
//
// Format: 5-byte header ("sd0\x01\xff") followed by repeating chunks of
// [u32 compressed_size][zlib_compressed_data]. Each chunk is its own zlib
// stream and inflates to at most 256 KiB (the client's chunk buffer); a
// size-0 chunk is skipped.

struct Sd0Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Header magic: "sd0" + 0x01 + 0xFF
inline constexpr uint8_t SD0_MAGIC[] = {0x73, 0x64, 0x30, 0x01, 0xFF};
inline constexpr size_t SD0_HEADER_SIZE = 5;

// Largest a chunk may inflate to (the client's 0x40000-byte buffer); the
// writer cuts its input into chunks of this size.
inline constexpr size_t SD0_CHUNK_SIZE = 262144;
} // namespace lu::assets
