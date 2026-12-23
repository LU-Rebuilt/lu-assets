#pragma once
#include "scaleform/gfx/gfx_types.h"

namespace lu::assets {

// Write a GFx/SWF file from its header fields, tags and trailing bytes (swf_data is not
// used, file_length_field is computed). Byte-identical to the source for every .gfx of the
// client history; compressed files depend on zlib producing the same stream.
std::vector<uint8_t> gfx_write(const GfxFile& f);

// A RECT with at least `bits` bits per number, more if it needs them.
std::vector<uint8_t> gfx_write_rect(const GfxRect& rect, int bits);

// The tag records, as gfx_parse_tags reads them.
std::vector<uint8_t> gfx_write_tags(const std::vector<GfxTag>& tags);

} // namespace lu::assets
