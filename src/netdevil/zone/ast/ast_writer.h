#pragma once
#include "netdevil/zone/ast/ast_types.h"

#include <vector>

namespace lu::assets {

// Serialize to the on-disk text: each entry's prefix ("A:", "L:", "#"), text and
// terminator. Byte-identical to the source for any AstFile ast_parse returned; throws
// AstError for an entry that would not read back as itself (a line break inside text,
// an "Other" line that starts like another kind, a missing terminator before the end).
std::vector<uint8_t> ast_write(const AstFile& f);

} // namespace lu::assets
