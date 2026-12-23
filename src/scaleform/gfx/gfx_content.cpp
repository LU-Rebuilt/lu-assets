#include "scaleform/gfx/gfx_content.h"

#include "common/binary_writer/binary_writer.h"
#include "scaleform/gfx/gfx_reader.h"
#include "scaleform/gfx/gfx_writer.h"

#include <algorithm>
#include <cstring>

namespace lu::assets {

namespace {

// Reads one tag's bytes.
class Cursor {
public:
    explicit Cursor(std::span<const uint8_t> data) : d(data) {}

    std::span<const uint8_t> take(size_t n) {
        if (n > d.size() - pos) throw GfxError("GFX: a tag ends early");
        pos += n;
        return d.subspan(pos - n, n);
    }
    uint8_t u8() { return take(1)[0]; }
    uint16_t u16() { auto b = take(2); return static_cast<uint16_t>(b[0] | b[1] << 8); }
    uint32_t u32() { const uint32_t low = u16(); return low | static_cast<uint32_t>(u16()) << 16; }
    // NUL-terminated
    std::string text() {
        const auto rest = d.subspan(pos);
        const auto end = std::find(rest.begin(), rest.end(), uint8_t{0});
        if (end == rest.end()) throw GfxError("GFX: a text in a tag has no end");
        std::string s(rest.begin(), end);
        pos += s.size() + 1;
        return s;
    }
    // A length byte first
    std::string short_text() {
        auto b = take(u8());
        return {b.begin(), b.end()};
    }
    GfxRect rect(uint8_t& bits) {
        size_t bit = pos * 8;
        auto get = [&](int n) {
            uint32_t v = 0;
            for (int i = 0; i < n; ++i, ++bit) {
                if (bit / 8 >= d.size()) throw GfxError("GFX: a tag ends early");
                v = v << 1 | (d[bit / 8] >> (7 - bit % 8) & 1);
            }
            return v;
        };
        auto number = [&] {
            const uint32_t v = get(bits);
            return static_cast<int32_t>(bits && v >> (bits - 1) ? v | ~((uint32_t{1} << bits) - 1) : v);
        };
        bits = static_cast<uint8_t>(get(5));
        GfxRect r;
        r.x_min = number(); r.x_max = number(); r.y_min = number(); r.y_max = number();
        pos = (bit + 7) / 8;
        return r;
    }
    std::vector<uint8_t> rest() {
        auto b = take(d.size() - pos);
        return {b.begin(), b.end()};
    }
    bool at_end() const { return pos == d.size(); }

    std::span<const uint8_t> d;
    size_t pos = 0;
};

void put_text(BinaryWriter& w, const std::string& s) {
    if (s.find('\0') != std::string::npos) throw GfxError("GFX: a text cannot hold a NUL");
    w.write_bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    w.write_u8(0);
}

void put_short_text(BinaryWriter& w, const std::string& s) {
    if (s.size() > 255) throw GfxError("GFX: \"" + s + "\" is longer than 255 bytes");
    w.write_u8(static_cast<uint8_t>(s.size()));
    w.write_bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

constexpr uint8_t kConstantPool = 0x88, kPush = 0x96;

} // namespace

// ---- decoding ----------------------------------------------------------------

GfxExporterInfo gfx_decode_exporter(std::span<const uint8_t> tag) {
    Cursor c(tag);
    GfxExporterInfo e;
    e.version = c.u16();
    if (e.version >= 0x010A) e.flags = c.u32();
    e.image_format = c.u16();
    e.prefix = c.short_text();
    e.swf_name = c.short_text();
    e.rest = c.rest();
    return e;
}

GfxImage gfx_decode_image(uint16_t type, std::span<const uint8_t> tag) {
    Cursor c(tag);
    GfxImage i;
    i.tag = type;
    i.id = type == 1009 ? c.u32() : c.u16();
    i.format = c.u16();
    i.width = c.u16();
    i.height = c.u16();
    i.export_name = c.short_text();
    i.file = c.short_text();
    i.rest = c.rest();
    return i;
}

GfxGradient gfx_decode_gradient(std::span<const uint8_t> tag) {
    Cursor c(tag);
    GfxGradient g;
    g.id = c.u16();
    g.format = c.u16();
    g.size = c.u16();
    g.file = c.short_text();
    return g;
}

GfxEditText gfx_decode_text(std::span<const uint8_t> tag) {
    using T = GfxEditText;
    Cursor c(tag);
    T t;
    t.id = c.u16();
    t.bounds = c.rect(t.bounds_bits);
    t.flags = c.u8();  // bit by bit from the first byte's top bit, so the first byte is the high one
    t.flags = static_cast<uint16_t>(t.flags << 8 | c.u8());
    if (t.flags & T::HasFontClass) throw GfxError("GFX: text " + std::to_string(t.id) + " names a font class, which GFx 3.3 does not have");
    if (t.flags & T::HasFont) {
        t.font = c.u16();
        t.height = c.u16();
    }
    if (t.flags & T::HasColor) {
        auto b = c.take(4);
        t.color = {b[0], b[1], b[2], b[3]};
    }
    if (t.flags & T::HasMaxLength) t.max_length = c.u16();
    if (t.flags & T::HasLayout) {
        T::Layout l;
        l.align = c.u8();
        l.left_margin = c.u16();
        l.right_margin = c.u16();
        l.indent = static_cast<int16_t>(c.u16());
        l.leading = static_cast<int16_t>(c.u16());
        t.layout = l;
    }
    t.variable = c.text();
    if (t.flags & T::HasText) t.text = c.text();
    return t;
}

GfxAssets gfx_decode_assets(uint16_t type, std::span<const uint8_t> tag) {
    Cursor c(tag);
    GfxAssets a;
    a.tag = type;
    if (type != 56) a.url = c.text();
    if (type == 71) a.reserved = c.u16();
    const uint16_t count = c.u16();
    for (int i = 0; i < count; ++i) {
        const uint16_t id = c.u16();
        a.names.emplace_back(id, c.text());
    }
    return a;
}

GfxScript gfx_decode_script(uint16_t type, std::span<const uint8_t> tag) {
    Cursor c(tag);
    GfxScript s;
    if (type == 59) {
        s.sprite = c.u16();
        s.code_offset = 2;
    }
    while (!c.at_end()) {
        const size_t at = c.pos;
        const uint8_t op = c.u8();
        if (op < 0x80) continue;
        Cursor a(c.take(c.u16()));
        if (op == kConstantPool && at == s.code_offset) {
            const uint16_t count = a.u16();
            for (int i = 0; i < count; ++i) s.pool.push_back(a.text());
        } else if (op == kPush) {
            // Bytes that follow each kind of value: float, null, undefined, register, bool, double, int, pool
            static constexpr int sizes[] = {-1, 4, 0, 0, 1, 1, 8, 4, 1, 2};
            while (!a.at_end()) {
                const uint8_t kind = a.u8();
                if (kind > 9) break;  // not a kind the player knows
                if (kind == 0) s.literals.push_back(a.text());
                else a.take(static_cast<size_t>(sizes[kind]));
            }
        }
    }
    return s;
}

// ---- encoding ----------------------------------------------------------------

std::vector<uint8_t> gfx_encode(const GfxExporterInfo& e) {
    BinaryWriter w;
    w.write_u16(e.version);
    if (e.version >= 0x010A) w.write_u32(e.flags.value_or(0));
    w.write_u16(e.image_format);
    put_short_text(w, e.prefix);
    put_short_text(w, e.swf_name);
    w.write_bytes(e.rest.data(), e.rest.size());
    return std::move(w.data());
}

std::vector<uint8_t> gfx_encode(const GfxImage& i) {
    BinaryWriter w;
    if (i.tag == 1009) w.write_u32(i.id);
    else if (i.id > 0xFFFF) throw GfxError("GFX: image ID " + std::to_string(i.id) + " needs tag 1009");
    else w.write_u16(static_cast<uint16_t>(i.id));
    w.write_u16(i.format);
    w.write_u16(i.width);
    w.write_u16(i.height);
    put_short_text(w, i.export_name);
    put_short_text(w, i.file);
    w.write_bytes(i.rest.data(), i.rest.size());
    return std::move(w.data());
}

std::vector<uint8_t> gfx_encode(const GfxGradient& g) {
    BinaryWriter w;
    w.write_u16(g.id);
    w.write_u16(g.format);
    w.write_u16(g.size);
    put_short_text(w, g.file);
    return std::move(w.data());
}

std::vector<uint8_t> gfx_encode(const GfxEditText& t) {
    using T = GfxEditText;
    uint16_t flags = t.flags & ~(T::HasText | T::HasColor | T::HasMaxLength | T::HasFont | T::HasFontClass | T::HasLayout);
    if (t.text) flags |= T::HasText;
    if (t.color) flags |= T::HasColor;
    if (t.max_length) flags |= T::HasMaxLength;
    if (t.font) flags |= T::HasFont;
    if (t.layout) flags |= T::HasLayout;

    BinaryWriter w;
    w.write_u16(t.id);
    const auto rect = gfx_write_rect(t.bounds, t.bounds_bits);
    w.write_bytes(rect.data(), rect.size());
    w.write_u8(static_cast<uint8_t>(flags >> 8));
    w.write_u8(static_cast<uint8_t>(flags));
    if (t.font) {
        w.write_u16(*t.font);
        w.write_u16(t.height);
    }
    if (t.color) w.write_bytes(t.color->data(), 4);
    if (t.max_length) w.write_u16(*t.max_length);
    if (t.layout) {
        w.write_u8(t.layout->align);
        w.write_u16(t.layout->left_margin);
        w.write_u16(t.layout->right_margin);
        w.write_u16(static_cast<uint16_t>(t.layout->indent));
        w.write_u16(static_cast<uint16_t>(t.layout->leading));
    }
    put_text(w, t.variable);
    if (t.text) put_text(w, *t.text);
    return std::move(w.data());
}

std::vector<uint8_t> gfx_encode(const GfxAssets& a) {
    if (a.names.size() > 0xFFFF) throw GfxError("GFX: too many names in one tag");
    BinaryWriter w;
    if (a.tag != 56) put_text(w, a.url);
    if (a.tag == 71) w.write_u16(a.reserved);
    w.write_u16(static_cast<uint16_t>(a.names.size()));
    for (const auto& [id, name] : a.names) {
        w.write_u16(id);
        put_text(w, name);
    }
    return std::move(w.data());
}

std::vector<uint8_t> gfx_with_pool(uint16_t type, std::span<const uint8_t> tag, const std::vector<std::string>& pool) {
    const GfxScript s = gfx_decode_script(type, tag);
    if (pool.size() != s.pool.size())
        throw GfxError("GFX: the script has " + std::to_string(s.pool.size()) + " strings and refers to them by number");
    if (pool.empty()) return {tag.begin(), tag.end()};
    BinaryWriter list;
    list.write_u16(static_cast<uint16_t>(pool.size()));
    for (const auto& text : pool) put_text(list, text);
    if (list.pos() > 0xFFFF) throw GfxError("GFX: the script's strings are longer than 65535 bytes together");

    Cursor c(tag);
    c.take(s.code_offset + 1);
    c.take(c.u16());
    BinaryWriter w;
    w.write_bytes(tag.data(), s.code_offset);
    w.write_u8(kConstantPool);
    w.write_u16(static_cast<uint16_t>(list.pos()));
    w.write_bytes(list.data().data(), list.data().size());
    const auto code = c.rest();
    w.write_bytes(code.data(), code.size());
    return std::move(w.data());
}

// ---- the movie ---------------------------------------------------------------

namespace {

constexpr uint16_t kSprite = 39;

// A sprite's own tags, and what is around them.
struct Sprite {
    std::vector<uint8_t> head;  // ID and frame count
    std::vector<GfxTag> tags;
    std::vector<uint8_t> tail;
};

Sprite open_sprite(const GfxTag& tag) {
    if (tag.type != kSprite || tag.data.size() < 4) throw GfxError("GFX: not a sprite");
    Sprite s;
    s.head.assign(tag.data.begin(), tag.data.begin() + 4);
    size_t pos = 4;
    s.tags = gfx_parse_tags(tag.data, pos);
    s.tail.assign(tag.data.begin() + static_cast<std::ptrdiff_t>(pos), tag.data.end());
    return s;
}

void collect(GfxContent& out, const std::vector<GfxTag>& tags, GfxTagPath path) {
    path.push_back(0);
    for (size_t i = 0; i < tags.size(); ++i) {
        path.back() = i;
        const GfxTag& t = tags[i];
        switch (t.type) {
            case 12: case 59: out.scripts.push_back({path, gfx_decode_script(t.type, t.data)}); break;
            case 37: out.texts.push_back({path, gfx_decode_text(t.data)}); break;
            case 39: collect(out, open_sprite(t).tags, path); break;
            case 43: out.labels.push_back({path, Cursor(t.data).text()}); break;
            case 56: out.exports.push_back({path, gfx_decode_assets(t.type, t.data)}); break;
            case 57: case 71: out.imports.push_back({path, gfx_decode_assets(t.type, t.data)}); break;
            case 1000: out.exporter = {path, gfx_decode_exporter(t.data)}; break;
            case 1001: case 1009: out.images.push_back({path, gfx_decode_image(t.type, t.data)}); break;
            case 1003: out.gradients.push_back({path, gfx_decode_gradient(t.data)}); break;
            default: break;
        }
    }
}

void replace(std::vector<GfxTag>& tags, std::span<const size_t> path, std::vector<uint8_t>&& data) {
    if (path.empty() || path.front() >= tags.size()) throw GfxError("GFX: there is no such tag");
    GfxTag& tag = tags[path.front()];
    if (path.size() == 1) {
        tag.data = std::move(data);
        return;
    }
    Sprite s = open_sprite(tag);
    replace(s.tags, path.subspan(1), std::move(data));
    tag.data = std::move(s.head);
    const auto inner = gfx_write_tags(s.tags);
    tag.data.insert(tag.data.end(), inner.begin(), inner.end());
    tag.data.insert(tag.data.end(), s.tail.begin(), s.tail.end());
}

} // namespace

GfxContent gfx_content(const GfxFile& file) {
    GfxContent out;
    collect(out, file.tags, {});
    return out;
}

GfxTag gfx_tag_at(const GfxFile& file, const GfxTagPath& path) {
    std::vector<GfxTag> inner;
    const std::vector<GfxTag>* tags = &file.tags;
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] >= tags->size()) break;
        const GfxTag tag = (*tags)[path[i]];
        if (i + 1 == path.size()) return tag;
        inner = open_sprite(tag).tags;
        tags = &inner;
    }
    throw GfxError("GFX: there is no such tag");
}

void gfx_replace_tag(GfxFile& file, const GfxTagPath& path, std::vector<uint8_t> data) {
    replace(file.tags, path, std::move(data));
}

} // namespace lu::assets
