#pragma once
#include "forkparticle/pkg/frkpkg_types.h"

#include <span>

namespace lu::assets {

// Throws FrkPkgError if the entries do not fill the file exactly.
FrkPkgFile frkpkg_parse(std::span<const uint8_t> data);

} // namespace lu::assets
