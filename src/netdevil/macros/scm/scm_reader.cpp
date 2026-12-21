#include "netdevil/macros/scm/scm_reader.h"

#include <string_view>

namespace lu::assets {

ScmFile scm_parse(std::span<const uint8_t> data) {
    ScmFile scm;
    scm.lines = split_lines(data);
    return scm;
}

std::vector<std::string> scm_commands(const ScmFile& f) {
    std::vector<std::string> out;
    for (size_t i = 0; i < f.lines.size(); ++i) {
        std::string_view t = f.lines[i].text;
        if (i == 0 && t.substr(0, 3) == "\xEF\xBB\xBF") t.remove_prefix(3);
        size_t start = t.find_first_not_of(" \t");
        if (start == std::string_view::npos || t[start] != '/') continue;
        out.emplace_back(t.substr(start));
    }
    return out;
}

} // namespace lu::assets
