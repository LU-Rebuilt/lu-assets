#include "netdevil/macros/scm/scm_reader.h"

#include <cstdlib>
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

std::vector<ScmStep> scm_run_steps(const ScmFile& f) {
    std::vector<ScmStep> out;
    std::optional<int> pause;
    for (const TextLine& line : f.lines) {
        std::string_view t = line.text;
        while (!t.empty() && t.back() == ' ') t.remove_suffix(1);
        if (t.empty() || t[0] == '#') continue;
        if (t[0] == '-') {
            if (t.size() > 1 && t[1] == 'p') pause = std::atoi(std::string(t.substr(2)).c_str());
            continue;
        }
        out.push_back({std::string(t), pause});
    }
    return out;
}

} // namespace lu::assets
