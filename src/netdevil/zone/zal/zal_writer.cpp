#include "netdevil/zone/zal/zal_writer.h"

namespace lu::assets {

std::vector<uint8_t> zal_write(const ZalFile& f) {
    if (auto problem = text_lines_problem(f.lines); !problem.empty()) {
        throw ZalError("zal_write: " + problem);
    }
    return join_lines(f.lines);
}

} // namespace lu::assets
