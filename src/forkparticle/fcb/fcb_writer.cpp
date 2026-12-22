#include "forkparticle/fcb/fcb_writer.h"


#include <cstring>

namespace lu::assets {

std::vector<uint8_t> fcb_write(const FcbFile& f) {
    std::vector<uint8_t> bytes(4 + f.forces.size() * 0x40);
    const uint32_t count = static_cast<uint32_t>(f.forces.size());
    std::memcpy(bytes.data(), &count, 4);
    for (size_t i = 0; i < f.forces.size(); ++i) {
        std::memcpy(bytes.data() + 4 + i * 0x40, f.forces[i].name_raw.data(), 0x20);
        std::memcpy(bytes.data() + 4 + i * 0x40 + 0x20, &f.forces[i].force, 0x20);
    }
    if (!f.text_mode) return bytes;
    std::vector<uint8_t> out;
    out.reserve(bytes.size() + 8);
    for (uint8_t b : bytes) {
        if (b == 0x0A) out.push_back(0x0D);
        out.push_back(b);
    }
    return out;
}

} // namespace lu::assets
