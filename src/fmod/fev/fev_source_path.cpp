#include "fmod/fev/fev_source_path.h"

#include <algorithm>
#include <cctype>

namespace lu::assets {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::string fev_source_path(std::string_view name) {
    std::string p(name);
    std::replace(p.begin(), p.end(), '\\', '/');
    const bool absolute = (p.size() >= 2 && p[1] == ':') || p.rfind("//", 0) == 0;
    if (absolute) {
        const std::string key = "/audio/source/";
        size_t at = lower(p).find(key);
        return at == std::string::npos ? std::string() : p.substr(at + key.size());
    }
    if (p.rfind("../", 0) == 0) {
        while (p.rfind("../", 0) == 0) p.erase(0, 3);
        if (lower(p).rfind("source/", 0) != 0) return {};
        return p.substr(7);
    }
    while (p.rfind("./", 0) == 0) p.erase(0, 2);
    return p;
}

} // namespace lu::assets
