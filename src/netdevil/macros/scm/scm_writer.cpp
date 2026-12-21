#include "netdevil/macros/scm/scm_writer.h"

namespace lu::assets {

std::vector<uint8_t> scm_write(const ScmFile& f) {
    if (auto problem = text_lines_problem(f.lines); !problem.empty()) {
        throw ScmError("scm_write: " + problem);
    }
    return join_lines(f.lines);
}

} // namespace lu::assets
