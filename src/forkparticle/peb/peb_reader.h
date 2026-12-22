#pragma once
#include "forkparticle/peb/peb_types.h"

#include <span>

namespace lu::assets {

// Throws PebError or PsbError when the emitters do not follow the layout.
PebFile peb_parse(std::span<const uint8_t> data);

} // namespace lu::assets
