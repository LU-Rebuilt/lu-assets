#include "microsoft/dds/dds_pixels.h"

#include "microsoft/dds/dds_reader.h"
#include "microsoft/dds/dds_writer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <string>

namespace lu::assets {

namespace {

using Pixel = std::array<uint8_t, 4>;

uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t u32(const uint8_t* p) { return u16(p) | static_cast<uint32_t>(u16(p + 2)) << 16; }

Pixel from_565(uint16_t c) {
    const int r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return {static_cast<uint8_t>(r << 3 | r >> 2), static_cast<uint8_t>(g << 2 | g >> 4), static_cast<uint8_t>(b << 3 | b >> 2), 255};
}

// The 8 color bytes of a block. three: DXT1's mode with a transparent color.
void color_block(const uint8_t* b, bool may_be_three, std::array<Pixel, 16>& out) {
    const uint16_t c0 = u16(b), c1 = u16(b + 2);
    std::array<Pixel, 4> c = {from_565(c0), from_565(c1), Pixel{0, 0, 0, 255}, Pixel{0, 0, 0, 255}};
    const bool three = may_be_three && c0 <= c1;
    for (int i = 0; i < 3; ++i) {
        const int a = c[0][i], z = c[1][i];
        c[2][i] = static_cast<uint8_t>(three ? (a + z) / 2 : (2 * a + z) / 3);
        c[3][i] = static_cast<uint8_t>(three ? 0 : (a + 2 * z) / 3);
    }
    if (three) c[3][3] = 0;
    const uint32_t bits = u32(b + 4);
    for (int i = 0; i < 16; ++i) out[i] = c[bits >> (2 * i) & 3];
}

void dxt5_alpha(const uint8_t* b, std::array<Pixel, 16>& out) {
    std::array<int, 8> a{b[0], b[1]};
    if (a[0] > a[1]) {
        for (int i = 1; i < 7; ++i) a[i + 1] = ((7 - i) * a[0] + i * a[1]) / 7;
    } else {
        for (int i = 1; i < 5; ++i) a[i + 1] = ((5 - i) * a[0] + i * a[1]) / 5;
        a[6] = 0;
        a[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i) out[i][3] = static_cast<uint8_t>(a[bits >> (3 * i) & 7]);
}

uint8_t channel(uint32_t pixel, uint32_t mask, uint8_t none) {
    if (!mask) return none;
    const int shift = std::countr_zero(mask);
    const uint32_t top = mask >> shift;
    return static_cast<uint8_t>(static_cast<uint64_t>((pixel & mask) >> shift) * 255 / top);
}

} // namespace

DdsImage dds_decode(std::span<const uint8_t> data) {
    const DdsFile dds = dds_parse_header(data);
    dds_require_complete(dds);
    const auto body = data.subspan(std::min(dds.data_offset, data.size()));
    if (dds.width == 0 || dds.height == 0 || dds.width > 16384 || dds.height > 16384)
        throw DdsError("DDS: a picture of " + std::to_string(dds.width) + " x " + std::to_string(dds.height) + " cannot be shown");
    DdsImage out{dds.width, dds.height, std::vector<uint8_t>(size_t{dds.width} * dds.height * 4)};
    auto need = [&](size_t bytes) { if (body.size() < bytes) throw DdsError("DDS: the file ends before its picture does"); };

    if (dds.is_compressed) {
        const bool dxt1 = dds.four_cc == FOURCC_DXT1, dxt3 = dds.four_cc == FOURCC_DXT3;
        if (!dxt1 && !dxt3 && dds.four_cc != FOURCC_DXT5) throw DdsError("DDS: only DXT1, DXT3 and DXT5 can be unpacked");
        const size_t size = dxt1 ? 8 : 16, across = (dds.width + 3) / 4, down = (dds.height + 3) / 4;
        need(size * across * down);
        std::array<Pixel, 16> block;
        for (size_t by = 0; by < down; ++by)
            for (size_t bx = 0; bx < across; ++bx) {
                const uint8_t* b = body.data() + (by * across + bx) * size;
                color_block(dxt1 ? b : b + 8, dxt1, block);
                if (dxt3)
                    for (int i = 0; i < 16; ++i) block[i][3] = static_cast<uint8_t>((b[i / 2] >> (i % 2 * 4) & 15) * 17);
                else if (!dxt1)
                    dxt5_alpha(b, block);
                for (size_t i = 0; i < 16; ++i) {
                    const size_t x = bx * 4 + i % 4, y = by * 4 + i / 4;
                    if (x < dds.width && y < dds.height) std::copy(block[i].begin(), block[i].end(), &out.rgba[(y * dds.width + x) * 4]);
                }
            }
        return out;
    }

    const auto& f = dds.header.pixel_format;
    const size_t bytes = f.rgb_bit_count / 8;
    if (!(f.flags & DDPF_RGB) || bytes < 2 || bytes > 4) throw DdsError("DDS: this uncompressed format cannot be read");
    need(bytes * dds.width * dds.height);
    for (size_t i = 0; i < size_t{dds.width} * dds.height; ++i) {
        uint32_t p = 0;
        for (size_t k = 0; k < bytes; ++k) p |= static_cast<uint32_t>(body[i * bytes + k]) << (8 * k);
        out.rgba[i * 4] = channel(p, f.r_bit_mask, 0);
        out.rgba[i * 4 + 1] = channel(p, f.g_bit_mask, 0);
        out.rgba[i * 4 + 2] = channel(p, f.b_bit_mask, 0);
        out.rgba[i * 4 + 3] = channel(p, f.flags & DDPF_ALPHAPIXELS ? f.a_bit_mask : 0, 255);
    }
    return out;
}

std::vector<uint8_t> dds_encode_rgba(uint32_t width, uint32_t height, std::span<const uint8_t> rgba) {
    if (rgba.size() != size_t{width} * height * 4) throw DdsError("DDS: the pixels do not fit the size of the picture");
    DdsFile dds{};
    dds.header.size = 124;
    dds.header.flags = 0x100F;  // caps, height, width, pitch, pixel format
    dds.header.width = width;
    dds.header.height = height;
    dds.header.pitch_or_linear_size = width * 4;
    dds.header.pixel_format = {32, DDPF_RGB | DDPF_ALPHAPIXELS, 0, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000};
    dds.header.caps = 0x1000;  // texture
    std::vector<uint8_t> bgra(rgba.begin(), rgba.end());
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) std::swap(bgra[i], bgra[i + 2]);
    return dds_write(dds, bgra);
}

} // namespace lu::assets
