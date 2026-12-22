#pragma once
#include "gamebryo/nif/nif_types.h"
#include <array>
#include <filesystem>
#include <string_view>

namespace lu::modular {

using Point = std::array<float, 3>;
struct Instance {
    int32_t lot{}, slot{};
    std::filesystem::path asset;
    assets::NifFile nif;
    // Where the part's root goes in assembly space, before the station rotation: the node of
    // its parent it is attached to, with that node's axes and scale.
    Point offset{};
    std::array<Point,3> basis{{{1,0,0},{0,1,0},{0,0,1}}}; // the node's axes
    float scale = 1;
};
struct Assembly {
    int32_t build_type{};
    std::filesystem::path database;
    assets::Quat rotation;
    std::vector<Instance> parts;
    // LOTs whose parent has no node of the connection's name. The client leaves these out.
    std::vector<int32_t> unattached;
};

std::vector<int32_t> parse_lots(std::string_view assembly_part_lots);
// Read an unpacked client's cdclient.fdb and resolve assets beneath res.
Assembly assemble(const std::filesystem::path& client, std::string_view assembly_part_lots,
                  size_t max_mesh_bytes = 64u << 20);

} // namespace lu::modular
