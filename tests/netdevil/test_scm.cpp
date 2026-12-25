#include <gtest/gtest.h>
#include "netdevil/macros/scm/scm_reader.h"
#include "netdevil/macros/scm/scm_writer.h"

#include <string>
#include <vector>

using namespace lu::assets;

namespace {

std::vector<uint8_t> to_bytes(const std::string& s) {
    return {s.begin(), s.end()};
}

} // anonymous namespace

TEST(SCM, ParseSlashCommands) {
    auto cmds = scm_commands(scm_parse(to_bytes("/gmadditem 3\r\n/teleport 100 200 300\r\n/fly 1")));
    ASSERT_EQ(cmds.size(), 3u);
    EXPECT_EQ(cmds[0], "/gmadditem 3");
    EXPECT_EQ(cmds[1], "/teleport 100 200 300");
    EXPECT_EQ(cmds[2], "/fly 1");
}

TEST(SCM, EmptyDataReturnsEmptyList) {
    std::vector<uint8_t> empty;
    auto scm = scm_parse(empty);
    EXPECT_TRUE(scm.lines.empty());
    EXPECT_TRUE(scm_commands(scm).empty());
}

TEST(SCM, CommentsBlankLinesAndTextAreNotCommands) {
    // Shapes from client macro files: '#' headings, blank and whitespace-only lines,
    // plain notes, a command indented by a space, a UTF-8 BOM before the first command.
    auto scm = scm_parse(to_bytes(
        "\xEF\xBB\xBF/gmadditem 11511\r\n"
        "#Sentinel\r\n"
        "\r\n"
        "\t\r\n"
        "These are a sample of Forbidden Valley items\r\n"
        " /setinventorysize 1000\r\n"
        "-p10\r\n"));
    auto cmds = scm_commands(scm);
    ASSERT_EQ(cmds.size(), 2u);
    EXPECT_EQ(cmds[0], "/gmadditem 11511");
    EXPECT_EQ(cmds[1], "/setinventorysize 1000");
    EXPECT_EQ(scm.lines.size(), 7u);
}

TEST(SCM, RoundTripPreservesBlankLinesAndTerminators) {
    auto data = to_bytes("/setflag 1 1\r\n\r\n/pause 2");  // CRLF + no final newline
    EXPECT_EQ(scm_write(scm_parse(data)), data);
}

TEST(SCM, EditedLinesAreWritten) {
    auto scm = scm_parse(to_bytes("/gmadditem 1\r\n/gmadditem 2\r\n"));
    scm.lines[1].text = "/gmadditem 3";
    scm.lines.insert(scm.lines.begin(), {"#items", "\r\n"});
    EXPECT_EQ(scm_write(scm), to_bytes("#items\r\n/gmadditem 1\r\n/gmadditem 3\r\n"));
}

TEST(SCM, LinesThatWouldNotReadBackThrow) {
    ScmFile scm;
    scm.lines = {{"/a", "\r"}};
    EXPECT_THROW(scm_write(scm), ScmError);
    scm.lines = {{"", ""}};
    EXPECT_THROW(scm_write(scm), ScmError);
}

TEST(SCM, RunSteps) {
    auto steps = scm_run_steps(scm_parse(to_bytes(
        "#Sentinel\r\n"
        "/gmadditem 1  \r\n"
        "\r\n"
        "   \r\n"
        "-Zen Bamboo Model\r\n"
        "-p20\r\n"
        "/teleport 1 2 3\r\n"
        " /setinventorysize 1000\r\n"
        "-p\r\n"
        "-\r\n"
        "Done!")));
    ASSERT_EQ(steps.size(), 4u);
    EXPECT_EQ(steps[0].text, "/gmadditem 1");
    EXPECT_FALSE(steps[0].pause);
    EXPECT_TRUE(steps[0].is_command());
    EXPECT_EQ(steps[1].text, "/teleport 1 2 3");
    EXPECT_EQ(steps[1].pause, 20);
    EXPECT_FALSE(steps[2].is_command());  // the space is typed into the chat too
    EXPECT_EQ(steps[2].pause, 20);
    EXPECT_EQ(steps[3].text, "Done!");
    EXPECT_FALSE(steps[3].is_command());
    EXPECT_EQ(steps[3].pause, 0);
}
