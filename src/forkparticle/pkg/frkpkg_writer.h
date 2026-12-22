#pragma once
#include "forkparticle/pkg/frkpkg_types.h"

#include <vector>

namespace lu::assets {

// Byte-identical to the source for any FrkPkgFile the parser returned.
std::vector<uint8_t> frkpkg_write(const FrkPkgFile& f);

} // namespace lu::assets
