#include <gtest/gtest.h>
#include "netdevil/zone/zal/zal_reader.h"
#include "netdevil/zone/zal/zal_writer.h"

#include <string>
#include <vector>

using namespace lu::assets;

namespace {

std::vector<uint8_t> to_bytes(const std::string& s) {
    return {s.begin(), s.end()};
}

} // anonymous namespace

TEST(ZAL, ParseThreePathsNormalized) {
    auto zal = zal_parse(to_bytes("res\\textures\\image.dds\r\nres/audio/sound.fsb\r\nres\\models\\mesh.nif\r\n"));
    auto paths = zal_asset_paths(zal);
    ASSERT_EQ(paths.size(), 3u);
    EXPECT_EQ(paths[0], "res/textures/image.dds");
    EXPECT_EQ(paths[1], "res/audio/sound.fsb");
    EXPECT_EQ(paths[2], "res/models/mesh.nif");
    EXPECT_EQ(zal.lines[0].text, "res\\textures\\image.dds");  // stored as written
}

TEST(ZAL, EmptyDataReturnsEmptyList) {
    std::vector<uint8_t> empty;
    auto zal = zal_parse(empty);
    EXPECT_TRUE(zal.lines.empty());
    EXPECT_TRUE(zal_asset_paths(zal).empty());
    EXPECT_TRUE(zal_write(zal).empty());
}

TEST(ZAL, BlankLinesAreNotPaths) {
    auto zal = zal_parse(to_bytes("res\\file1.dds\n\n  \nres\\file2.dds\n"));
    auto paths = zal_asset_paths(zal);
    ASSERT_EQ(paths.size(), 2u);
    EXPECT_EQ(paths[0], "res/file1.dds");
    EXPECT_EQ(paths[1], "res/file2.dds");
}

TEST(ZAL, RoundTripPreservesBlankLinesAndSeparators) {
    auto data = to_bytes("audio\\music.fsb\r\n\r\nmesh\\env\\rock.nif\n");
    EXPECT_EQ(zal_write(zal_parse(data)), data);
}

TEST(ZAL, EditedAddedAndRemovedLinesAreWritten) {
    auto zal = zal_parse(to_bytes("a\\one.nif\r\nb\\two.dds\r\n"));
    zal.lines[0].text = "a\\uno.nif";
    zal.lines.push_back({"c\\three.kfm", "\r\n"});
    zal.lines.erase(zal.lines.begin() + 1);
    EXPECT_EQ(zal_write(zal), to_bytes("a\\uno.nif\r\nc\\three.kfm\r\n"));
}

TEST(ZAL, LinesThatWouldNotReadBackThrow) {
    ZalFile zal;
    zal.lines = {{"a\nb", "\r\n"}};
    EXPECT_THROW(zal_write(zal), ZalError);
    zal.lines = {{"a", ""}, {"b", "\r\n"}};  // only the last line may lack a terminator
    EXPECT_THROW(zal_write(zal), ZalError);
    zal.lines = {{"a\r", "\n"}};  // would read back as "a" + "\r\n"
    EXPECT_THROW(zal_write(zal), ZalError);
}
