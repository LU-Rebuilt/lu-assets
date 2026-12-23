#pragma once
#include "scaleform/gfx/gfx_types.h"

namespace lu::assets {

// Parse a GFx/SWF file.  Decompresses CFX/CWS, parses the RECT, frame info,
// and all tag records.  All tag payloads stored as raw bytes.
GfxFile gfx_parse(std::span<const uint8_t> data);

// The tag records from `pos` up to and including the End tag; pos moves behind it. Also for
// the tags inside a sprite (tag 39, after its ID and frame count).
std::vector<GfxTag> gfx_parse_tags(std::span<const uint8_t> data, size_t& pos);

} // namespace lu::assets
