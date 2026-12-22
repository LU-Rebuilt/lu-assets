#pragma once
#include "gamebryo/nff/nff_types.h"

#include <vector>

namespace lu::assets {

// Byte-identical to the source for any NffFile the parser returned.
std::vector<uint8_t> nff_write(const NffFile& f);

} // namespace lu::assets
