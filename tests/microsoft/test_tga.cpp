#include <gtest/gtest.h>
#include "microsoft/tga/tga_reader.h"

#include <vector>

using namespace lu::assets;

TEST(TGA, EmptyDataThrows) {
    std::vector<uint8_t> empty;
    EXPECT_THROW(tga_load(empty), TgaError);
}

TEST(TGA, InvalidDataThrows) {
    // Random bytes that are not a valid TGA
    std::vector<uint8_t> garbage = {0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x01, 0x02, 0x03};
    EXPECT_THROW(tga_load(garbage), TgaError);
}

TEST(TGA, StructDefaults) {
    TgaImage img;
    EXPECT_EQ(img.width, 0);
    EXPECT_EQ(img.height, 0);
    EXPECT_EQ(img.channels, 0);
    EXPECT_TRUE(img.pixel_data.empty());
}

// ---- Structural container parse + round-trip (tga_parse / tga_write) ----

#include "microsoft/tga/tga_reader.h"
#include "microsoft/tga/tga_writer.h"

namespace {

std::vector<uint8_t> build_tga_container() {
    // 2x1 uncompressed 24-bit truecolor, 1-byte image ID, no palette
    std::vector<uint8_t> d = {
        1,          // id_length
        0,          // color_map_type
        2,          // image_type: uncompressed truecolor
        0, 0,       // color_map_first
        0, 0,       // color_map_length
        0,          // color_map_depth
        0, 0,       // x_origin
        0, 0,       // y_origin
        2, 0,       // width
        1, 0,       // height
        24,         // bits_per_pixel
        0x20,       // descriptor (top-left origin)
        0x42,       // image ID byte
        10, 20, 30, // pixel 0 BGR
        40, 50, 60, // pixel 1 BGR
    };
    return d;
}

} // anonymous namespace

TEST(TGA, StructuralParseFields) {
    auto data = build_tga_container();
    auto tga = tga_parse(data);
    EXPECT_EQ(tga.image_type, 2);
    EXPECT_EQ(tga.width, 2);
    EXPECT_EQ(tga.height, 1);
    EXPECT_EQ(tga.bits_per_pixel, 24);
    EXPECT_EQ(tga.descriptor, 0x20);
    EXPECT_EQ(tga.image_id, std::vector<uint8_t>{0x42});
    EXPECT_TRUE(tga.color_map.empty());
    EXPECT_EQ(tga.image_data, (std::vector<uint8_t>{10, 20, 30, 40, 50, 60}));
    EXPECT_TRUE(tga.extra.empty());
    EXPECT_FALSE(tga.has_footer);
}

TEST(TGA, RoundTripByteIdentical) {
    auto data = build_tga_container();
    auto tga = tga_parse(data);
    EXPECT_EQ(tga_write(tga), data);
}

TEST(TGA, StructuralParseTooSmallThrows) {
    std::vector<uint8_t> tiny(10, 0);
    EXPECT_THROW(tga_parse(tiny), TgaError);
}

namespace {

void append_footer(std::vector<uint8_t>& d, uint32_t ext = 0, uint32_t dev = 0) {
    for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(ext >> (8 * i)));
    for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(dev >> (8 * i)));
    const char sig[] = "TRUEVISION-XFILE.";
    d.insert(d.end(), sig, sig + 18); // includes the terminating NUL
}

// 3x1 RLE truecolor: one run packet of 2 pixels, one raw packet of 1 pixel.
std::vector<uint8_t> build_rle_tga() {
    std::vector<uint8_t> d = {0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 1, 0, 24, 0};
    d.insert(d.end(), {0x81, 1, 2, 3});  // run: 2 pixels of (1,2,3)
    d.insert(d.end(), {0x00, 4, 5, 6});  // raw: 1 pixel
    return d;
}

} // namespace

TEST(TGA, FooterIsParsed) {
    auto data = build_tga_container();
    append_footer(data);
    auto tga = tga_parse(data);
    EXPECT_TRUE(tga.has_footer);
    EXPECT_EQ(tga.extension_offset, 0u);
    EXPECT_TRUE(tga.extra.empty());
    EXPECT_EQ(tga_write(tga), data);
}

TEST(TGA, ExtraBytesBeforeFooterAreKept) {
    auto data = build_tga_container();
    data.insert(data.end(), {0xde, 0xad});
    append_footer(data, 25);
    auto tga = tga_parse(data);
    EXPECT_EQ(tga.extra, (std::vector<uint8_t>{0xde, 0xad}));
    EXPECT_EQ(tga.extension_offset, 25u);
    EXPECT_EQ(tga_write(tga), data);
}

TEST(TGA, RleDataIsMeasured) {
    auto data = build_rle_tga();
    append_footer(data);
    auto tga = tga_parse(data);
    EXPECT_EQ(tga.image_data.size(), 8u);
    EXPECT_TRUE(tga.extra.empty());
    EXPECT_EQ(tga_write(tga), data);
}

TEST(TGA, TruncatedPixelsThrow) {
    auto data = build_tga_container();
    data.pop_back();
    EXPECT_THROW(tga_parse(data), TgaError);
    auto rle = build_rle_tga();
    rle.resize(rle.size() - 2);
    EXPECT_THROW(tga_parse(rle), TgaError);
}

TEST(TGA, ColorMapIsParsed) {
    // 2x1 color-mapped image, 3-entry 24-bit palette, 8-bit indices.
    std::vector<uint8_t> d = {0, 1, 1, 0, 0, 3, 0, 24, 0, 0, 0, 0, 2, 0, 1, 0, 8, 0};
    d.insert(d.end(), {1, 1, 1, 2, 2, 2, 3, 3, 3});
    d.insert(d.end(), {2, 0});
    auto tga = tga_parse(d);
    EXPECT_EQ(tga.color_map.size(), 9u);
    EXPECT_EQ(tga.image_data, (std::vector<uint8_t>{2, 0}));
    EXPECT_EQ(tga_write(tga), d);
}

TEST(TGA, EditsReachTheOutput) {
    auto data = build_tga_container();
    append_footer(data);
    auto tga = tga_parse(data);
    tga.image_data[0] = 99;
    tga.descriptor = 0x08;
    tga.image_id = {1, 2, 3};
    tga.id_length = 3;
    auto out = tga_write(tga);
    auto again = tga_parse(out);
    EXPECT_EQ(again.image_data[0], 99);
    EXPECT_EQ(again.descriptor, 0x08);
    EXPECT_EQ(again.image_id, (std::vector<uint8_t>{1, 2, 3}));
    EXPECT_TRUE(again.has_footer);
}

TEST(TGA, WriterRejectsMismatchedAreas) {
    auto tga = tga_parse(build_tga_container());
    auto t1 = tga;
    t1.image_data.pop_back();
    EXPECT_THROW(tga_write(t1), TgaError);
    auto t2 = tga;
    t2.image_data.push_back(0);
    EXPECT_THROW(tga_write(t2), TgaError);
    auto t3 = tga;
    t3.id_length = 5;
    EXPECT_THROW(tga_write(t3), TgaError);
    auto t4 = tga;
    t4.width = 3;
    EXPECT_THROW(tga_write(t4), TgaError);
}
