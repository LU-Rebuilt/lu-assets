#pragma once
#include "gamebryo/nff/nff_types.h"

#include <span>

namespace lu::assets {

// Throws NffError for a version other than 3, or data that does not fill the file exactly.
NffFile nff_parse(std::span<const uint8_t> data);

} // namespace lu::assets
