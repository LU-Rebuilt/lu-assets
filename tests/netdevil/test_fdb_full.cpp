#include <gtest/gtest.h>
#include "netdevil/database/fdb/fdb_reader.h"
#include "netdevil/database/fdb/fdb_writer.h"
#include "netdevil/database/fdb/lwo_data_cache.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sqlite3.h>
#include <vector>

using namespace lu::assets;

namespace {

// Builds a tiny FDB file by round-tripping through a SQLite database and the existing, already
// production-verified sqlite_to_fdb writer — rather than hand-encoding the FDB's multi-level
// pointer-indirection binary layout (table array -> column/row header pair -> row chain entry ->
// row values -> field data, each behind its own SeekPointer hop), which is exactly the kind of
// error-prone byte-offset bookkeeping this test suite's own history warns against (see the
// decal-threshold NIF bug in test_nif_texturing.cpp, found the same way this file's row-encoding
// bugs were: only by tracing the real reader byte-for-byte). Using the writer as the oracle means
// these tests exercise the same read path fdb_parse_full/LWODataCache use against real
// cdclient.fdb, without re-deriving the on-disk format by hand.
class TempFdb {
public:
    explicit TempFdb(const std::string& create_sql, const std::string& insert_sql) {
        auto unique = std::to_string(reinterpret_cast<uintptr_t>(this));
        sqlitePath_ = std::filesystem::temp_directory_path() / ("lu_test_" + unique + ".sqlite");
        fdbPath_ = std::filesystem::temp_directory_path() / ("lu_test_" + unique + ".fdb");

        sqlite3* db = nullptr;
        sqlite3_open(sqlitePath_.string().c_str(), &db);
        sqlite3_exec(db, create_sql.c_str(), nullptr, nullptr, nullptr);
        sqlite3_exec(db, insert_sql.c_str(), nullptr, nullptr, nullptr);
        sqlite3_close(db);

        sqlite_to_fdb(sqlitePath_.string(), fdbPath_.string());
    }

    ~TempFdb() {
        std::error_code ec;
        std::filesystem::remove(sqlitePath_, ec);
        std::filesystem::remove(fdbPath_, ec);
    }

    const std::filesystem::path& path() const { return fdbPath_; }

    std::vector<uint8_t> readBytes() const {
        std::ifstream f(fdbPath_, std::ios::binary | std::ios::ate);
        auto size = f.tellg();
        f.seekg(0);
        std::vector<uint8_t> data(static_cast<size_t>(size));
        f.read(reinterpret_cast<char*>(data.data()), size);
        return data;
    }

private:
    std::filesystem::path sqlitePath_;
    std::filesystem::path fdbPath_;
};

} // namespace

TEST(FdbFull, ParseFullHydratesRows) {
    TempFdb fdb(
        "CREATE TABLE TestTable (id INTEGER, name TEXT);",
        "INSERT INTO TestTable VALUES (1,'Alice'), (2,'Bob'), (3,'Carol');");

    auto data = fdb.readBytes();
    auto tables = fdb_parse_full(data);

    ASSERT_EQ(tables.size(), 1u);
    EXPECT_EQ(tables[0].name, "TestTable");
    ASSERT_EQ(tables[0].rows.size(), 3u);

    std::vector<int32_t> ids;
    std::vector<std::string> names;
    for (auto& row : tables[0].rows) {
        ids.push_back(std::get<int32_t>(row.fields[0]));
        names.push_back(std::get<std::string>(row.fields[1]));
    }
    std::sort(ids.begin(), ids.end());
    EXPECT_EQ(ids, (std::vector<int32_t>{1, 2, 3}));
    EXPECT_NE(std::find(names.begin(), names.end(), "Alice"), names.end());
    EXPECT_NE(std::find(names.begin(), names.end(), "Bob"), names.end());
    EXPECT_NE(std::find(names.begin(), names.end(), "Carol"), names.end());
}

TEST(FdbFull, ParseFullEmptyTableHasNoRows) {
    TempFdb fdb("CREATE TABLE EmptyTable (id INTEGER);", "");

    auto data = fdb.readBytes();
    auto tables = fdb_parse_full(data);

    ASSERT_EQ(tables.size(), 1u);
    EXPECT_TRUE(tables[0].rows.empty());
}

namespace {

FdbRow row(std::vector<FdbValue> fields) {
    FdbRow r;
    r.fields = std::move(fields);
    return r;
}

std::vector<FdbTable> sample_tables() {
    FdbTable t;
    t.name = "Things";
    t.columns = {{"name", FdbDataType::TEXT_4}, {"n", FdbDataType::INT32},  {"x", FdbDataType::REAL},
                 {"on", FdbDataType::BOOL},     {"big", FdbDataType::INT64}, {"note", FdbDataType::TEXT_8}};
    t.rows = {row({std::string("maelstrom"), -5, 1e-40f, true, int64_t{1} << 40, std::string("say \"hi\"")}),
              row({std::string("Caf\xe9"), 7, 0.1f, false, int64_t{-2}, std::monostate{}}),
              row({std::string("maelstrom"), 8, -2.5f, true, int64_t{3}, std::string()})};
    FdbTable empty;
    empty.name = "Empty";
    empty.columns = {{"id", FdbDataType::INT32}};
    return {t, empty};
}

std::string temp_path(const std::string& name) {
    return (std::filesystem::temp_directory_path() /
            (name + std::to_string(::testing::UnitTest::GetInstance()->random_seed()) + "_" +
             std::to_string(reinterpret_cast<uintptr_t>(&name)))).string();
}

} // namespace

// Values from an independent implementation that matches the bucket of every text-keyed
// and int64-keyed row in the shipped files from 0.185.20 on.
TEST(FdbWrite, HashIsTheClients) {
    EXPECT_EQ(fdb_hash(""), 0u);
    EXPECT_EQ(fdb_hash("a"), 0x115ea782u);
    EXPECT_EQ(fdb_hash("ab"), 0x516b8b44u);
    EXPECT_EQ(fdb_hash("abc"), 0xd2be198au);
    EXPECT_EQ(fdb_hash("abcd"), 0xdad8b8dbu);
    EXPECT_EQ(fdb_hash("Caf\xe9"), 0x60859e30u);
    EXPECT_EQ(fdb_hash("maelstrom"), 0xfb00def0u);
    EXPECT_EQ(fdb_key_hash(FdbValue{-5}), 0xfffffffbu);
    EXPECT_EQ(fdb_key_hash(FdbValue{int64_t{2}}), 0xe5b69dc0u);
    EXPECT_EQ(fdb_key_hash(FdbValue{}), 0u);
}

TEST(FdbWrite, TablesComeBackAndRowsAreWhereTheClientLooks) {
    auto bytes = fdb_write(sample_tables());
    auto back = fdb_parse_full(bytes);
    ASSERT_EQ(back.size(), 2u);
    EXPECT_EQ(back[0].bucket_count, 2u);   // two different keys
    EXPECT_EQ(back[1].bucket_count, 0u);
    EXPECT_EQ(back[0].columns[5].type, FdbDataType::TEXT_8);
    ASSERT_EQ(back[0].rows.size(), 3u);

    std::vector<std::vector<FdbValue>> mael;
    for (const auto& r : back[0].rows)
        if (r.fields[0] == FdbValue{std::string("maelstrom")}) mael.push_back(r.fields);
    ASSERT_EQ(mael.size(), 2u);            // rows with one key keep their order
    EXPECT_EQ(mael[0], sample_tables()[0].rows[0].fields);
    EXPECT_EQ(mael[1], sample_tables()[0].rows[2].fields);

    // The row in bucket b hashes to b.
    auto word = [&](size_t at) { uint32_t v; std::memcpy(&v, bytes.data() + at, 4); return v; };
    const uint32_t row_header = word(8 + 4), buckets = word(row_header + 4);
    for (uint32_t b = 0; b < 2; ++b) {
        for (uint32_t link = word(buckets + 4 * b); link != 0xffffffff; link = word(link + 4)) {
            const char* key = reinterpret_cast<const char*>(bytes.data()) + word(word(word(link) + 4) + 4);
            EXPECT_EQ(fdb_hash(key) % 2, b);
        }
    }
    EXPECT_EQ(fdb_write(back), bytes);
}

TEST(FdbWrite, LeftoverPaddingBytesSurviveUntilTheTextChanges) {
    auto tables = sample_tables();
    auto bytes = fdb_write(tables);
    const std::vector<uint8_t> cafe = {'C', 'a', 'f', 0xe9, 0, 0, 0, 0};
    auto at = std::search(bytes.begin(), bytes.end(), cafe.begin(), cafe.end());
    ASSERT_NE(at, bytes.end());
    at[5] = 'x';
    at[7] = 'z';
    auto back = fdb_parse_full(bytes);
    EXPECT_EQ(fdb_write(back), bytes);
    for (auto& r : back[0].rows)
        if (r.fields[1] == FdbValue{7}) r.fields[0] = std::string("Cafe5");
    auto edited = fdb_parse_full(fdb_write(back));
    size_t found = 0;
    for (const auto& r : edited[0].rows) found += r.fields[0] == FdbValue{std::string("Cafe5")};
    EXPECT_EQ(found, 1u);
}

TEST(FdbWrite, SqliteTripKeepsEveryValue) {
    const std::string db = temp_path("lu_fdb_trip") + ".sqlite";
    const auto bytes = fdb_write(sample_tables());
    fdb_to_sqlite_direct(bytes, db);
    fdb_to_sqlite_direct(bytes, db);   // replaces, does not add to it
    EXPECT_EQ(fdb_write(fdb_tables_from_sqlite(db)), bytes);
    std::filesystem::remove(db);
}

TEST(FdbWrite, KnowsTheOtherConvertersTypes) {
    TempFdb fdb("CREATE TABLE T (a INT32, b TEXT4, c TEXT_XML, d BLOB_NONE, e INT_BOOL, f INT64);", "");
    std::vector<FdbDataType> types;
    const auto tables = fdb_parse(fdb.readBytes());
    for (const auto& c : tables.at(0).columns) types.push_back(c.type);
    EXPECT_EQ(types, (std::vector<FdbDataType>{FdbDataType::INT32, FdbDataType::TEXT_4, FdbDataType::TEXT_8,
                                               FdbDataType::NOTHING, FdbDataType::BOOL, FdbDataType::INT64}));
}

TEST(FdbWrite, SqliteTextCanBeUtf8) {
    const std::string db = temp_path("lu_fdb_utf8") + ".sqlite";
    TempFdb fdb("CREATE TABLE T (id INTEGER, x TEXT);", "INSERT INTO T VALUES (1, CAST(x'646f65736e9274d8' AS TEXT));");
    fdb_to_sqlite_direct(fdb.readBytes(), db, true);
    const auto back = fdb_tables_from_sqlite(db);
    EXPECT_EQ(std::get<std::string>(back[0].rows[0].fields[1]), "doesn\xE2\x80\x99t\xC3\x98");
    std::filesystem::remove(db);
}

TEST(FdbWrite, RefusesWhatDoesNotFit) {
    auto t = sample_tables();
    t[0].rows[0].fields.pop_back();
    EXPECT_THROW(fdb_write(t), FdbError);
    t = sample_tables();
    t[0].rows[0].fields[1] = std::string("not a number");
    EXPECT_THROW(fdb_write(t), FdbError);
    t = sample_tables();
    t[0].rows[0].fields[0] = std::string("a\0b", 3);
    EXPECT_THROW(fdb_write(t), FdbError);

    EXPECT_THROW(TempFdb("CREATE TABLE T (id INTEGER);", "INSERT INTO T VALUES (3000000000);"), FdbError);
    EXPECT_THROW(TempFdb("CREATE TABLE T (id INTEGER, x INTEGER);", "INSERT INTO T VALUES (1, 'word');"), FdbError);
    EXPECT_THROW(TempFdb("CREATE TABLE T (id INTEGER, x BLOB);", ""), FdbError);
}

TEST(FdbFull, RejectsDamagedFiles) {
    const auto good = fdb_write(sample_tables());
    auto word = [&](size_t at) { uint32_t v; std::memcpy(&v, good.data() + at, 4); return v; };
    const uint32_t buckets = word(word(12) + 4);
    uint32_t link = word(buckets);
    if (link == 0xffffffff) link = word(buckets + 4);
    const uint32_t fields = word(word(link) + 4);
    auto with = [&](size_t at, uint32_t v) {
        auto d = good;
        std::memcpy(d.data() + at, &v, 4);
        return d;
    };
    EXPECT_NO_THROW(fdb_parse_full(good));
    EXPECT_THROW(fdb_parse_full(with(link + 4, link)), FdbError);              // loop
    EXPECT_THROW(fdb_parse_full(with(word(link), 5)), FdbError);               // row width
    EXPECT_THROW(fdb_parse_full(with(fields, 2)), FdbError);                   // no such type
    EXPECT_THROW(fdb_parse_full(with(fields, 1)), FdbError);                   // not the column's type
    EXPECT_THROW(fdb_parse_full(with(fields + 4, 0x7fffffff)), FdbError);      // pointer past the end
    EXPECT_THROW(fdb_parse_full(with(fields + 8 * 3 + 4, 2)), FdbError);       // bool of 2
    auto cut = good;
    cut.resize(cut.size() / 2);
    EXPECT_THROW(fdb_parse_full(cut), FdbError);
}

class LWODataCacheTest : public ::testing::Test {};

TEST_F(LWODataCacheTest, LoadFromBytesIndexesTableAndRowsById) {
    TempFdb fdb(
        "CREATE TABLE TestTable (id INTEGER, name TEXT);",
        "INSERT INTO TestTable VALUES (1,'Alice'), (2,'Bob');");

    LWODataCache cache;
    ASSERT_TRUE(cache.LoadFromBytes(fdb.readBytes()));
    EXPECT_TRUE(cache.IsLoaded());

    const FdbTable* table = cache.GetTable("TestTable");
    ASSERT_NE(table, nullptr);
    EXPECT_EQ(table->rows.size(), 2u);

    const FdbRow* row = cache.QueryTableRowById("TestTable", 2);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(std::get<std::string>(row->fields[1]), "Bob");

    EXPECT_EQ(cache.QueryTableRowById("TestTable", 999), nullptr);
    EXPECT_EQ(cache.QueryTableRowById("NoSuchTable", 1), nullptr);
}

TEST_F(LWODataCacheTest, QueryTableRowsByIdReturnsAllMatches) {
    // Two rows sharing the same id (e.g. ComponentsRegistry-style one-to-many).
    TempFdb fdb(
        "CREATE TABLE TestTable (id INTEGER, name TEXT);",
        "INSERT INTO TestTable VALUES (5,'First'), (5,'Second'), (6,'Other');");

    LWODataCache cache;
    ASSERT_TRUE(cache.LoadFromBytes(fdb.readBytes()));

    auto matches = cache.QueryTableRowsById("TestTable", 5);
    ASSERT_EQ(matches.size(), 2u);
    std::vector<std::string> names;
    for (auto* r : matches) names.push_back(std::get<std::string>(r->fields[1]));
    EXPECT_NE(std::find(names.begin(), names.end(), "First"), names.end());
    EXPECT_NE(std::find(names.begin(), names.end(), "Second"), names.end());

    EXPECT_EQ(cache.QueryTableRowsById("TestTable", 6).size(), 1u);
    EXPECT_TRUE(cache.QueryTableRowsById("TestTable", 999).empty());
}

TEST_F(LWODataCacheTest, FindTableIndexByNameAndGetTableByIndex) {
    TempFdb fdb("CREATE TABLE TestTable (id INTEGER, name TEXT);",
                "INSERT INTO TestTable VALUES (1,'Alice');");

    LWODataCache cache;
    ASSERT_TRUE(cache.LoadFromBytes(fdb.readBytes()));

    int32_t idx = cache.FindTableIndexByName("TestTable");
    EXPECT_GE(idx, 0);
    EXPECT_EQ(cache.GetTableByIndex(idx), cache.GetTable("TestTable"));

    EXPECT_EQ(cache.FindTableIndexByName("DoesNotExist"), -1);
    EXPECT_EQ(cache.GetTableByIndex(-1), nullptr);
    EXPECT_EQ(cache.GetTableByIndex(9999), nullptr);
}

TEST_F(LWODataCacheTest, LoadFdbFileReadsFromDisk) {
    TempFdb fdb("CREATE TABLE TestTable (id INTEGER, name TEXT);",
                "INSERT INTO TestTable VALUES (42,'OnDisk');");

    LWODataCache cache;
    ASSERT_TRUE(cache.LoadFdbFile(fdb.path()));
    EXPECT_TRUE(cache.IsLoaded());

    const FdbRow* row = cache.QueryTableRowById("TestTable", 42);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(std::get<std::string>(row->fields[1]), "OnDisk");
}

TEST_F(LWODataCacheTest, LoadFdbFileMissingFileFails) {
    LWODataCache cache;
    EXPECT_FALSE(cache.LoadFdbFile("/nonexistent/path/does-not-exist.fdb"));
    EXPECT_FALSE(cache.IsLoaded());
}

TEST_F(LWODataCacheTest, LoadFromBytesMalformedDataFails) {
    std::vector<uint8_t> garbage = {0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};
    LWODataCache cache;
    EXPECT_FALSE(cache.LoadFromBytes(garbage));
    EXPECT_FALSE(cache.IsLoaded());
}
