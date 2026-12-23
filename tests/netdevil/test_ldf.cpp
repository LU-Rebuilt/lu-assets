#include "netdevil/common/ldf/ldf_reader.h"
#include "netdevil/common/ldf/ldf_writer.h"
#include <gtest/gtest.h>

using namespace lu::assets;

// ── Text LDF parsing ─────────────────────────────────────────────────────────

TEST(LDF, ParseEmpty) {
    auto entries = ldf_parse("");
    EXPECT_TRUE(entries.empty());
}

TEST(LDF, ParseSingleWString) {
    auto entries = ldf_parse("name=0:TestValue");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].key, "name");
    EXPECT_EQ(entries[0].type, LdfType::WString);
    EXPECT_EQ(std::get<std::string>(entries[0].value), "TestValue");
}

TEST(LDF, ParseS32) {
    auto entries = ldf_parse("objectLOT=1:6326");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].type, LdfType::S32);
    EXPECT_EQ(std::get<int32_t>(entries[0].value), 6326);
}

TEST(LDF, ParseFloat) {
    auto entries = ldf_parse("modelScale=3:1.5");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].type, LdfType::Float);
    EXPECT_FLOAT_EQ(std::get<float>(entries[0].value), 1.5f);
}

TEST(LDF, ParseBool) {
    auto entries = ldf_parse("create_physics=7:1");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].type, LdfType::Bool);
    EXPECT_TRUE(std::get<bool>(entries[0].value));
}

TEST(LDF, ParseBoolFalse) {
    auto entries = ldf_parse("enabled=7:0");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_FALSE(std::get<bool>(entries[0].value));
}

TEST(LDF, ParseU32) {
    auto entries = ldf_parse("flags=5:42");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].type, LdfType::U32);
    EXPECT_EQ(std::get<uint32_t>(entries[0].value), 42u);
}

TEST(LDF, ParseMultipleEntries) {
    auto entries = ldf_parse("a=0:hello\nb=1:42\nc=7:1\n");
    ASSERT_EQ(entries.size(), 3u);
    EXPECT_EQ(entries[0].key, "a");
    EXPECT_EQ(entries[1].key, "b");
    EXPECT_EQ(entries[2].key, "c");
}

TEST(LDF, ParseEmptyValue) {
    auto entries = ldf_parse("CheckPrecondition=0:");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(std::get<std::string>(entries[0].value), "");
}

TEST(LDF, RoundTrip) {
    auto entries = ldf_parse("key=1:42");
    ASSERT_EQ(entries.size(), 1u);
    auto str = ldf_entry_to_string(entries[0]);
    EXPECT_EQ(str, "key=1:42");
}

TEST(LDF, ParseUnknownType) {
    auto entries = ldf_parse("weird=99:data");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].type, LdfType::Unknown);
}

// ── Binary LDF parsing ──────────────────────────────────────────────────────

TEST(LDF, BinaryParseEmpty) {
    uint8_t data[] = {0, 0, 0, 0};
    BinaryReader r(std::span<const uint8_t>(data, sizeof(data)));
    auto config = ldf_parse_binary(r);
    EXPECT_TRUE(config.empty());
}

TEST(LDF, BinaryParseSingleEntry) {
    std::vector<uint8_t> data;
    // count = 1
    data.push_back(1); data.push_back(0); data.push_back(0); data.push_back(0);
    // key "hi": len=2, UTF-16LE
    data.push_back(2);
    data.push_back('h'); data.push_back(0);
    data.push_back('i'); data.push_back(0);
    // value "ok": len=2
    data.push_back(2);
    data.push_back('o'); data.push_back(0);
    data.push_back('k'); data.push_back(0);

    BinaryReader r(std::span<const uint8_t>(data.data(), data.size()));
    auto config = ldf_parse_binary(r);
    ASSERT_EQ(config.size(), 1u);
    EXPECT_EQ(config[0].first, "hi");
    EXPECT_EQ(config[0].second, "ok");
}

// ── ldf_parse_name_value: the client's LwoNameValue::FromString rules ──────────

TEST(LDF, NameValueSplitsAtCommaAndNewlineKeepingCR) {
    auto e = ldf_parse_name_value("a=1:5,b=0:x\r\nc=7:1");
    ASSERT_EQ(e.size(), 3u);
    EXPECT_EQ(e[0].key, "a");
    EXPECT_EQ(std::get<int32_t>(e[0].value), 5);
    EXPECT_EQ(e[1].raw_value, "x\r");
    EXPECT_EQ(e[2].type, LdfType::Bool);
}

TEST(LDF, NameValueTypeIsWtoiOfThePrefix) {
    auto e = ldf_parse_name_value("a=o:text,b= 1x:7,c=6:z");
    ASSERT_EQ(e.size(), 3u);
    EXPECT_EQ(e[0].type, LdfType::WString);   // _wtoi("o") == 0
    EXPECT_EQ(e[0].raw_value, "text");
    EXPECT_EQ(e[1].type, LdfType::S32);       // _wtoi(" 1x") == 1
    EXPECT_EQ(e[2].type, LdfType::Unknown);
    EXPECT_EQ(e[2].type_id, 6);
    EXPECT_EQ(ldf_write_text({e[2]}), "c=6:z\n");
}

TEST(LDF, NameValueNoColonHasNoTypeAndNoValue) {
    auto e = ldf_parse_name_value("a=plain,noequals,b=");
    ASSERT_EQ(e.size(), 2u);
    EXPECT_EQ(e[0].type_id, -1);
    EXPECT_EQ(std::get<std::string>(e[0].value), "");
    EXPECT_EQ(ldf_entry_to_string(e[0]), "a=plain");  // the text is kept for writing
    EXPECT_EQ(e[1].key, "b");
}

TEST(LDF, NameValueStopsAtNul) {
    auto e = ldf_parse_name_value(std::string_view("a=0:x\0b=0:y", 11));
    ASSERT_EQ(e.size(), 1u);
}

// ── Edits must not be dropped ────────────────────────────────────────────────

#include "netdevil/common/ldf/ldf_json.h"

TEST(LDF, ValueTextIsTheRawTextWhileBothAgree) {
    auto e = ldf_parse_name_value("a=3:1.50")[0];
    EXPECT_EQ(ldf_value_text(e), "1.50");  // original spelling kept
    e.raw_value = "2";
    e.value = ldf_parse_value(e.type, e.raw_value);
    EXPECT_EQ(ldf_write_text({e}), "a=3:2\n");
}

TEST(LDF, EditingOnlyOneOfValueAndRawValueThrows) {
    auto e = ldf_parse_name_value("a=1:5")[0];
    e.value = int32_t(6);  // raw_value still "5": used to be written as 5
    EXPECT_THROW(ldf_write_text({e}), std::invalid_argument);
    auto f = ldf_parse_name_value("a=1:5")[0];
    f.raw_value = "6";     // value still 5
    EXPECT_THROW(ldf_write_text({f}), std::invalid_argument);
}

TEST(LDF, JsonKeepsAValueWithACarriageReturn) {
    // The client keeps a '\r' in the value; the JSON loader used to re-parse the entry
    // with the line parser, which strips it, leaving value and raw_value apart.
    auto e = ldf_parse_name_value("a=0:x\r")[0];
    nlohmann::json j = e;
    auto back = j.get<LdfEntry>();
    EXPECT_EQ(back.raw_value, "x\r");
    EXPECT_EQ(std::get<std::string>(back.value), "x\r");
    EXPECT_EQ(ldf_write_text({back}), "a=0:x\r\n");
}

TEST(LDF, JsonTypeAndTypeIdMustAgree) {
    nlohmann::json j = ldf_parse_name_value("a=1:5")[0];
    EXPECT_NO_THROW(j.get<LdfEntry>());
    j["type_id"] = 3;
    EXPECT_THROW(j.get<LdfEntry>(), std::invalid_argument);
    j["type"] = 3;
    EXPECT_EQ(j.get<LdfEntry>().type, LdfType::Float);
}

TEST(LDF, ClientBoolTakesOnlyZeroAndOne) {
    EXPECT_EQ(std::get<bool>(ldf_parse_value(LdfType::Bool, "1")), true);
    EXPECT_EQ(std::get<bool>(ldf_parse_value(LdfType::Bool, "0")), false);
    EXPECT_EQ(std::get<bool>(ldf_parse_value(LdfType::Bool, "96")), false);
}

TEST(LDF, WriterRefusesWhatWouldSplit) {
    LdfEntry e;
    e.key = "k";
    e.type = LdfType::WString;
    e.type_id = 0;
    e.raw_value = "a\nb";
    e.value = std::string("a\nb");
    EXPECT_THROW(ldf_write_text({e}), std::invalid_argument);
    // boot.cfg lines end in a comma, which ldf_parse keeps.
    EXPECT_EQ(ldf_write_text(ldf_parse("SERVERNAME=0:Test,\n")), "SERVERNAME=0:Test,\n");
}

TEST(LDF, EntryToStringKeepsTypeAndDigits) {
    auto e = ldf_parse_name_value("a=3:0.0000001\nb=6:x\nc=1:5\nd=3:\ne=");
    EXPECT_EQ(ldf_entry_to_string(e[0]), "a=3:0.0000001");
    EXPECT_EQ(ldf_entry_to_string(e[1]), "b=6:x");
    EXPECT_EQ(ldf_entry_to_string(e[3]), "d=3:");
    EXPECT_EQ(ldf_entry_to_string(e[4]), "e=");
    e[2].value = int32_t{7};
    EXPECT_EQ(ldf_entry_to_string(e[2]), "c=1:7");
}
