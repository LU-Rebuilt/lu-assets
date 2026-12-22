#pragma once
#include "netdevil/zone/hfv/hfv_types.h"

#include <span>

namespace lu::assets {

// Throws HfvError if the file is not a <vignette> document.
HfvFile hfv_parse(std::span<const uint8_t> data);

} // namespace lu::assets
