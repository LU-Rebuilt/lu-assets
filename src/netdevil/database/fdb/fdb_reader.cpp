#include "netdevil/database/fdb/fdb_reader.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <sqlite3.h>

namespace lu::assets {

namespace {

constexpr uint32_t kNone = 0xffffffff;   // an empty bucket, or the end of a row chain

class Reader {
public:
    explicit Reader(std::span<const uint8_t> data) : data_(data) {}

    uint32_t u32(size_t pos) const {
        need(pos, 4);
        uint32_t v;
        std::memcpy(&v, data_.data() + pos, 4);
        return v;
    }

    int64_t i64(size_t pos) const {
        need(pos, 8);
        int64_t v;
        std::memcpy(&v, data_.data() + pos, 8);
        return v;
    }

    // The NUL-terminated text at `pos`; its padding to 4 bytes is appended to `padding`.
    std::string text(size_t pos, std::string* padding = nullptr) const {
        need(pos, 1);
        const char* p = reinterpret_cast<const char*>(data_.data()) + pos;
        const void* end = std::memchr(p, 0, data_.size() - pos);
        if (!end) throw FdbError("FDB: text at " + std::to_string(pos) + " has no end");
        const size_t len = static_cast<size_t>(static_cast<const char*>(end) - p);
        if (padding) {
            const size_t pad = (4 - (len + 1) % 4) % 4;
            if (data_.size() - pos - len - 1 >= pad) padding->append(p + len + 1, pad);
        }
        return {p, len};
    }

    // `count` items of `size` bytes at `pos` lie inside the file.
    void need(size_t pos, size_t size, size_t count = 1) const {
        if (pos > data_.size() || (data_.size() - pos) / size < count) {
            throw FdbError("FDB: offset " + std::to_string(pos) + " needs " + std::to_string(size) + " x " +
                           std::to_string(count) + " bytes, past the end of the " + std::to_string(data_.size()) +
                           "-byte file");
        }
    }

    size_t size() const { return data_.size(); }

private:
    std::span<const uint8_t> data_;
};

FdbValue read_field(const Reader& r, size_t pos, std::string& padding) {
    const uint32_t type = r.u32(pos), v = r.u32(pos + 4);
    switch (static_cast<FdbDataType>(type)) {
        case FdbDataType::NOTHING:
            return std::monostate{};
        case FdbDataType::INT32:
            return static_cast<int32_t>(v);
        case FdbDataType::REAL: {
            float f;
            std::memcpy(&f, &v, 4);
            return f;
        }
        case FdbDataType::TEXT_4:
        case FdbDataType::TEXT_8:
            return r.text(v, &padding);
        case FdbDataType::BOOL:
            if (v > 1) throw FdbError("bool value " + std::to_string(v));
            return v != 0;
        case FdbDataType::INT64:
            return r.i64(v);
        default:
            throw FdbError("field type " + std::to_string(type));
    }
}

void read_rows(const Reader& r, size_t row_header, FdbTable& table) {
    const uint32_t bucket_count = r.u32(row_header), buckets = r.u32(row_header + 4);
    if (bucket_count) r.need(buckets, 4, bucket_count);
    table.bucket_count = bucket_count;

    // Every row takes at least 16 bytes, so more rows than that means a loop.
    size_t limit = r.size() / 16;
    for (uint32_t b = 0; b < bucket_count; ++b) {
        for (uint32_t link = r.u32(buckets + 4 * size_t(b)); link != kNone; link = r.u32(size_t(link) + 4)) {
            if (limit-- == 0) throw FdbError("a row chain loops");
            const uint32_t info = r.u32(link);
            const uint32_t count = r.u32(info), fields = r.u32(size_t(info) + 4);
            if (count != table.columns.size()) {
                throw FdbError("a row has " + std::to_string(count) + " fields for " +
                               std::to_string(table.columns.size()) + " columns");
            }
            FdbRow row;
            row.fields.reserve(count);
            for (uint32_t c = 0; c < count; ++c) {
                const size_t pos = fields + 8 * size_t(c);
                const uint32_t type = r.u32(pos);
                if (type != 0 && type != static_cast<uint32_t>(table.columns[c].type)) {
                    throw FdbError("column " + table.columns[c].name + " holds a value of type " +
                                   std::to_string(type));
                }
                row.fields.push_back(read_field(r, pos, row.text_padding));
            }
            table.rows.push_back(std::move(row));
        }
    }
}

std::vector<FdbTable> parse(std::span<const uint8_t> data, bool with_rows) {
    Reader r(data);
    const uint32_t table_count = r.u32(0), headers = r.u32(4);
    r.need(headers, 8, table_count);

    std::vector<FdbTable> tables;
    tables.reserve(table_count);
    for (uint32_t t = 0; t < table_count; ++t) {
        const size_t schema = r.u32(headers + 8 * size_t(t));
        const uint32_t column_count = r.u32(schema), columns = r.u32(schema + 8);
        FdbTable table;
        table.name = r.text(r.u32(schema + 4), &table.name_padding);
        try {
            r.need(columns, 8, column_count);
            table.columns.reserve(column_count);
            for (uint32_t c = 0; c < column_count; ++c) {
                const size_t pos = columns + 8 * size_t(c);
                const uint32_t type = r.u32(pos);
                if (type > 8 || type == 2 || type == 7) throw FdbError("column type " + std::to_string(type));
                table.columns.push_back({r.text(r.u32(pos + 4), &table.name_padding), static_cast<FdbDataType>(type)});
            }
            if (with_rows) read_rows(r, r.u32(headers + 8 * size_t(t) + 4), table);
        } catch (const FdbError& e) {
            throw FdbError("FDB: table " + table.name + ": " + e.what());
        }
        tables.push_back(std::move(table));
    }
    return tables;
}

const char* sqlite_type_name(FdbDataType type) {
    switch (type) {
        case FdbDataType::INT32:    return "int32";
        case FdbDataType::REAL:     return "real";
        case FdbDataType::TEXT_4:   return "text_4";
        case FdbDataType::BOOL:     return "int_bool";
        case FdbDataType::INT64:    return "int64";
        case FdbDataType::TEXT_8:   return "text_8";
        default:                    return "none";
    }
}

std::string sql_name(const std::string& name) {
    std::string out = "\"";
    for (char c : name) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

struct CloseDb { void operator()(sqlite3* db) const { sqlite3_close(db); } };
struct CloseStmt { void operator()(sqlite3_stmt* s) const { sqlite3_finalize(s); } };

void check(sqlite3* db, int rc, const std::string& what) {
    if (rc != SQLITE_OK && rc != SQLITE_DONE) throw FdbError("FDB to SQLite: " + what + ": " + sqlite3_errmsg(db));
}

void exec(sqlite3* db, const std::string& sql) {
    check(db, sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr), sql);
}

std::string utf8_from_1252(const std::string& text) {
    static constexpr uint16_t high[32] = {  // 0x80-0x9F; the five unused codes stay as they are
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        const unsigned u = c >= 0x80 && c < 0xA0 ? high[c - 0x80] : c;
        if (u < 0x80) {
            out += static_cast<char>(u);
        } else if (u < 0x800) {
            out += static_cast<char>(0xC0 | (u >> 6));
            out += static_cast<char>(0x80 | (u & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (u >> 12));
            out += static_cast<char>(0x80 | ((u >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (u & 0x3F));
        }
    }
    return out;
}

int bind(sqlite3_stmt* st, int i, const FdbValue& value, bool utf8_text) {
    struct Visitor {
        sqlite3_stmt* st;
        int i;
        bool utf8_text;
        int operator()(std::monostate) const { return sqlite3_bind_null(st, i); }
        int operator()(int32_t v) const { return sqlite3_bind_int(st, i, v); }
        int operator()(float v) const {
            // SQLite stores NaN as NULL, which would lose it.
            if (std::isnan(v)) throw FdbError("FDB to SQLite: SQLite cannot store NaN");
            return sqlite3_bind_double(st, i, v);
        }
        int operator()(const std::string& v) const {
            if (utf8_text) {
                const std::string text = utf8_from_1252(v);
                return sqlite3_bind_text(st, i, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT);
            }
            return sqlite3_bind_text(st, i, v.data(), static_cast<int>(v.size()), SQLITE_STATIC);
        }
        int operator()(bool v) const { return sqlite3_bind_int(st, i, v ? 1 : 0); }
        int operator()(int64_t v) const { return sqlite3_bind_int64(st, i, v); }
    };
    return std::visit(Visitor{st, i, utf8_text}, value);
}

} // namespace

std::vector<FdbTable> fdb_parse(std::span<const uint8_t> data) { return parse(data, false); }

std::vector<FdbTable> fdb_parse_full(std::span<const uint8_t> data) { return parse(data, true); }

void fdb_to_sqlite_direct(std::span<const uint8_t> data, const std::string& output_path, bool utf8_text) {
    const std::vector<FdbTable> tables = fdb_parse_full(data);

    // Adding to an old database would double every row.
    if (std::filesystem::exists(output_path)) std::filesystem::remove(output_path);
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open(output_path.c_str(), &raw);
    std::unique_ptr<sqlite3, CloseDb> db(raw);
    check(raw, rc, "cannot open " + output_path);

    exec(raw, "BEGIN TRANSACTION;");
    for (const FdbTable& table : tables) {
        std::string create = "CREATE TABLE " + sql_name(table.name) + " (";
        std::string insert = "INSERT INTO " + sql_name(table.name) + " VALUES (";
        for (size_t c = 0; c < table.columns.size(); ++c) {
            create += (c ? ", " : "") + sql_name(table.columns[c].name) + " " + sqlite_type_name(table.columns[c].type);
            insert += c ? ", ?" : "?";
        }
        exec(raw, create + ");");

        sqlite3_stmt* raw_st = nullptr;
        check(raw, sqlite3_prepare_v2(raw, (insert + ");").c_str(), -1, &raw_st, nullptr), insert);
        std::unique_ptr<sqlite3_stmt, CloseStmt> st(raw_st);
        for (const FdbRow& row : table.rows) {
            for (size_t c = 0; c < row.fields.size(); ++c) {
                check(raw, bind(raw_st, static_cast<int>(c + 1), row.fields[c], utf8_text), table.name);
            }
            check(raw, sqlite3_step(raw_st), table.name);
            check(raw, sqlite3_reset(raw_st), table.name);
        }
    }

    // Primary key indexes — create unique indexes on PK columns for fast lookups
    static const char* pk_indexes[] = {
        "CREATE INDEX IF NOT EXISTS idx_Objects_id ON Objects(id)",
        "CREATE INDEX IF NOT EXISTS idx_ComponentsRegistry_id ON ComponentsRegistry(id)",
        "CREATE INDEX IF NOT EXISTS idx_Missions_id ON Missions(id)",
        "CREATE INDEX IF NOT EXISTS idx_MissionTasks_uid ON MissionTasks(uid)",
        "CREATE INDEX IF NOT EXISTS idx_SkillBehavior_skillID ON SkillBehavior(skillID)",
        "CREATE INDEX IF NOT EXISTS idx_BehaviorTemplate_behaviorID ON BehaviorTemplate(behaviorID)",
        "CREATE INDEX IF NOT EXISTS idx_BehaviorParameter_behaviorID ON BehaviorParameter(behaviorID)",
        "CREATE INDEX IF NOT EXISTS idx_ItemComponent_id ON ItemComponent(id)",
        "CREATE INDEX IF NOT EXISTS idx_RenderComponent_id ON RenderComponent(id)",
        "CREATE INDEX IF NOT EXISTS idx_DestructibleComponent_id ON DestructibleComponent(id)",
        "CREATE INDEX IF NOT EXISTS idx_PhysicsComponent_id ON PhysicsComponent(id)",
        "CREATE INDEX IF NOT EXISTS idx_LootTable_id ON LootTable(id)",
        "CREATE INDEX IF NOT EXISTS idx_LootMatrix_id ON LootMatrix(id)",
        "CREATE INDEX IF NOT EXISTS idx_LootTableIndex_LootTableIndex ON LootTableIndex(LootTableIndex)",
        "CREATE INDEX IF NOT EXISTS idx_LootMatrixIndex_LootMatrixIndex ON LootMatrixIndex(LootMatrixIndex)",
        "CREATE INDEX IF NOT EXISTS idx_RarityTableIndex_RarityTableIndex ON RarityTableIndex(RarityTableIndex)",
        "CREATE INDEX IF NOT EXISTS idx_ZoneTable_zoneID ON ZoneTable(zoneID)",
        "CREATE INDEX IF NOT EXISTS idx_Activities_ActivityID ON Activities(ActivityID)",
        "CREATE INDEX IF NOT EXISTS idx_AnimationIndex_animationGroupID ON AnimationIndex(animationGroupID)",
        "CREATE INDEX IF NOT EXISTS idx_CurrencyIndex_CurrencyIndex ON CurrencyIndex(CurrencyIndex)",
        "CREATE INDEX IF NOT EXISTS idx_Emotes_id ON Emotes(id)",
        "CREATE INDEX IF NOT EXISTS idx_ScriptComponent_id ON ScriptComponent(id)",
        "CREATE INDEX IF NOT EXISTS idx_ObjectSkills_objectTemplate ON ObjectSkills(objectTemplate)",
        "CREATE INDEX IF NOT EXISTS idx_VendorComponent_id ON VendorComponent(id)",
        nullptr
    };
    // An older client may not have every table.
    auto has_table = [&](const std::string& sql) {
        const size_t on = sql.find(" ON ") + 4;
        const std::string name = sql.substr(on, sql.find('(', on) - on);
        for (const FdbTable& t : tables)
            if (t.name == name) return true;
        return false;
    };
    for (const char** sql = pk_indexes; *sql; ++sql) {
        if (has_table(*sql)) exec(raw, *sql);
    }
    // ComponentsRegistry is the most queried table: index component_type too.
    const char* registry = "CREATE INDEX IF NOT EXISTS idx_ComponentsRegistry_type ON ComponentsRegistry(component_type)";
    if (has_table(registry)) exec(raw, registry);
    exec(raw, "COMMIT;");
}

} // namespace lu::assets
