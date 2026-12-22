#pragma once
#include "netdevil/audio/seq/seq_types.h"

#include <vector>

namespace lu::assets {

// Byte-identical to the source for any SeqFile the parser returned.
std::vector<uint8_t> seq_write(const SeqFile& f);

} // namespace lu::assets
