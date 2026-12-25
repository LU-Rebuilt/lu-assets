#pragma once
#include "microsoft/dds/dds_types.h"

namespace lu::assets {

// Parse DDS header. Does NOT decompress pixel data — returns metadata
// and the offset where pixel data starts for the renderer to consume.
DdsFile dds_parse_header(std::span<const uint8_t> data);

// Throws DdsError, saying how much is missing, for a file that ends before the surface data
// its header describes (DdsFile::truncated). The client does not check: it loads such a file
// and shows whatever memory held where the data is missing, so tools must refuse it.
void dds_require_complete(const DdsFile& dds);

} // namespace lu::assets
