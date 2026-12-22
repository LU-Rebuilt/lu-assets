#pragma once
#include "netdevil/gating/gating_types.h"

#include <span>

namespace lu::assets {

// Throws GatingError if the file is not a <GatingOptions> document.
GatingFile gating_parse(std::span<const uint8_t> data);

} // namespace lu::assets
