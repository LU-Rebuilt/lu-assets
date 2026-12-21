#include <gtest/gtest.h>
#include "netdevil/zone/ast/ast_reader.h"
#include "netdevil/zone/ast/ast_writer.h"

#include <string>
#include <vector>

using namespace lu::assets;

namespace {

std::vector<uint8_t> to_bytes(const std::string& s) {
    return {s.begin(), s.end()};
}

using Kind = AstEntry::Kind;

} // anonymous namespace

TEST(AST, AssetPathsAreNormalized) {
    auto ast = ast_parse(to_bytes("A:res\\audio\\file.fsb\r\nA:animations\\minifig\\a.kf\r\nA:res/models/mesh.nif\r\n"));
    auto paths = ast_asset_paths(ast);
    ASSERT_EQ(paths.size(), 3u);
    EXPECT_EQ(paths[0], "res/audio/file.fsb");
    EXPECT_EQ(paths[1], "animations/minifig/a.kf");
    EXPECT_EQ(paths[2], "res/models/mesh.nif");
    EXPECT_EQ(ast.entries[0].text, "res\\audio\\file.fsb");  // stored as written
}

TEST(AST, LotLinesAreObjectTemplatesNotPaths) {
    // From the racetrack .ast files: "L:" lines name LOTs to preload.
    auto ast = ast_parse(to_bytes("\r\n# our current in-race wheels\r\nL:6898\r\nL:13010\r\nA:res\\x.nif\r\n"));
    ASSERT_EQ(ast.entries.size(), 5u);
    EXPECT_EQ(ast.entries[0].kind, Kind::Blank);
    EXPECT_EQ(ast.entries[1].kind, Kind::Comment);
    EXPECT_EQ(ast.entries[1].text, " our current in-race wheels");
    EXPECT_EQ(ast.entries[2].kind, Kind::Lot);
    EXPECT_EQ(ast.entries[2].lot, 6898u);
    EXPECT_EQ(ast_lots(ast), (std::vector<uint32_t>{6898, 13010}));
    auto paths = ast_asset_paths(ast);
    ASSERT_EQ(paths.size(), 1u);  // "L:6898" is not a path
    EXPECT_EQ(paths[0], "res/x.nif");
}

TEST(AST, BadLotThrows) {
    EXPECT_THROW(ast_parse(to_bytes("L:12a\r\n")), AstError);
    EXPECT_THROW(ast_parse(to_bytes("L:\r\n")), AstError);
    EXPECT_THROW(ast_parse(to_bytes("L:4294967296\r\n")), AstError);
    EXPECT_THROW(ast_parse(to_bytes("L:007\r\n")), AstError);  // would not write back
}

TEST(AST, EmptyDataReturnsEmptyList) {
    std::vector<uint8_t> empty;
    auto ast = ast_parse(empty);
    EXPECT_TRUE(ast.entries.empty());
    EXPECT_TRUE(ast_write(ast).empty());
}

TEST(AST, RoundTripPreservesEverything) {
    auto data = to_bytes("\xEF\xBB\xBF#### Test comment\r\nA:mesh\\env\\rock.nif\r\n  \r\nL:6898\r\nstray\nA:mesh\\env\\tree.nif");
    auto ast = ast_parse(data);
    EXPECT_TRUE(ast.utf8_bom);
    EXPECT_EQ(ast.entries[4].kind, Kind::Other);
    EXPECT_EQ(ast_write(ast), data);
}

TEST(AST, EditsAreWritten) {
    auto ast = ast_parse(to_bytes("#assets\r\nA:a\\one.nif\r\nL:1\r\n"));
    ast.entries[1].text = "a\\two.nif";
    ast.entries[2].lot = 4242;
    ast.entries[0].text = "edited";
    AstEntry e;
    e.kind = Kind::Lot;
    e.lot = 7;
    ast.entries.push_back(e);
    EXPECT_EQ(ast_write(ast), to_bytes("#edited\r\nA:a\\two.nif\r\nL:4242\r\nL:7\r\n"));
}

TEST(AST, EntriesThatWouldNotReadBackThrow) {
    AstFile ast;
    AstEntry e;
    e.kind = Kind::Other;
    e.text = "A:looks like an asset";
    ast.entries = {e};
    EXPECT_THROW(ast_write(ast), AstError);
    e.kind = Kind::Asset;
    e.text = "two\nlines";
    ast.entries = {e};
    EXPECT_THROW(ast_write(ast), AstError);
    e.text = "x";
    e.terminator = "";
    ast.entries = {e, e};  // only the last entry may lack a terminator
    EXPECT_THROW(ast_write(ast), AstError);
}
