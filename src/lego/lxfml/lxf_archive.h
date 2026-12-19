#pragma once
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace lu::assets {
// Return one unique, case-insensitive root entry without writing archive data to disk.
std::vector<std::uint8_t> read_brick_archive_entry(std::span<const std::uint8_t>,std::string_view name,
                                                   std::size_t max_bytes);
inline std::vector<std::uint8_t> read_lxf(std::span<const std::uint8_t> bytes,std::size_t max_bytes) {
    return read_brick_archive_entry(bytes,"IMAGE100.LXFML",max_bytes);
}
}
