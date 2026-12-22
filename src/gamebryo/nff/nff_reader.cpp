#include "gamebryo/nff/nff_reader.h"

#include "common/binary_reader/binary_reader.h"

namespace lu::assets {

NffFile nff_parse(std::span<const uint8_t> data) {
    BinaryReader r(data);
    NffFile f;
    try {
        if (r.read_u32() != NFF_MAGIC) throw NffError("NFF: bad magic");
        const uint32_t version = r.read_u32();
        if (version != 3) throw NffError("NFF: version " + std::to_string(version) + " (only 3 is known)");
        const uint32_t length = r.read_u32();
        r.check_remaining(uint64_t{length} + 1);
        for (uint32_t i = 0; i < length; ++i) f.name += static_cast<char>(r.read_u8());
        if (r.read_u8() != 0) throw NffError("NFF: the name does not end with a NUL");
        f.point_size = r.read_u32();
        f.char_height = r.read_u32();
        f.max_glyph_width = r.read_u16();
        f.max_glyph_height = r.read_u16();
        f.flags = r.read_u32();
        const uint32_t glyphs = r.read_u32();
        r.check_remaining(uint64_t{glyphs} * 11);
        f.glyphs.resize(glyphs);
        for (auto& g : f.glyphs) g.character = r.read_u16();
        for (auto& g : f.glyphs) g.texture = r.read_u8();
        for (auto& g : f.glyphs) {
            g.left = r.read_u16();
            g.top = r.read_u16();
            g.right = r.read_u16();
            g.bottom = r.read_u16();
        }
        const uint32_t textures = r.read_u32();
        for (uint32_t i = 0; i < textures; ++i) {
            NffTexture t;
            t.width = r.read_u32();
            t.height = r.read_u32();
            t.bits_per_pixel = r.read_u32();
            if (t.width > 0x4000 || t.height > 0x4000 || t.bits_per_pixel > 128)
                throw NffError("NFF: texture " + std::to_string(i) + " has an impossible size");
            const size_t size = size_t{t.width} * t.height * t.bits_per_pixel / 8;
            r.check_remaining(size);
            const auto at = data.begin() + static_cast<std::ptrdiff_t>(r.pos());
            t.pixels.assign(at, at + static_cast<std::ptrdiff_t>(size));
            r.skip(size);
            f.textures.push_back(std::move(t));
        }
    } catch (const std::out_of_range& e) {
        throw NffError(std::string("NFF: ") + e.what());
    }
    if (!r.eof()) throw NffError("NFF: " + std::to_string(r.remaining()) + " bytes after the last texture");
    return f;
}

} // namespace lu::assets
