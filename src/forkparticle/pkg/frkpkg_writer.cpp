#include "forkparticle/pkg/frkpkg_writer.h"

#include "common/binary_writer/binary_writer.h"

#include <utility>

namespace lu::assets {

std::vector<uint8_t> frkpkg_write(const FrkPkgFile& f) {
    BinaryWriter w;
    for (const auto& e : f.entries) {
        const size_t padding = (32 - e.data.size() % 32) % 32;
        w.write_bytes(e.name_raw.data(), e.name_raw.size());
        w.write_u32(static_cast<uint32_t>(0x40 + e.data.size() + padding));
        w.write_u32(0x40);
        w.write_u32(static_cast<uint32_t>(e.type));
        w.write_zeros(20);
        w.write_bytes(e.data.data(), e.data.size());
        w.write_zeros(padding);
    }
    return std::move(w.data());
}

} // namespace lu::assets
