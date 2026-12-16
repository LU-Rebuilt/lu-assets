#include "netdevil/archive/pk/pack_catalog.h"

#include <cctype>

namespace lu::assets {

std::string pack_catalog_path(std::string_view path) {
    std::string p;
    p.reserve(path.size() + 11);
    for (unsigned char c : path) p.push_back(c == '/' ? '\\' : static_cast<char>(std::tolower(c)));
    static constexpr std::string_view kPrefix = "client\\res\\";
    if (auto at = p.find(kPrefix); at != std::string::npos) return p.substr(at);
    std::string_view rest = p;
    while (rest.substr(0, 2) == ".\\") rest.remove_prefix(2);
    while (!rest.empty() && rest.front() == '\\') rest.remove_prefix(1);
    if (rest.substr(0, 4) == "res\\") rest.remove_prefix(4);
    return std::string(kPrefix) + std::string(rest);
}

uint32_t pack_catalog_crc(std::string_view bytes) {
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char c : bytes) {
        crc ^= static_cast<uint32_t>(c) << 24;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
    }
    return crc;
}

uint32_t pack_catalog_key(std::string_view path) {
    std::string s = pack_catalog_path(path);
    s.append(4, '\0');
    return pack_catalog_crc(s);
}

} // namespace lu::assets
