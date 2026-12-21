#include "netdevil/zone/zal/zal_reader.h"

#include <algorithm>

namespace lu::assets {

ZalFile zal_parse(std::span<const uint8_t> data) {
    ZalFile zal;
    zal.lines = split_lines(data);
    return zal;
}

std::vector<std::string> zal_asset_paths(const ZalFile& f) {
    std::vector<std::string> out;
    for (const TextLine& line : f.lines) {
        if (line.text.find_first_not_of(" \t\r") == std::string::npos) continue;
        std::string path = line.text;
        std::replace(path.begin(), path.end(), '\\', '/');
        out.push_back(std::move(path));
    }
    return out;
}

} // namespace lu::assets
