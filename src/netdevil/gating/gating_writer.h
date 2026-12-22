#pragma once
#include "netdevil/gating/gating_types.h"

#include <vector>

namespace lu::assets {

// Writes one tag per line. The shipped file is laid out by hand, so the text differs; the content does not. To keep the text as it is, edit the XmlDocument (common/xml) instead.
std::vector<uint8_t> gating_write(const GatingFile& f);

} // namespace lu::assets
