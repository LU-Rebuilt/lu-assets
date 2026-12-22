#include "gamebryo/nff/nff_reader.h"
#include "gamebryo/nff/nff_writer.h"

#include <gtest/gtest.h>

using namespace lu::assets;

TEST(Nff, WriteThenParse) {
    NffFile f;
    f.name = "Test_10";
    f.point_size = 10;
    f.char_height = 13;
    f.max_glyph_width = 8;
    f.max_glyph_height = 13;
    f.flags = NFF_BOLD | NFF_ANTIALIASED;
    f.glyphs = {{0x9fbf, 0, 0, 0, 8, 13}, {'A', 1, 11, 0, 19, 13}};
    f.textures.resize(2);
    for (auto& t : f.textures) {
        t.width = 4;
        t.height = 2;
        t.pixels.assign(32, 0x7F);
    }
    auto bytes = nff_write(f);
    auto back = nff_parse(bytes);
    EXPECT_EQ(back.name, "Test_10");
    EXPECT_EQ(back.max_glyph_width, 8);
    EXPECT_EQ(back.flags, 0x1001u);
    ASSERT_EQ(back.glyphs.size(), 2u);
    EXPECT_EQ(back.glyphs[1].character, 'A');
    EXPECT_EQ(back.glyphs[1].texture, 1);
    EXPECT_EQ(back.glyphs[1].right, 19);
    ASSERT_EQ(back.textures.size(), 2u);
    EXPECT_EQ(back.textures[1].pixels.size(), 32u);
    EXPECT_EQ(nff_write(back), bytes);

    auto cut = bytes;
    cut.pop_back();
    EXPECT_THROW(nff_parse(cut), NffError);
    cut = bytes;
    cut.push_back(0);
    EXPECT_THROW(nff_parse(cut), NffError);
    cut = bytes;
    cut[4] = 2;
    EXPECT_THROW(nff_parse(cut), NffError);
    f.textures[0].pixels.pop_back();
    EXPECT_THROW(nff_write(f), NffError);
}
