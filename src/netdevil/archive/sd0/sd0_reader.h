#pragma once
#include "netdevil/archive/sd0/sd0_types.h"

namespace lu::assets {

// Check if data starts with the SD0 magic header.
bool sd0_is_compressed(std::span<const uint8_t> data);

// Decompress SD0 data. Throws Sd0Error on invalid data or decompression failure.
std::vector<uint8_t> sd0_decompress(std::span<const uint8_t> data);

// Size of the SD0 stream at the start of `data`. Smaller than data.size() only for SD0 as
// cut from a pack: somebody took the uncompressed size instead of the compressed one, so the
// whole stream is followed by the pack's divider ff 00 00 dd 00 and bytes of the next
// records, or by a divider that the end of the data cuts short. Anything else after the
// chunks is not taken for a tail, and sd0_decompress refuses it.
size_t sd0_stream_size(std::span<const uint8_t> data);

// A file's own content: what it inflates to if it is an SD0 stream, with or without the
// tail described at sd0_stream_size, else the bytes as they are. For code that loads game
// files from disk, where some are still compressed under their final names (the 1.7.45 and
// 1.9.76 dumps have 615 such .lvl, .luz, .raw, .ast, .lutriggers, .evc and .fdb files). The
// format parsers and sd0_decompress do not do this: it is for the caller to ask for.
// Throws Sd0Error if the stream is damaged.
std::vector<uint8_t> sd0_unwrap(std::vector<uint8_t> data);

} // namespace lu::assets
