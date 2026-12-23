#include "scaleform/gfx/gfx_writer.h"

#include "common/binary_writer/binary_writer.h"

#include <zlib.h>

#include <algorithm>
#include <utility>

namespace lu::assets {

namespace {

// Bits a signed value needs, sign bit included. 0 needs none.
int signed_bits(int32_t v) {
    if (v == 0) return 0;
    uint32_t m = v < 0 ? ~static_cast<uint32_t>(v) : static_cast<uint32_t>(v);
    int n = 1;
    while (m) { ++n; m >>= 1; }
    return n;
}

void write_rect(BinaryWriter& w, const GfxRect& r, int bits) {
    for (int32_t v : {r.x_min, r.x_max, r.y_min, r.y_max}) bits = std::max(bits, signed_bits(v));
    if (bits > 31) throw GfxError("GFX: a RECT does not fit the 31 bits a RECT can hold");
    uint8_t byte = 0;
    int filled = 0;
    auto put = [&](uint32_t v, int n) {
        while (n-- > 0) {
            byte = static_cast<uint8_t>(byte << 1 | (v >> n & 1));
            if (++filled == 8) { w.write_u8(byte); byte = 0; filled = 0; }
        }
    };
    put(static_cast<uint32_t>(bits), 5);
    for (int32_t v : {r.x_min, r.x_max, r.y_min, r.y_max}) put(static_cast<uint32_t>(v), bits);
    if (filled) w.write_u8(static_cast<uint8_t>(byte << (8 - filled)));
}

} // namespace

std::vector<uint8_t> gfx_write_rect(const GfxRect& rect, int bits) {
    BinaryWriter w;
    write_rect(w, rect, bits);
    return std::move(w.data());
}

std::vector<uint8_t> gfx_write_tags(const std::vector<GfxTag>& tags) {
    BinaryWriter body;
    for (const auto& t : tags) {
        if (t.type > 0x3FF) throw GfxError("GFX: tag type " + std::to_string(t.type) + " does not fit 10 bits");
        const bool long_form = t.long_form || t.data.size() >= 0x3F;
        body.write_u16(static_cast<uint16_t>(t.type << 6 | (long_form ? 0x3F : t.data.size())));
        if (long_form) body.write_u32(static_cast<uint32_t>(t.data.size()));
        body.write_bytes(t.data.data(), t.data.size());
    }
    return std::move(body.data());
}

std::vector<uint8_t> gfx_write(const GfxFile& f) {
    BinaryWriter body;
    write_rect(body, f.frame_size, f.rect_bits);
    body.write_u16(f.frame_rate);
    body.write_u16(f.frame_count);
    const auto tags = gfx_write_tags(f.tags);
    body.write_bytes(tags.data(), tags.size());
    const uint32_t length = static_cast<uint32_t>(8 + body.pos());
    body.write_bytes(f.trailing.data(), f.trailing.size());
    std::vector<uint8_t> payload = std::move(body.data());

    if (f.is_compressed) {
        uLongf size = compressBound(static_cast<uLong>(payload.size()));
        std::vector<uint8_t> packed(size);
        if (compress2(packed.data(), &size, payload.data(), static_cast<uLong>(payload.size()),
                      f.compression_level) != Z_OK)
            throw GfxError("GFX: zlib compression failed");
        packed.resize(size);
        payload = std::move(packed);
        payload.insert(payload.end(), f.after_stream.begin(), f.after_stream.end());
    }

    BinaryWriter w;
    w.write_u8(f.is_compressed ? 'C' : f.is_scaleform ? 'G' : 'F');
    w.write_u8(f.is_scaleform ? 'F' : 'W');
    w.write_u8(f.is_scaleform ? 'X' : 'S');
    w.write_u8(f.swf_version);
    w.write_u32(length);
    w.write_bytes(payload.data(), payload.size());
    return std::move(w.data());
}

} // namespace lu::assets
