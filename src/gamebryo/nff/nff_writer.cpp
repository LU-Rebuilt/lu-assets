#include "gamebryo/nff/nff_writer.h"

#include "common/binary_writer/binary_writer.h"

#include <utility>

namespace lu::assets {

std::vector<uint8_t> nff_write(const NffFile& f) {
    BinaryWriter w;
    w.write_u32(NFF_MAGIC);
    w.write_u32(3);
    w.write_u32(static_cast<uint32_t>(f.name.size()));
    w.write_bytes(reinterpret_cast<const uint8_t*>(f.name.data()), f.name.size());
    w.write_u8(0);
    w.write_u32(f.point_size);
    w.write_u32(f.char_height);
    w.write_u16(f.max_glyph_width);
    w.write_u16(f.max_glyph_height);
    w.write_u32(f.flags);
    w.write_u32(static_cast<uint32_t>(f.glyphs.size()));
    for (const auto& g : f.glyphs) w.write_u16(g.character);
    for (const auto& g : f.glyphs) w.write_u8(g.texture);
    for (const auto& g : f.glyphs) {
        w.write_u16(g.left);
        w.write_u16(g.top);
        w.write_u16(g.right);
        w.write_u16(g.bottom);
    }
    w.write_u32(static_cast<uint32_t>(f.textures.size()));
    for (const auto& t : f.textures) {
        if (t.pixels.size() != size_t{t.width} * t.height * t.bits_per_pixel / 8)
            throw NffError("NFF: a texture's pixels do not match its size");
        w.write_u32(t.width);
        w.write_u32(t.height);
        w.write_u32(t.bits_per_pixel);
        w.write_bytes(t.pixels.data(), t.pixels.size());
    }
    return std::move(w.data());
}

} // namespace lu::assets
