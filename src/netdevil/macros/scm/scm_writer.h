#pragma once
#include "netdevil/macros/scm/scm_types.h"

#include <vector>

namespace lu::assets {

// Serialize to the on-disk text: every line's text and terminator, in order (so any edit
// to `lines` is written). Byte-identical to the source for any ScmFile the parser
// returned. Throws ScmError for lines that would not read back as themselves (see
// text_lines_problem).
std::vector<uint8_t> scm_write(const ScmFile& f);

} // namespace lu::assets
