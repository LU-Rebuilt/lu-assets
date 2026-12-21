#pragma once
#include "microsoft/tga/tga_types.h"

namespace lu::assets {

// Load a TGA image from raw file data. Decodes to RGBA (4 channels) by default.
TgaImage tga_load(std::span<const uint8_t> data);

// Parse the TGA container structurally (header, image ID, color map, stored pixel
// data, extension/developer bytes, footer) without decoding pixels. Throws TgaError
// when an area runs past the end of the file or RLE packets do not decode to
// width*height pixels. Round-trips byte-identically through tga_write.
TgaFile tga_parse(std::span<const uint8_t> data);

// Bytes of stored pixel data at data[pos] for a TGA with h's header fields (for RLE
// types, the packets covering width*height pixels). Throws TgaError when the data
// ends first, or for an unknown image type.
size_t tga_image_data_size(const TgaFile& h, std::span<const uint8_t> data, size_t pos);

} // namespace lu::assets
