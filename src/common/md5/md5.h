#pragma once
// MD5 (RFC 1321). FMOD Designer's FSB writer uses it for both FSB4 header
// checksums (see fmod/fsb/fsb_writer.h).

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace lu::assets {

class Md5 {
public:
    void update(std::span<const uint8_t> data);
    void update(std::string_view text) {
        update(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
    }
    std::array<uint8_t, 16> finish();

    static std::array<uint8_t, 16> of(std::span<const uint8_t> data) {
        Md5 m;
        m.update(data);
        return m.finish();
    }

private:
    void block(const uint8_t* p);
    uint32_t state_[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    uint64_t length_ = 0;
    uint8_t buffer_[64] = {};
    size_t buffered_ = 0;
};

} // namespace lu::assets
