#include "forkparticle/fcb/fcb_reader.h"

#include "common/binary_reader/binary_reader.h"

#include <algorithm>
#include <cstring>

namespace lu::assets {

std::string FcbForce::name() const {
    auto end = std::find(name_raw.begin(), name_raw.end(), uint8_t{0});
    return {name_raw.begin(), end};
}

void FcbForce::set_name(const std::string& s) {
    if (s.size() >= name_raw.size()) throw FcbError("FCB: force name longer than 31 bytes");
    name_raw.fill(0);
    std::copy(s.begin(), s.end(), name_raw.begin());
}

FcbFile fcb_parse(std::span<const uint8_t> data) {
    FcbFile f;
    // Undo the text-mode newline translation: drop the 0x0D in front of each 0x0A.
    std::vector<uint8_t> bytes;
    bytes.reserve(data.size());
    for (uint8_t b : data) {
        if (b == 0x0A) {
            if (bytes.empty() || bytes.back() != 0x0D) {
                f.text_mode = false;
                break;
            }
            bytes.back() = 0x0A;
        } else {
            bytes.push_back(b);
        }
    }
    if (!f.text_mode) bytes.assign(data.begin(), data.end());

    if (bytes.size() < 4) throw FcbError("FCB: file too small for the force count");
    BinaryReader r(bytes);
    const uint32_t count = r.read_u32();
    if (r.remaining() != uint64_t{count} * 0x40)
        throw FcbError("FCB: " + std::to_string(count) + " forces need " +
                       std::to_string(uint64_t{count} * 0x40) + " bytes, the file has " +
                       std::to_string(r.remaining()));
    f.forces.resize(count);
    static_assert(sizeof(PsbForce) == 0x20);
    for (auto& force : f.forces) {
        std::memcpy(force.name_raw.data(), bytes.data() + r.pos(), 0x20);
        // Copied as bytes: the last two fields are leftovers that need not be valid floats.
        std::memcpy(&force.force, bytes.data() + r.pos() + 0x20, 0x20);
        r.skip(0x40);
    }
    return f;
}

} // namespace lu::assets
