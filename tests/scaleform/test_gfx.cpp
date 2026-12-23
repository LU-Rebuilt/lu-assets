#include <gtest/gtest.h>
#include "scaleform/gfx/gfx_content.h"
#include "scaleform/gfx/gfx_reader.h"
#include "scaleform/gfx/gfx_scene.h"
#include "scaleform/gfx/gfx_writer.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

using namespace lu::assets;

namespace {

// Build a minimal GFX (uncompressed) file in memory.
// RECT: xmin=0, xmax=550, ymin=0, ymax=400 (TWIPS), nbits=11
// Bit layout: [01011 | 00000000000 | 01000100110 | 00000000000 | 00110010000]
// = 0x58 0x00 0x44 0xC0 0x00 0xC8 0x00 (7 bytes, last bit padding)
static const uint8_t RECT_BYTES[] = {0x58, 0x00, 0x44, 0xC0, 0x00, 0xC8, 0x00};

// Make a short-form tag record header (type << 6 | len, only valid when len < 63).
static uint16_t make_tag_hdr(uint16_t type, uint8_t len) {
    return static_cast<uint16_t>((type << 6) | (len & 0x3F));
}

// Build a complete uncompressed GFX body (everything after the 8-byte header).
static std::vector<uint8_t> make_body(uint16_t frame_rate_88,  // 8.8 fixed
                                       uint16_t frame_count,
                                       std::vector<std::pair<uint16_t, std::vector<uint8_t>>> tags) {
    std::vector<uint8_t> body;
    // RECT
    body.insert(body.end(), RECT_BYTES, RECT_BYTES + sizeof(RECT_BYTES));
    // FrameRate (LE u16)
    body.push_back(frame_rate_88 & 0xFF);
    body.push_back(frame_rate_88 >> 8);
    // FrameCount (LE u16)
    body.push_back(frame_count & 0xFF);
    body.push_back(frame_count >> 8);
    // Tags
    for (auto& [type, data] : tags) {
        uint16_t hdr;
        if (data.size() < 63) {
            hdr = make_tag_hdr(type, static_cast<uint8_t>(data.size()));
            body.push_back(hdr & 0xFF);
            body.push_back(hdr >> 8);
        } else {
            hdr = make_tag_hdr(type, 0x3F);
            body.push_back(hdr & 0xFF);
            body.push_back(hdr >> 8);
            uint32_t len = static_cast<uint32_t>(data.size());
            body.push_back(len & 0xFF); body.push_back((len>>8)&0xFF);
            body.push_back((len>>16)&0xFF); body.push_back(len>>24);
        }
        body.insert(body.end(), data.begin(), data.end());
    }
    // End tag (type=0, len=0)
    body.push_back(0x00); body.push_back(0x00);
    return body;
}

static std::vector<uint8_t> make_gfx(uint8_t version, uint16_t frame_rate_88,
                                      uint16_t frame_count,
                                      std::vector<std::pair<uint16_t, std::vector<uint8_t>>> tags = {}) {
    auto body = make_body(frame_rate_88, frame_count, std::move(tags));
    uint32_t total_len = static_cast<uint32_t>(8 + body.size());

    std::vector<uint8_t> file;
    file.push_back('G'); file.push_back('F'); file.push_back('X');
    file.push_back(version);
    file.push_back(total_len & 0xFF); file.push_back((total_len>>8)&0xFF);
    file.push_back((total_len>>16)&0xFF); file.push_back(total_len>>24);
    file.insert(file.end(), body.begin(), body.end());
    return file;
}

} // namespace

// ---------------------------------------------------------------------------
// Error cases
// ---------------------------------------------------------------------------

TEST(Gfx, TooSmallThrows) {
    std::vector<uint8_t> tiny(4, 0);
    EXPECT_THROW(gfx_parse(tiny), GfxError);
}

TEST(Gfx, BadMagicThrows) {
    auto gfx = make_gfx(10, 24*256, 1);
    gfx[0] = 'X'; gfx[1] = 'X'; gfx[2] = 'X'; // bad magic
    EXPECT_THROW(gfx_parse(gfx), GfxError);
}

// ---------------------------------------------------------------------------
// Header parsing
// ---------------------------------------------------------------------------

TEST(Gfx, UncompressedHeaderParsed) {
    auto gfx = make_gfx(10, 24*256, 3);
    auto f = gfx_parse(gfx);
    EXPECT_FALSE(f.is_compressed);
    EXPECT_EQ(f.swf_version, 10);
    EXPECT_EQ(f.frame_count, 3);
    // FrameRate: 24 fps = 24*256 = 6144 (8.8 fixed)
    EXPECT_EQ(f.frame_rate, 24 * 256);
}

TEST(Gfx, FWSMagicAccepted) {
    // Standard SWF magic should also parse
    auto gfx = make_gfx(10, 30*256, 1);
    gfx[0] = 'F'; gfx[1] = 'W'; gfx[2] = 'S';
    auto f = gfx_parse(gfx);
    EXPECT_FALSE(f.is_compressed);
    EXPECT_EQ(f.swf_version, 10);
}

// ---------------------------------------------------------------------------
// RECT parsing
// ---------------------------------------------------------------------------

TEST(Gfx, FrameSizeParsed) {
    // RECT bytes encode xmin=0, xmax=550, ymin=0, ymax=400 with nbits=11
    auto gfx = make_gfx(10, 30*256, 1);
    auto f = gfx_parse(gfx);
    EXPECT_EQ(f.frame_size.x_min, 0);
    EXPECT_EQ(f.frame_size.x_max, 550);
    EXPECT_EQ(f.frame_size.y_min, 0);
    EXPECT_EQ(f.frame_size.y_max, 400);
}

// ---------------------------------------------------------------------------
// Tag parsing
// ---------------------------------------------------------------------------

TEST(Gfx, MinimalFileHasEndTag) {
    // Even an empty-tag file must end with the End tag (type=0)
    auto gfx = make_gfx(10, 24*256, 1);
    auto f = gfx_parse(gfx);
    ASSERT_FALSE(f.tags.empty());
    EXPECT_EQ(f.tags.back().type, 0);
}

TEST(Gfx, TagsExtracted) {
    // FileAttributes(69) + SetBackgroundColor(9) + ShowFrame(1) + End(0)
    auto gfx = make_gfx(8, 24*256, 1, {
        {69, {0x08, 0x00, 0x00, 0x00}},   // FileAttributes
        {9,  {0xFF, 0x00, 0x00}},          // SetBackgroundColor (white)
        {1,  {}},                           // ShowFrame
    });
    auto f = gfx_parse(gfx);
    // tags: FileAttributes, SetBackgroundColor, ShowFrame, End
    ASSERT_EQ(f.tags.size(), 4u);
    EXPECT_EQ(f.tags[0].type, 69u);
    EXPECT_EQ(f.tags[0].data, (std::vector<uint8_t>{0x08,0x00,0x00,0x00}));
    EXPECT_EQ(f.tags[1].type, 9u);
    EXPECT_EQ(f.tags[1].data, (std::vector<uint8_t>{0xFF,0x00,0x00}));
    EXPECT_EQ(f.tags[2].type, 1u);
    EXPECT_TRUE(f.tags[2].data.empty());
    EXPECT_EQ(f.tags[3].type, 0u); // End
}

TEST(Gfx, LongFormTagParsed) {
    // A tag with payload >= 63 bytes requires the long-form record header
    std::vector<uint8_t> big_payload(100, 0xAB);
    auto gfx = make_gfx(8, 24*256, 1, {
        {87, big_payload},  // DefineBinaryData
    });
    auto f = gfx_parse(gfx);
    ASSERT_EQ(f.tags.size(), 2u); // DefineBinaryData + End
    EXPECT_EQ(f.tags[0].type, 87u);
    EXPECT_EQ(f.tags[0].data.size(), 100u);
    EXPECT_EQ(f.tags[0].data[0], 0xABu);
}

TEST(Gfx, ScaleformCustomTagAccepted) {
    // Scaleform extension tags (>= 1000) must parse without error
    auto gfx = make_gfx(10, 30*256, 1, {
        {1000, {0x01, 0x02, 0x03}},
        {1001, {0xAA, 0xBB}},
    });
    auto f = gfx_parse(gfx);
    ASSERT_GE(f.tags.size(), 3u);
    EXPECT_EQ(f.tags[0].type, 1000u);
    EXPECT_EQ(f.tags[1].type, 1001u);
    EXPECT_EQ(f.tags.back().type, 0u); // End
}

// ---------------------------------------------------------------------------
// Raw data coverage (no gaps)
// ---------------------------------------------------------------------------

TEST(Gfx, SwfDataStoresAllBytes) {
    auto gfx = make_gfx(10, 24*256, 1, {{69, {0x00,0x00,0x00,0x00}}});
    auto f = gfx_parse(gfx);
    // Uncompressed: swf_data == input
    EXPECT_EQ(f.swf_data, gfx);
}

// ---------------------------------------------------------------------------
// Multiple frames
// ---------------------------------------------------------------------------

TEST(Gfx, FrameCountPreserved) {
    auto gfx = make_gfx(8, 12*256, 5, { // 5 frames at 12 fps
        {1, {}}, {1, {}}, {1, {}}, {1, {}}, {1, {}},
    });
    auto f = gfx_parse(gfx);
    EXPECT_EQ(f.frame_count, 5u);
    EXPECT_EQ(f.frame_rate, 12 * 256u);
}

// ---------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------

TEST(Gfx, WriteRoundTripsWithTrailingBytesAndLongForm) {
    auto gfx = make_gfx(8, 30*256, 1, {{9, {1, 2, 3}}, {39, std::vector<uint8_t>(100, 7)}});
    gfx.insert(gfx.end(), {0xAA, 0xBB, 0xCC});  // leftovers after the End tag
    auto f = gfx_parse(gfx);
    EXPECT_EQ(f.trailing.size(), 3u);
    EXPECT_EQ(gfx_write(f), gfx);

    f.tags[0].long_form = true;
    auto bytes = gfx_write(f);
    EXPECT_EQ(bytes.size(), gfx.size() + 4);
    auto back = gfx_parse(bytes);
    EXPECT_TRUE(back.tags[0].long_form);
    EXPECT_EQ(back.file_length_field, bytes.size() - 3);
    EXPECT_EQ(gfx_write(back), bytes);
}

TEST(Gfx, WriteCompressedRoundTrips) {
    auto f = gfx_parse(make_gfx(8, 30*256, 1, {{12, std::vector<uint8_t>(5000, 3)}}));
    f.is_compressed = true;
    for (int level : {6, 9}) {
        f.compression_level = level;
        auto bytes = gfx_write(f);
        EXPECT_EQ(bytes[0], 'C');
        EXPECT_LT(bytes.size(), 1000u);
        auto back = gfx_parse(bytes);
        EXPECT_EQ(back.compression_level, level);
        EXPECT_EQ(back.tags[0].data.size(), 5000u);
        EXPECT_EQ(gfx_write(back), bytes);
    }
}

TEST(Gfx, WriteKeepsMagicAndGrowsFrameSize) {
    auto gfx = make_gfx(10, 30*256, 1);
    gfx[0] = 'F'; gfx[1] = 'W'; gfx[2] = 'S';
    auto f = gfx_parse(gfx);
    EXPECT_EQ(gfx_write(f), gfx);
    f.frame_size.x_max = 20480;
    f.frame_size.y_min = -5000;
    auto back = gfx_parse(gfx_write(f));
    EXPECT_FALSE(back.is_scaleform);
    EXPECT_EQ(back.frame_size.x_max, 20480);
    EXPECT_EQ(back.frame_size.y_min, -5000);
}

// ---- What is inside the tags (gfx_content.h) ----

TEST(GfxContent, ReadsAndChangesTextsImagesAndScripts) {
    GfxImage image;
    image.id = 7;
    image.width = 100;
    image.height = 50;
    image.export_name = "pic";
    image.file = "ui_I7.dds";
    GfxEditText text;
    text.id = 8;
    text.bounds = {-40, 2000, -40, 400};
    text.flags = GfxEditText::ReadOnly;
    text.font = 3;
    text.height = 240;
    text.color = {1, 2, 3, 255};
    text.layout = GfxEditText::Layout{2, 0, 20, -10, 40};
    text.variable = "";
    text.text = "Hello";
    GfxAssets exports;
    exports.names = {{7, "pic"}, {8, "greeting"}};

    const std::vector<uint8_t> code = {0x88, 7, 0, 2, 0, 'a', 0, 'b', 'c', 0,  // pool: "a", "bc"
                                       0x96, 5, 0, 8, 1, 0, 'x', 0,            // push pool[1], "x"
                                       0};
    // A sprite with one frame label and the script
    std::vector<uint8_t> sprite = {9, 0, 1, 0};
    GfxTag label{43, {'g', 'o', 0}}, action{12, code}, end{0, {}};
    const auto inner = gfx_write_tags({label, action, end});
    sprite.insert(sprite.end(), inner.begin(), inner.end());

    GfxFile f = gfx_parse(make_gfx(10, 30 * 256, 1, {{1001, gfx_encode(image)}, {37, gfx_encode(text)}, {39, sprite}, {56, gfx_encode(exports)}}));
    GfxContent c = gfx_content(f);
    ASSERT_EQ(c.images.size(), 1u);
    EXPECT_EQ(c.images[0].value.file, "ui_I7.dds");
    ASSERT_EQ(c.texts.size(), 1u);
    EXPECT_EQ(c.texts[0].value.text, "Hello");
    EXPECT_EQ(c.texts[0].value.bounds.x_max, 2000);
    EXPECT_EQ(c.texts[0].value.layout->indent, -10);
    EXPECT_TRUE(c.texts[0].value.flags & GfxEditText::HasText);
    ASSERT_EQ(c.labels.size(), 1u);
    EXPECT_EQ(c.labels[0].value, "go");
    ASSERT_EQ(c.scripts.size(), 1u);
    EXPECT_EQ(c.scripts[0].path, (GfxTagPath{2, 1}));
    EXPECT_EQ(c.scripts[0].value.pool, (std::vector<std::string>{"a", "bc"}));
    ASSERT_EQ(c.exports.size(), 1u);
    EXPECT_EQ(c.exports[0].value.names[1].second, "greeting");

    c.images[0].value.file = "other.dds";
    gfx_replace_tag(f, c.images[0].path, gfx_encode(c.images[0].value));
    c.texts[0].value.text.reset();
    gfx_replace_tag(f, c.texts[0].path, gfx_encode(c.texts[0].value));
    const GfxTag old = gfx_tag_at(f, c.scripts[0].path);
    EXPECT_EQ(gfx_with_pool(12, old.data, {"a", "bc"}), old.data);
    gfx_replace_tag(f, c.scripts[0].path, gfx_with_pool(12, old.data, {"longer", ""}));
    EXPECT_THROW(gfx_with_pool(12, old.data, {"one"}), GfxError);

    const GfxContent now = gfx_content(gfx_parse(gfx_write(f)));
    EXPECT_EQ(now.images[0].value.file, "other.dds");
    EXPECT_FALSE(now.texts[0].value.text);
    EXPECT_FALSE(now.texts[0].value.flags & GfxEditText::HasText);
    EXPECT_EQ(now.scripts[0].value.pool, (std::vector<std::string>{"longer", ""}));
    EXPECT_EQ(now.labels[0].value, "go");
    const auto after = gfx_tag_at(f, c.scripts[0].path).data;
    EXPECT_TRUE(std::equal(code.end() - 9, code.end(), after.end() - 9));  // the code itself
}

TEST(GfxContent, TagsThatEndEarlyThrow) {
    EXPECT_THROW(gfx_decode_image(1001, std::vector<uint8_t>{1, 0, 14}), GfxError);
    EXPECT_THROW(gfx_decode_text(std::vector<uint8_t>{1, 0, 0}), GfxError);
    EXPECT_THROW(gfx_decode_assets(56, std::vector<uint8_t>{1, 0, 1, 0, 'a'}), GfxError);
    GfxImage i;
    i.file.assign(256, 'x');
    EXPECT_THROW(gfx_encode(i), GfxError);
}

namespace {
struct Bits {
    std::string bits;
    void put(int v, int n) { for (int i = n - 1; i >= 0; --i) bits += (v >> i & 1) ? '1' : '0'; }
    void align() { while (bits.size() % 8) bits += '0'; }
    std::vector<uint8_t> bytes() {
        align();
        std::vector<uint8_t> out;
        for (size_t i = 0; i < bits.size(); i += 8)
            out.push_back(static_cast<uint8_t>(std::stoi(bits.substr(i, 8), nullptr, 2)));
        return out;
    }
};

// DefineShape 20: a red square of 50 by 50 pixels
std::vector<uint8_t> red_square() {
    Bits b;
    b.put(20, 8); b.put(0, 8);
    b.put(12, 5);
    for (int v : {0, 1000, 0, 1000}) b.put(v, 12);
    b.align();
    for (int v : {1, 0, 255, 0, 0, 0}) b.put(v, 8);  // one solid fill, no lines
    b.put(1, 4); b.put(0, 4);
    b.put(0b000100, 6); b.put(1, 1);                 // fill on the right side
    for (auto [vertical, d] : {std::pair{0, 1000}, {1, 1000}, {0, -1000}, {1, -1000}}) {
        b.put(0b11, 2); b.put(10, 4); b.put(0, 1); b.put(vertical, 1); b.put(d, 12);
    }
    b.put(0, 6);
    return b.bytes();
}
} // namespace

TEST(GfxScene, ShapesPlacementsAndStops) {
    const std::vector<uint8_t> place = {0x06, 1, 0, 20, 0, 0b00010100, 0b11111010, 0, 0};  // 25 pixels right
    const GfxFile f = gfx_parse(make_gfx(10, 30 * 256, 2, {{2, red_square()}, {43, {'g', 'o', 0}}, {26, place}, {1, {}},
                                                           {12, {7, 0}}, {28, {1, 0}}, {1, {}}}));
    const GfxScene s = gfx_scene(f);
    EXPECT_TRUE(s.problems.empty());
    ASSERT_TRUE(s.characters.count(20));
    const auto& shape = std::get<GfxShape>(s.characters.at(20).what);
    EXPECT_DOUBLE_EQ(shape.bounds.x1, 50);
    ASSERT_EQ(shape.fills.size(), 1u);
    EXPECT_EQ(shape.fills[0].color, (GfxColor{255, 0, 0, 255}));
    ASSERT_EQ(shape.layers.size(), 1u);
    ASSERT_EQ(shape.layers[0].outlines.size(), 1u);
    const auto& outline = shape.layers[0].outlines[0];
    ASSERT_EQ(outline.size(), 4u);
    EXPECT_DOUBLE_EQ(outline.back().x1, outline.front().x0);
    EXPECT_DOUBLE_EQ(outline.back().y1, outline.front().y0);

    ASSERT_EQ(s.root.frames.size(), 2u);
    ASSERT_EQ(s.root.frames[0].size(), 1u);
    EXPECT_EQ(s.root.frames[0][0].character, 20);
    EXPECT_DOUBLE_EQ(s.root.frames[0][0].matrix->tx, 25);
    ASSERT_EQ(s.root.frames[1].size(), 1u);
    EXPECT_TRUE(s.root.frames[1][0].remove);
    EXPECT_EQ(s.root.labels.at("go"), 0u);
    EXPECT_EQ(s.root.stops, (std::set<size_t>{1}));
}

TEST(GfxScene, ReadsShadowsAndTheBlendModeBehindThem) {
    const std::vector<uint8_t> place = {0x02, 0x03, 1, 0, 20, 0, 1,
                                        0, 10, 20, 30, 128, 0, 0, 5, 0, 0, 0x80, 2, 0,  // shadow, blur 5 by 2.5
                                        0, 0, 1, 0, 0, 0, 3, 0, 0x80, 1, 0x23,          // angle 1, distance 3, strength 1.5
                                        3};
    const GfxScene s = gfx_scene(gfx_parse(make_gfx(10, 30 * 256, 1, {{2, red_square()}, {70, place}, {1, {}}})));
    ASSERT_TRUE(s.problems.empty()) << s.problems[0];
    const auto& p = s.root.frames.at(0).at(0);
    EXPECT_EQ(p.blend, 3);
    ASSERT_TRUE(p.filters && p.filters->size() == 1);
    const GfxFilter& f = (*p.filters)[0];
    EXPECT_EQ(f.kind, GfxFilter::Kind::Shadow);
    EXPECT_EQ(f.color, (GfxColor{10, 20, 30, 128}));
    EXPECT_DOUBLE_EQ(f.blur_x, 5);
    EXPECT_DOUBLE_EQ(f.blur_y, 2.5);
    EXPECT_DOUBLE_EQ(f.angle, 1);
    EXPECT_DOUBLE_EQ(f.distance, 3);
    EXPECT_DOUBLE_EQ(f.strength, 1.5);
    EXPECT_EQ(f.passes, 3);
    EXPECT_TRUE(f.with_object);
    EXPECT_FALSE(f.inner || f.knockout);
}

TEST(GfxScene, ATagThatEndsEarlyIsAProblemAndTheRestIsThere) {
    auto broken = red_square();
    broken.resize(6);
    broken[0] = 21;
    const GfxScene s = gfx_scene(gfx_parse(make_gfx(10, 30 * 256, 1, {{2, broken}, {2, red_square()}, {1, {}}})));
    EXPECT_EQ(s.problems.size(), 1u);
    EXPECT_TRUE(s.characters.count(20));
}
