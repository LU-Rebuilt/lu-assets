#include "netdevil/audio/seq/seq_reader.h"
#include "netdevil/audio/seq/seq_writer.h"

#include <gtest/gtest.h>

using namespace lu::assets;

TEST(Seq, WriteThenParse) {
    SeqFile f;
    f.kind = 2;
    f.position = {389.293f, 333.9f, 673.278f};
    f.length = 10.94f;
    f.loop = 1;
    f.min_distance = 21.0f;
    f.max_distance = 34.0f;
    SeqSound s;
    s.set_name("AG_space-ship_globe");
    s.volume_2 = 35.0f;
    f.sounds.push_back(s);
    auto bytes = seq_write(f);
    ASSERT_EQ(bytes.size(), 224u);
    auto back = seq_parse(bytes);
    ASSERT_EQ(back.sounds.size(), 1u);
    EXPECT_EQ(back.sounds[0].name(), "AG_space-ship_globe");
    EXPECT_EQ(back.sounds[0].volume_2, 35.0f);
    EXPECT_EQ(back.position[1], 333.9f);
    EXPECT_EQ(back.length, 10.94f);
    EXPECT_EQ(back.loop, 1u);
    EXPECT_EQ(seq_write(back), bytes);
}

// The bytes after a name are whatever the saving program's buffer held.
TEST(Seq, KeepsFillerAfterName) {
    SeqFile f;
    f.sounds.resize(1);
    f.sounds[0].name_raw.fill(0xFDFD);
    f.sounds[0].name_raw[0] = 'A';
    f.sounds[0].name_raw[1] = 0;
    auto bytes = seq_write(f);
    auto back = seq_parse(bytes);
    EXPECT_EQ(back.sounds[0].name(), "A");
    EXPECT_EQ(seq_write(back), bytes);
}

TEST(Seq, BadFilesThrow) {
    auto bytes = seq_write(SeqFile{});
    EXPECT_EQ(bytes.size(), 76u);
    auto longer = bytes;
    longer.push_back(0);
    EXPECT_THROW(seq_parse(longer), SeqError);
    bytes[0] = 2;
    EXPECT_THROW(seq_parse(bytes), SeqError);
    SeqSound s;
    EXPECT_THROW(s.set_name(std::string(64, 'a')), SeqError);
}
