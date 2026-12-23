#pragma once
// dds_pixels.h — a DDS file's picture as plain RGBA, and the other way.

#include "microsoft/dds/dds_types.h"

#include <vector>

namespace lu::assets {

struct DdsImage {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;  // 4 bytes per pixel, rows from the top
};

// The largest level of the first face: DXT1, DXT3, DXT5, and uncompressed 16, 24 and 32 bit by
// their masks. Throws DdsError for other formats and for a file that ends early.
DdsImage dds_decode(std::span<const uint8_t> data);

// An uncompressed 32-bit DDS without mip levels, with the header fields the client's own ones
// of that kind have. Throws DdsError if rgba is not width * height * 4 bytes.
std::vector<uint8_t> dds_encode_rgba(uint32_t width, uint32_t height, std::span<const uint8_t> rgba);

} // namespace lu::assets
