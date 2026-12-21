#pragma once
#include "netdevil/zone/zal/zal_types.h"

#include <vector>

namespace lu::assets {

// Serialize to the on-disk text: every line's text and terminator, in order (so any edit
// to `lines` is written). Byte-identical to the source for any ZalFile the parser
// returned. Throws ZalError for lines that would not read back as themselves (see
// text_lines_problem).
std::vector<uint8_t> zal_write(const ZalFile& f);

} // namespace lu::assets
