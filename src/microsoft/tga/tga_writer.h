#pragma once
#include "microsoft/tga/tga_types.h"

#include <vector>

namespace lu::assets {

// Serialize a TgaFile from its fields. Byte-identical to the source file for any
// TgaFile produced by tga_parse. Throws TgaError when image_id, color_map or
// image_data does not match the header fields that give their sizes.
std::vector<uint8_t> tga_write(const TgaFile& tga);

} // namespace lu::assets
