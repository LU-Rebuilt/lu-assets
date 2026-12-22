#pragma once
#include "netdevil/zone/evc/evc_types.h"

#include <span>

namespace lu::assets {

EvcFile evc_parse(std::span<const uint8_t> data);

} // namespace lu::assets
