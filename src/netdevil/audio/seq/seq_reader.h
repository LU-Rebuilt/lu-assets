#pragma once
#include "netdevil/audio/seq/seq_types.h"

#include <span>

namespace lu::assets {

// Throws SeqError for a version other than 1 or a size that is not 76 + n * 148 bytes.
SeqFile seq_parse(std::span<const uint8_t> data);

} // namespace lu::assets
