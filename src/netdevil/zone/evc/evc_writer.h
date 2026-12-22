#pragma once
#include "netdevil/zone/evc/evc_types.h"

#include <vector>

namespace lu::assets {

// Writes the layout every shipped .evc has. Colors are written with 6 decimals and
// positions with 2, or with as many digits as it takes to read back the same value.
std::vector<uint8_t> evc_write(const EvcFile& f);

} // namespace lu::assets
