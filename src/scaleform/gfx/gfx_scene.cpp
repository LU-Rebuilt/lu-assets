#include "scaleform/gfx/gfx_scene.h"

#include "scaleform/gfx/gfx_reader.h"

#include <algorithm>
#include <map>

namespace lu::assets {

namespace {

constexpr double kTwips = 20;

// Bit fields from the top bit down; whole bytes start at the next byte.
class Bits {
public:
    explicit Bits(std::span<const uint8_t> data) : d(data) {}

    uint32_t bits(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++at) {
            if (at / 8 >= d.size()) throw GfxError("it ends early");
            v = v << 1 | (d[at / 8] >> (7 - at % 8) & 1);
        }
        return v;
    }
    int32_t number(int n) {
        const uint32_t v = bits(n);
        return static_cast<int32_t>(n && n < 32 && v >> (n - 1) ? v | ~((uint32_t{1} << n) - 1) : v);
    }
    bool bit() { return bits(1); }
    void align() { at = (at + 7) / 8 * 8; }
    uint8_t u8() { align(); return static_cast<uint8_t>(bits(8)); }
    uint16_t u16() { const uint16_t low = u8(); return static_cast<uint16_t>(low | u8() << 8); }
    int16_t s16() { return static_cast<int16_t>(u16()); }
    uint32_t u32() { const uint32_t low = u16(); return low | static_cast<uint32_t>(u16()) << 16; }
    std::string text() {
        std::string s;
        for (uint8_t c; (c = u8()) != 0;) s += static_cast<char>(c);
        return s;
    }
    std::string text(size_t n) {
        std::string s;
        while (n-- > 0) s += static_cast<char>(u8());
        return s;
    }
    void skip(size_t n) {
        align();
        if (n > d.size() - at / 8) throw GfxError("it ends early");
        at += n * 8;
    }
    size_t byte() { align(); return at / 8; }
    void go(size_t byte_pos) {
        if (byte_pos > d.size()) throw GfxError("it points past its end");
        at = byte_pos * 8;
    }
    bool more() { align(); return at / 8 < d.size(); }

    GfxBox box() {
        align();
        const int n = static_cast<int>(bits(5));
        GfxBox b;
        b.x0 = number(n) / kTwips; b.x1 = number(n) / kTwips; b.y0 = number(n) / kTwips; b.y1 = number(n) / kTwips;
        align();
        return b;
    }
    GfxMatrix matrix(double unit = 1) {
        align();
        GfxMatrix m;
        if (bit()) {
            const int n = static_cast<int>(bits(5));
            m.a = number(n) / 65536.0; m.d = number(n) / 65536.0;
        }
        if (bit()) {
            const int n = static_cast<int>(bits(5));
            m.b = number(n) / 65536.0; m.c = number(n) / 65536.0;
        }
        const int n = static_cast<int>(bits(5));
        m.tx = number(n) / kTwips; m.ty = number(n) / kTwips;
        align();
        m.a /= unit; m.b /= unit; m.c /= unit; m.d /= unit;
        return m;
    }
    GfxColorTransform color_transform(bool alpha) {
        align();
        const bool add = bit(), multiply = bit();
        const int n = static_cast<int>(bits(4));
        const size_t channels = alpha ? 4 : 3;
        GfxColorTransform c;
        if (multiply) for (size_t i = 0; i < channels; ++i) c.multiply[i] = number(n) / 256.0;
        if (add) for (size_t i = 0; i < channels; ++i) c.add[i] = number(n);
        align();
        return c;
    }
    GfxColor color(bool alpha) {
        GfxColor c{u8(), u8(), u8(), 255};
        if (alpha) c[3] = u8();
        return c;
    }

    std::span<const uint8_t> d;
    size_t at = 0;
};

// ---- styles -------------------------------------------------------------------

// Shapes of tag 2 and 22 have colors without alpha.
bool has_alpha(int tag) { return tag != 2 && tag != 22; }

GfxFill::Kind kind_of(uint8_t type) {
    switch (type) {
        case 0x00: return GfxFill::Kind::Solid;
        case 0x10: return GfxFill::Kind::Linear;
        case 0x12: return GfxFill::Kind::Radial;
        case 0x13: return GfxFill::Kind::Focal;
        case 0x40: case 0x41: case 0x42: case 0x43: return GfxFill::Kind::Bitmap;
        default: throw GfxError("it has a fill of unknown type " + std::to_string(type));
    }
}

GfxFill read_fill(Bits& s, int tag) {
    GfxFill f;
    const uint8_t type = s.u8();
    f.kind = kind_of(type);
    if (f.kind == GfxFill::Kind::Solid) {
        f.color = s.color(has_alpha(tag));
    } else if (f.kind == GfxFill::Kind::Bitmap) {
        f.bitmap = s.u16();
        f.matrix = s.matrix(kTwips);
        f.repeat = type == 0x40 || type == 0x42;
        f.smooth = type == 0x40 || type == 0x41;
    } else {
        f.matrix = s.matrix();
        const uint8_t n = s.u8();  // 2 bits spread, 2 interpolation, 4 number of stops
        f.spread = n >> 6 == 1 ? GfxFill::Spread::Reflect : n >> 6 == 2 ? GfxFill::Spread::Repeat : GfxFill::Spread::Pad;
        for (int i = 0; i < (n & 15); ++i) {
            const double at = s.u8() / 255.0;
            f.stops.push_back({at, s.color(has_alpha(tag))});
        }
        if (f.kind == GfxFill::Kind::Focal) f.focal = s.s16() / 256.0;
    }
    return f;
}

std::pair<GfxFill, GfxFill> read_morph_fill(Bits& s) {
    GfxFill a;
    const uint8_t type = s.u8();
    a.kind = kind_of(type);
    GfxFill b = a;
    if (a.kind == GfxFill::Kind::Solid) {
        a.color = s.color(true);
        b.color = s.color(true);
    } else if (a.kind == GfxFill::Kind::Bitmap) {
        a.bitmap = b.bitmap = s.u16();
        a.matrix = s.matrix(kTwips);
        b.matrix = s.matrix(kTwips);
        a.repeat = b.repeat = type == 0x40 || type == 0x42;
        a.smooth = b.smooth = type == 0x40 || type == 0x41;
    } else {
        a.matrix = s.matrix();
        b.matrix = s.matrix();
        const int n = s.u8() & 15;
        for (int i = 0; i < n; ++i)
            for (GfxFill* f : {&a, &b}) {
                const double at = s.u8() / 255.0;
                f->stops.push_back({at, s.color(true)});
            }
        if (a.kind == GfxFill::Kind::Focal) {
            a.focal = s.s16() / 256.0;
            b.focal = s.s16() / 256.0;
        }
    }
    return {a, b};
}

size_t read_count(Bits& s, bool long_form = true) {
    const uint8_t n = s.u8();
    return n == 0xFF && long_form ? s.u16() : n;
}

void read_fills(Bits& s, int tag, std::vector<GfxFill>& out) {
    for (size_t n = read_count(s, tag != 2); n > 0; --n) out.push_back(read_fill(s, tag));
}

// The second style's flags: caps and joins, and whether a fill follows instead of a color.
bool read_line_flags(Bits& s, GfxLine& line) {
    const uint8_t first = s.u8();
    s.u8();
    const int cap = first >> 6, join = first >> 4 & 3;
    line.cap = cap == 1 ? GfxLine::Cap::Butt : cap == 2 ? GfxLine::Cap::Square : GfxLine::Cap::Round;
    line.join = join == 1 ? GfxLine::Join::Bevel : join == 2 ? GfxLine::Join::Miter : GfxLine::Join::Round;
    if (join == 2) line.miter = s.u16() / 256.0;
    return first & 8;
}

GfxColor color_of(const GfxFill& f) {
    return f.kind == GfxFill::Kind::Solid || f.stops.empty() ? f.color : f.stops.front().color;
}

void read_lines(Bits& s, int tag, std::vector<GfxLine>& out) {
    for (size_t n = read_count(s); n > 0; --n) {
        GfxLine l;
        l.width = s.u16() / kTwips;
        if (tag == 83 && read_line_flags(s, l)) l.color = color_of(read_fill(s, tag));
        else l.color = s.color(has_alpha(tag));
        out.push_back(l);
    }
}

// ---- outlines -----------------------------------------------------------------

// An edge as the file has it: in twips, with the styles on its two sides and its own.
struct RawEdge {
    size_t left = 0, right = 0, line = 0;  // index + 1; 0 = none
    size_t group = 0;                      // counts the times new styles came
    int x0 = 0, y0 = 0, cx = 0, cy = 0, x1 = 0, y1 = 0;
    bool curve = false;

    RawEdge reversed() const {
        RawEdge e = *this;
        std::swap(e.x0, e.x1);
        std::swap(e.y0, e.y1);
        return e;
    }
};

std::vector<RawEdge> read_edges(Bits& s, int tag, std::vector<GfxFill>* fills, std::vector<GfxLine>* lines) {
    s.align();
    int fill_bits = static_cast<int>(s.bits(4)), line_bits = static_cast<int>(s.bits(4));
    std::vector<RawEdge> out;
    RawEdge now;
    size_t fill_base = 0, line_base = 0;
    int x = 0, y = 0;
    auto style = [&](int n, size_t base) {
        const uint32_t v = s.bits(n);
        return v ? v + base : 0;
    };
    for (;;) {
        if (!s.bit()) {
            const uint32_t flags = s.bits(5);
            if (flags == 0) break;
            if (flags & 1) {
                const int n = static_cast<int>(s.bits(5));
                x = s.number(n);
                y = s.number(n);
            }
            if (flags & 2) now.left = style(fill_bits, fill_base);
            if (flags & 4) now.right = style(fill_bits, fill_base);
            if (flags & 8) now.line = style(line_bits, line_base);
            if (flags & 16) {
                if (!fills || !lines) throw GfxError("it has new styles where none can be");
                fill_base = fills->size();
                line_base = lines->size();
                read_fills(s, tag, *fills);
                read_lines(s, tag, *lines);
                s.align();
                fill_bits = static_cast<int>(s.bits(4));
                line_bits = static_cast<int>(s.bits(4));
                now.left = now.right = now.line = 0;
                ++now.group;
            }
            continue;
        }
        RawEdge e = now;
        e.x0 = x;
        e.y0 = y;
        e.curve = !s.bit();
        const int n = static_cast<int>(s.bits(4)) + 2;
        if (e.curve) {
            e.cx = x + s.number(n);
            e.cy = y + s.number(n);
            x = e.cx + s.number(n);
            y = e.cy + s.number(n);
        } else if (s.bit()) {
            x += s.number(n);
            y += s.number(n);
        } else if (s.bit()) {
            y += s.number(n);
        } else {
            x += s.number(n);
        }
        e.x1 = x;
        e.y1 = y;
        out.push_back(e);
    }
    return out;
}

GfxEdge scaled(const RawEdge& e, double unit) {
    return {e.x0 / unit, e.y0 / unit, e.cx / unit, e.cy / unit, e.x1 / unit, e.y1 / unit, e.curve};
}

// Which edges follow each other as closed outlines. Index into `edges`.
std::vector<std::vector<size_t>> join_edges(const std::vector<RawEdge>& edges) {
    std::multimap<std::pair<int, int>, size_t> starts;
    for (size_t i = 0; i < edges.size(); ++i) starts.emplace(std::pair(edges[i].x0, edges[i].y0), i);
    std::vector<bool> used(edges.size());
    std::vector<std::vector<size_t>> out;
    for (size_t i = 0; i < edges.size(); ++i) {
        if (used[i]) continue;
        std::vector<size_t> outline{i};
        used[i] = true;
        const std::pair first(edges[i].x0, edges[i].y0);
        for (;;) {
            const std::pair end(edges[outline.back()].x1, edges[outline.back()].y1);
            if (end == first) break;
            auto [from, to] = starts.equal_range(end);
            while (from != to && used[from->second]) ++from;
            if (from == to) break;
            used[from->second] = true;
            outline.push_back(from->second);
        }
        out.push_back(std::move(outline));
    }
    return out;
}

// The layers of a shape: for each group of styles its fills, then its lines. `end`: the edges of
// a morph shape's end, one for one.
std::vector<GfxLayer> make_layers(const std::vector<RawEdge>& edges, const std::vector<RawEdge>* end) {
    struct Side { std::vector<RawEdge> edges, end; };
    std::map<std::pair<size_t, size_t>, Side> fills, lines;  // by group and style
    size_t groups = 0;
    auto add = [&](Side& side, size_t i, bool reverse) {
        side.edges.push_back(reverse ? edges[i].reversed() : edges[i]);
        if (end) side.end.push_back(reverse ? (*end)[i].reversed() : (*end)[i]);
    };
    for (size_t i = 0; i < edges.size(); ++i) {
        const RawEdge& e = edges[i];
        groups = std::max(groups, e.group + 1);
        if (e.right) add(fills[{e.group, e.right}], i, false);
        if (e.left) add(fills[{e.group, e.left}], i, true);
        if (e.line) add(lines[{e.group, e.line}], i, false);
    }
    auto fill_layer = [&](const Side& side, size_t style) {
        GfxLayer l;
        l.fill = static_cast<int>(style) - 1;
        for (const auto& outline : join_edges(side.edges)) {
            GfxOutline a, b;
            for (size_t i : outline) {
                a.push_back(scaled(side.edges[i], kTwips));
                if (end) b.push_back(scaled(side.end[i], kTwips));
            }
            l.outlines.push_back(std::move(a));
            if (end) l.end.push_back(std::move(b));
        }
        return l;
    };
    auto line_layer = [&](const Side& side, size_t style) {
        GfxLayer l;
        l.line = static_cast<int>(style) - 1;
        for (size_t i = 0; i < side.edges.size(); ++i) {
            const RawEdge& e = side.edges[i];
            if (i == 0 || side.edges[i - 1].x1 != e.x0 || side.edges[i - 1].y1 != e.y0) {
                l.outlines.emplace_back();
                if (end) l.end.emplace_back();
            }
            l.outlines.back().push_back(scaled(e, kTwips));
            if (end) l.end.back().push_back(scaled(side.end[i], kTwips));
        }
        return l;
    };
    std::vector<GfxLayer> out;
    for (size_t g = 0; g < groups; ++g) {
        for (const auto& [key, side] : fills) if (key.first == g) out.push_back(fill_layer(side, key.second));
        for (const auto& [key, side] : lines) if (key.first == g) out.push_back(line_layer(side, key.second));
    }
    return out;
}

// ---- characters ---------------------------------------------------------------

GfxShape read_shape(Bits& s, int tag) {
    GfxShape shape;
    shape.bounds = s.box();
    if (tag == 83) {
        s.box();  // without the lines' width
        s.u8();
    }
    read_fills(s, tag, shape.fills);
    read_lines(s, tag, shape.lines);
    shape.layers = make_layers(read_edges(s, tag, &shape.fills, &shape.lines), nullptr);
    return shape;
}

GfxShape read_morph(Bits& s, int tag) {
    GfxShape shape;
    shape.morph = true;
    shape.bounds = s.box();
    shape.end_bounds = s.box();
    if (tag == 84) {
        s.box();
        s.box();
        s.u8();
    }
    const size_t offset = s.u32(), end_at = s.byte() + offset;
    for (size_t n = read_count(s); n > 0; --n) {
        auto [a, b] = read_morph_fill(s);
        shape.fills.push_back(a);
        shape.end_fills.push_back(b);
    }
    for (size_t n = read_count(s); n > 0; --n) {
        GfxLine a, b;
        a.width = s.u16() / kTwips;
        const double end_width = s.u16() / kTwips;
        if (tag == 84 && read_line_flags(s, a)) {
            const auto [f, g] = read_morph_fill(s);
            a.color = color_of(f);
            b = a;
            b.color = color_of(g);
        } else {
            a.color = s.color(true);
            b = a;
            b.color = s.color(true);
        }
        b.width = end_width;
        shape.lines.push_back(a);
        shape.end_lines.push_back(b);
    }
    auto start = read_edges(s, tag, nullptr, nullptr);
    s.go(end_at);
    auto end = read_edges(s, tag, nullptr, nullptr);
    if (start.size() != end.size()) throw GfxError("its two shapes have different numbers of edges");
    // A line that becomes a curve is a curve with its control point in the middle.
    for (size_t i = 0; i < start.size(); ++i)
        for (auto* e : {&start[i], &end[i]})
            if (!e->curve) {
                e->cx = (e->x0 + e->x1) / 2;
                e->cy = (e->y0 + e->y1) / 2;
                e->curve = start[i].curve || end[i].curve;
            }
    shape.layers = make_layers(start, &end);
    return shape;
}

GfxFont read_font(Bits& s, int tag) {
    GfxFont font;
    const uint8_t flags = s.u8();
    s.u8();  // language
    font.name = s.text(s.u8());
    while (!font.name.empty() && font.name.back() == '\0') font.name.pop_back();
    font.bold = flags & 1;
    font.italic = flags & 2;
    const size_t count = s.u16();
    const bool wide_offsets = flags & 8, wide_codes = flags & 4;
    const double em = tag == 75 ? 20480 : 1024;
    const size_t base = s.byte();
    auto offset = [&] { return wide_offsets ? s.u32() : uint32_t{s.u16()}; };
    std::vector<size_t> offsets;  // of the glyphs, then of the codes
    if (count) offsets.push_back(offset());
    if (count && offsets[0] != 0) {
        for (size_t i = 1; i <= count; ++i) offsets.push_back(offset());
        for (size_t i = 0; i < count; ++i) {
            s.go(base + offsets[i]);
            auto edges = read_edges(s, 22, nullptr, nullptr);
            std::vector<RawEdge> around;
            for (const RawEdge& e : edges) {
                if (e.right) around.push_back(e);
                if (e.left) around.push_back(e.reversed());
            }
            std::vector<GfxOutline> glyph;
            for (const auto& outline : join_edges(around)) {
                GfxOutline o;
                for (size_t k : outline) o.push_back(scaled(around[k], em));
                glyph.push_back(std::move(o));
            }
            font.glyphs.push_back(std::move(glyph));
        }
    } else if (count) {
        offsets.push_back(offset());  // no outlines: the first offset is 0, then comes that of the codes
    }
    if (count) s.go(base + offsets.back());
    for (size_t i = 0; i < count; ++i) font.codes.push_back(wide_codes ? s.u16() : s.u8());
    if (flags & 0x80 && s.more()) {
        font.ascent = s.s16() / em;
        font.descent = s.s16() / em;
        font.leading = s.s16() / em;
        for (size_t i = 0; i < count; ++i) font.advances.push_back(s.s16() / em);
    }
    return font;
}

GfxStaticText read_static_text(Bits& s, int tag) {
    GfxStaticText t;
    t.bounds = s.box();
    t.matrix = s.matrix();
    const int glyph_bits = s.u8(), advance_bits = s.u8();
    if (glyph_bits > 32 || advance_bits > 32) throw GfxError("its glyph numbers are too wide");
    GfxStaticText::Run run;
    // Style records and glyph records take turns.
    for (bool style = true;; style = !style) {
        const uint8_t first = s.u8();
        if (first == 0) break;
        if (style) {
            if (first & 8) run.font = s.u16();
            if (first & 4) run.color = s.color(tag == 33);
            if (first & 1) run.x = s.s16() / kTwips;
            if (first & 2) run.y = s.s16() / kTwips;
            if (first & 8) run.height = s.u16() / kTwips;
            continue;
        }
        run.glyphs.clear();
        for (int i = 0; i < first; ++i) {
            const uint32_t index = s.bits(glyph_bits);
            run.glyphs.push_back({index, s.number(advance_bits) / kTwips});
        }
        t.runs.push_back(run);
        for (const auto& g : run.glyphs) run.x += g.advance;
    }
    return t;
}

struct Event { std::string on; std::vector<uint8_t> code; };

// The names of the bits that are set
std::string names_of(uint32_t bits, std::initializer_list<const char*> names) {
    std::string out;
    for (const char* n : names) {
        if (bits & 1) out += (out.empty() ? "" : ", ") + std::string(n);
        bits >>= 1;
    }
    return out;
}

// events: also read the scripts for them; `wide` from SWF version 6
GfxPlacement read_placement(Bits& s, bool third, std::vector<Event>* events = nullptr, bool wide = true) {
    GfxPlacement p;
    const uint8_t flags = s.u8(), more = third ? s.u8() : 0;
    p.move = flags & 1;
    p.depth = s.u16();
    if (more & 8) throw GfxError("it names a class, which GFx 3.3 does not read");
    if (flags & 2) p.character = s.u16();
    if (flags & 4) p.matrix = s.matrix();
    if (flags & 8) p.color = s.color_transform(true);
    if (flags & 16) p.ratio = s.u16() / 65535.0;
    if (flags & 32) p.name = s.text();
    if (flags & 64) p.clip = s.u16();
    if (more & 1) {
        p.filters.emplace();
        auto fixed = [&] { return static_cast<int32_t>(s.u32()) / 65536.0; };
        auto flags_of = [&](GfxFilter& f) {
            const uint8_t bits = s.u8();
            f.inner = bits & 0x80;
            f.knockout = bits & 0x40;
            f.with_object = bits & 0x20;
            f.passes = bits & 0x1f;
        };
        for (int n = s.u8(); n > 0; --n) {
            const uint8_t type = s.u8();
            GfxFilter f;
            switch (type) {
                case 0: case 2:
                    f.kind = type == 0 ? GfxFilter::Kind::Shadow : GfxFilter::Kind::Glow;
                    for (uint8_t& c : f.color) c = s.u8();
                    f.blur_x = fixed();
                    f.blur_y = fixed();
                    if (type == 0) {
                        f.angle = fixed();
                        f.distance = fixed();
                    }
                    f.strength = static_cast<int16_t>(s.u16()) / 256.0;
                    flags_of(f);
                    break;
                case 1:
                    f.kind = GfxFilter::Kind::Blur;
                    f.blur_x = fixed();
                    f.blur_y = fixed();
                    f.passes = s.u8() >> 3;
                    break;
                case 3: s.skip(27); break;  // bevel
                case 4: case 7: { const size_t colors = s.u8(); s.skip(19 + colors * 5); break; }
                case 5: { const size_t c = s.u8(), r = s.u8(); s.skip(13 + 4 * c * r); break; }
                case 6: s.skip(80); break;  // color matrix
                default: throw GfxError("it has a filter of unknown type");
            }
            p.filters->push_back(f);
        }
    }
    if (more & 2) p.blend = s.u8();
    if (!events || !(flags & 0x80)) return p;
    if (more & 4) s.u8();  // kept as a bitmap
    s.u16();
    auto mask = [&]() -> uint32_t { return wide || third ? s.u32() : s.u16(); };
    mask();  // all of them
    while (const uint32_t on = mask()) {
        size_t size = s.u32();
        Event e;
        std::string key;
        if (on & 0x20000) {
            key = " " + std::to_string(s.u8());
            if (size > 0) --size;
        }
        const std::string bytes = s.text(size);
        e.code.assign(bytes.begin(), bytes.end());
        e.on = "onClipEvent(" + names_of(on, {"load", "enterFrame", "unload", "mouseMove", "mouseDown", "mouseUp", "keyDown", "keyUp", "data", "initialize", "press",
                                             "release", "releaseOutside", "rollOver", "rollOut", "dragOver", "dragOut", "keyPress", "construct"}) + key + ")";
        events->push_back(std::move(e));
    }
    return p;
}

std::vector<Event> button_events(std::span<const uint8_t> tag) {
    Bits s(tag);
    s.u16();
    s.u8();
    std::vector<Event> out;
    size_t at = 3;
    for (size_t next = s.u16(); next != 0;) {
        at += next;
        s.go(at);
        next = s.u16();
        const uint16_t on = s.u16();
        const size_t from = at + 4, end = next ? at + next : tag.size();
        if (end < from || end > tag.size()) throw GfxError("a button's scripts end early");
        const int key = on >> 9;
        out.push_back({"on(" + names_of(on & 0x1ff, {"rollOver", "rollOut", "press", "release", "dragOut", "dragOver", "releaseOutside", "dragOver", "dragOut"}) +
                           (key ? " keyPress " + std::to_string(key) : "") + ")",
                       {tag.begin() + static_cast<ptrdiff_t>(from), tag.begin() + static_cast<ptrdiff_t>(end)}});
    }
    return out;
}

std::vector<GfxButton::Part> read_button_parts(Bits& s, int tag) {
    std::vector<GfxButton::Part> parts;
    while (const uint8_t flags = s.u8()) {
        GfxButton::Part part{(flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, {}};
        part.placement.character = s.u16();
        part.placement.depth = s.u16();
        part.placement.matrix = s.matrix();
        if (tag == 34) part.placement.color = s.color_transform(true);
        if (flags & 0x30) throw GfxError("its parts have filters or blend modes, which are not read");
        parts.push_back(std::move(part));
    }
    return parts;
}

GfxButton read_button(Bits& s, int tag) {
    if (tag == 34) {
        s.u8();   // a menu's button
        s.u16();  // where its actions are
    }
    return {read_button_parts(s, tag)};
}

// ---- the movie ----------------------------------------------------------------

class SceneReader {
public:
    GfxScene scene;

    GfxTimeline timeline(const std::vector<GfxTag>& tags, const std::string& where) {
        GfxTimeline t;
        std::vector<GfxPlacement> now;
        for (const GfxTag& tag : tags) {
            if (tag.type == 0) break;
            if (tag.type == 1) {
                t.frames.push_back(std::move(now));
                now.clear();
                continue;
            }
            try {
                read(tag, t, now);
            } catch (const std::exception& e) {
                scene.problems.push_back("Tag " + std::to_string(tag.type) + " in " + where + ": " + e.what());
            }
        }
        if (!now.empty()) t.frames.push_back(std::move(now));
        return t;
    }

private:
    void read(const GfxTag& tag, GfxTimeline& t, std::vector<GfxPlacement>& now) {
        Bits s(tag.data);
        const int type = tag.type;
        auto define = [&](uint16_t id, auto&& what) { scene.characters[id].what = std::move(what); };
        switch (type) {
            case 2: case 22: case 32: case 83: { const uint16_t id = s.u16(); define(id, read_shape(s, type)); break; }
            case 46: case 84: { const uint16_t id = s.u16(); define(id, read_morph(s, type)); break; }
            case 48: case 75: { const uint16_t id = s.u16(); define(id, read_font(s, type)); break; }
            case 11: case 33: { const uint16_t id = s.u16(); define(id, read_static_text(s, type)); break; }
            case 7: case 34: { const uint16_t id = s.u16(); define(id, read_button(s, type)); break; }
            case 37: { auto text = gfx_decode_text(tag.data); define(text.id, std::move(text)); break; }
            case 39: {
                const uint16_t id = s.u16();
                size_t pos = 4;
                if (tag.data.size() < 4) throw GfxError("it ends early");
                define(id, timeline(gfx_parse_tags(tag.data, pos), "sprite " + std::to_string(id)));
                break;
            }
            case 1001: case 1009: {
                const GfxImage i = gfx_decode_image(tag.type, tag.data);
                define(static_cast<uint16_t>(i.id), GfxBitmap{i.file, double(i.width), double(i.height), {}, {}});
                break;
            }
            case 1008: {
                const uint16_t id = s.u16();
                GfxBitmap b;
                b.part_of = s.u16();
                b.part.x0 = s.u16(); b.part.y0 = s.u16(); b.part.x1 = s.u16(); b.part.y1 = s.u16();
                b.width = b.part.x1 - b.part.x0;
                b.height = b.part.y1 - b.part.y0;
                define(id, std::move(b));
                break;
            }
            case 78: {
                const uint16_t id = s.u16();
                if (auto c = scene.characters.find(id); c != scene.characters.end()) c->second.scale9 = s.box();
                break;
            }
            case 4: {
                GfxPlacement p;
                p.character = s.u16();
                p.depth = s.u16();
                p.matrix = s.matrix();
                if (s.more()) p.color = s.color_transform(false);
                now.push_back(std::move(p));
                break;
            }
            case 26: case 70: now.push_back(read_placement(s, type == 70)); break;
            case 5: case 28: {
                GfxPlacement p;
                p.remove = true;
                if (type == 5) s.u16();
                p.depth = s.u16();
                now.push_back(std::move(p));
                break;
            }
            case 9: scene.background = s.color(false); break;
            case 12:
                if (tag.data == std::vector<uint8_t>{7, 0} || tag.data == std::vector<uint8_t>{7}) t.stops.insert(t.frames.size());
                break;
            case 43: t.labels.emplace(s.text(), t.frames.size()); break;
            case 56:
                for (auto& [id, name] : gfx_decode_assets(56, tag.data).names) scene.exports[name] = id;
                break;
            case 57: case 71: {
                const GfxAssets a = gfx_decode_assets(tag.type, tag.data);
                for (const auto& [id, name] : a.names) scene.imports[id] = {a.url, name};
                break;
            }
            default: break;
        }
    }
};

} // namespace

GfxScene gfx_scene(const GfxFile& file) {
    SceneReader r;
    r.scene.stage = {file.frame_size.x_min / kTwips, file.frame_size.y_min / kTwips, file.frame_size.x_max / kTwips, file.frame_size.y_max / kTwips};
    r.scene.frames_per_second = file.frame_rate / 256.0;
    r.scene.root = r.timeline(file.tags, "the movie");
    return std::move(r.scene);
}

GfxCodeList gfx_code(const GfxFile& file) {
    GfxCodeList out;
    auto collect = [&](const auto& self, const std::vector<GfxTag>& tags, std::optional<uint16_t> sprite) -> void {
        size_t frame = 0;
        auto add = [&](GfxCode::Where where, uint16_t character, std::string name, std::string on, std::vector<uint8_t> code) {
            out.code.push_back({where, sprite, frame, character, std::move(name), std::move(on), std::move(code)});
        };
        for (const GfxTag& tag : tags) {
            try {
                Bits s(tag.data);
                switch (tag.type) {
                    case 1: ++frame; break;
                    case 12: add(GfxCode::Where::Frame, 0, {}, {}, tag.data); break;
                    case 59: {
                        const uint16_t id = s.u16();
                        add(GfxCode::Where::Class, id, {}, {}, {tag.data.begin() + 2, tag.data.end()});
                        break;
                    }
                    case 26: case 70: {
                        std::vector<Event> events;
                        const GfxPlacement p = read_placement(s, tag.type == 70, &events, file.swf_version >= 6);
                        for (auto& e : events) add(GfxCode::Where::Clip, p.character.value_or(0), p.name, std::move(e.on), std::move(e.code));
                        break;
                    }
                    case 7: {
                        const uint16_t id = s.u16();
                        read_button_parts(s, 7);
                        const size_t from = s.byte();
                        add(GfxCode::Where::Button, id, {}, "on(release)", {tag.data.begin() + static_cast<ptrdiff_t>(from), tag.data.end()});
                        break;
                    }
                    case 34: {
                        const uint16_t id = s.u16();
                        for (auto& e : button_events(tag.data)) add(GfxCode::Where::Button, id, {}, std::move(e.on), std::move(e.code));
                        break;
                    }
                    case 39: {
                        const uint16_t id = s.u16();
                        size_t pos = 4;
                        if (tag.data.size() < 4) throw GfxError("it ends early");
                        self(self, gfx_parse_tags(tag.data, pos), id);
                        break;
                    }
                    default: break;
                }
            } catch (const std::exception& e) {
                out.problems.push_back("Tag " + std::to_string(tag.type) + (sprite ? " in sprite " + std::to_string(*sprite) : "") + ": " + e.what());
            }
        }
    };
    collect(collect, file.tags, std::nullopt);
    return out;
}

} // namespace lu::assets
