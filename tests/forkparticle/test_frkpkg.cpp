#include "forkparticle/pkg/frkpkg_reader.h"
#include "forkparticle/pkg/frkpkg_writer.h"

#include <gtest/gtest.h>

using namespace lu::assets;

TEST(FrkPkg, WriteThenParse) {
    FrkPkgFile f;
    f.entries.resize(2);
    f.entries[0].set_name("effect.peb");
    f.entries[0].data.assign(10, 1);  // padded to 32
    f.entries[1].set_name("glow.tga");
    f.entries[1].type = FrkPkgType::Texture;
    f.entries[1].data.assign(64, 2);
    auto bytes = frkpkg_write(f);
    ASSERT_EQ(bytes.size(), 0x40u + 32 + 0x40 + 64);
    auto back = frkpkg_parse(bytes);
    ASSERT_EQ(back.entries.size(), 2u);
    EXPECT_EQ(back.entries[0].name(), "effect.peb");
    EXPECT_EQ(back.entries[0].data.size(), 32u);
    EXPECT_EQ(back.entries[1].type, FrkPkgType::Texture);
    EXPECT_EQ(frkpkg_write(back), bytes);

    auto bad = bytes;
    bad.pop_back();
    EXPECT_THROW(frkpkg_parse(bad), FrkPkgError);
    bad = bytes;
    bad[0x24] = 0x20;  // header size
    EXPECT_THROW(frkpkg_parse(bad), FrkPkgError);
    EXPECT_THROW(frkpkg_parse({}), FrkPkgError);
    EXPECT_THROW(f.entries[0].set_name(std::string(32, 'a')), FrkPkgError);
}

TEST(FrkPkg, FileWithoutPadding) {
    FrkPkgEntry e;
    e.type = FrkPkgType::Model;
    e.data = {'x', 'o', 'f', '\n', 0, 0, 0};
    EXPECT_EQ(e.file().size(), 4u);
    e.type = FrkPkgType::Texture;
    const char footer[] = "TRUEVISION-XFILE.";
    e.data.assign(18, 9);
    e.data.insert(e.data.end(), footer, footer + sizeof(footer));
    e.data.resize(64);
    EXPECT_EQ(e.file().size(), 36u);
    e.data.assign(64, 0);  // no footer
    EXPECT_EQ(e.file().size(), 64u);
}
