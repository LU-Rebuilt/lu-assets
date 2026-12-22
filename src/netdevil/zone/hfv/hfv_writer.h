#pragma once
#include "netdevil/zone/hfv/hfv_types.h"

#include <vector>

namespace lu::assets {

// Writes the layout every shipped .hfv has. Byte-identical to the source for all of them.
std::vector<uint8_t> hfv_write(const HfvFile& f);

} // namespace lu::assets
