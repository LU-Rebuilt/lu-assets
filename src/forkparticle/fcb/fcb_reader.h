#pragma once
#include "forkparticle/fcb/fcb_types.h"

#include <span>

namespace lu::assets {

// Throws FcbError if the size does not match the force count.
FcbFile fcb_parse(std::span<const uint8_t> data);

} // namespace lu::assets
