#pragma once
#include "forkparticle/fcb/fcb_types.h"

#include <vector>

namespace lu::assets {

// Byte-identical to the source for any FcbFile the parser returned.
std::vector<uint8_t> fcb_write(const FcbFile& f);

} // namespace lu::assets
