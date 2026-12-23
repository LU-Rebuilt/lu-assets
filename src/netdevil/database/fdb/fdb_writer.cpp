#include "netdevil/database/fdb/fdb_writer.h"

#include <sqlite3.h>

#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <set>

namespace lu::assets {

namespace {

constexpr uint32_t kNone = 0xffffffff;

class Buffer {
public:
    uint32_t pos() const {
        if (out.size() >= kNone) throw FdbError("FDB write: the file would pass 4 GiB");
        return static_cast<uint32_t>(out.size());
    }
    void u32(uint32_t v) {
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        out.insert(out.end(), p, p + 4);
    }
    void set(size_t at, uint32_t v) { std::memcpy(out.data() + at, &v, 4); }
    // A text, its NUL and its padding (3 bytes at most, taken from `padding`).
    void text(const std::string& s, const char* padding = nullptr) {
        if (s.find('\0') != std::string::npos) throw FdbError("FDB write: a text contains a NUL byte");
        out.insert(out.end(), s.begin(), s.end());
        out.push_back(0);
        for (size_t pad = pad_of(s); pad; --pad) out.push_back(padding ? static_cast<uint8_t>(*padding++) : 0);
    }
    static size_t pad_of(const std::string& s) { return (4 - (s.size() + 1) % 4) % 4; }

    std::vector<uint8_t> out;
};

bool fits(const FdbValue& v, FdbDataType type) {
    if (std::holds_alternative<std::monostate>(v)) return true;
    switch (type) {
        case FdbDataType::INT32:  return std::holds_alternative<int32_t>(v);
        case FdbDataType::REAL:   return std::holds_alternative<float>(v);
        case FdbDataType::TEXT_4:
        case FdbDataType::TEXT_8: return std::holds_alternative<std::string>(v);
        case FdbDataType::BOOL:   return std::holds_alternative<bool>(v);
        case FdbDataType::INT64:  return std::holds_alternative<int64_t>(v);
        default:                  return false;
    }
}

void write_row(Buffer& b, const FdbTable& table, const FdbRow& row) {
    // Row info, then the fields, then what the fields point at.
    b.u32(static_cast<uint32_t>(row.fields.size()));
    b.u32(b.pos() + 4);
    const size_t fields = b.out.size();
    size_t padding_size = 0;
    for (size_t c = 0; c < row.fields.size(); ++c) {
        const FdbValue& v = row.fields[c];
        const bool null = std::holds_alternative<std::monostate>(v);
        b.u32(null ? 0 : static_cast<uint32_t>(table.columns[c].type));
        uint32_t word = 0;   // texts and int64s get their offsets below
        if (const auto* i = std::get_if<int32_t>(&v)) word = static_cast<uint32_t>(*i);
        else if (const auto* f = std::get_if<float>(&v)) std::memcpy(&word, f, 4);
        else if (const auto* t = std::get_if<bool>(&v)) word = *t ? 1 : 0;
        else if (const auto* s = std::get_if<std::string>(&v)) padding_size += Buffer::pad_of(*s);
        b.u32(word);
    }
    // The file may end inside the last text's padding, so a short one is no match either.
    const char* padding = row.text_padding.size() == padding_size ? row.text_padding.data() : nullptr;
    for (size_t c = 0; c < row.fields.size(); ++c) {
        const size_t slot = fields + 8 * c + 4;
        if (const auto* s = std::get_if<std::string>(&row.fields[c])) {
            b.set(slot, b.pos());
            b.text(*s, padding);
            if (padding) padding += Buffer::pad_of(*s);
        } else if (const auto* i = std::get_if<int64_t>(&row.fields[c])) {
            b.set(slot, b.pos());
            const auto* p = reinterpret_cast<const uint8_t*>(i);
            b.out.insert(b.out.end(), p, p + 8);
        }
    }
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The names fdb_to_sqlite_direct writes, those of another converter in use (INT32, TEXT4,
// TEXT_XML, BLOB_NONE; checked against 1.10.64's own types), and common SQL ones.
FdbDataType fdb_type(const std::string& declared, const std::string& where) {
    std::string t = lower(declared);
    t = t.substr(0, t.find('('));   // VARCHAR(255)
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t == "int32" || t == "integer" || t == "int") return FdbDataType::INT32;
    if (t == "real" || t == "float" || t == "double") return FdbDataType::REAL;
    if (t == "text_4" || t == "text4" || t == "text" || t == "varchar") return FdbDataType::TEXT_4;
    if (t == "text_8" || t == "text_xml") return FdbDataType::TEXT_8;
    if (t == "int_bool" || t == "boolean" || t == "bool") return FdbDataType::BOOL;
    if (t == "int64" || t == "bigint") return FdbDataType::INT64;
    if (t == "none" || t == "blob_none") return FdbDataType::NOTHING;
    throw FdbError("SQLite to FDB: " + where + " has type \"" + declared + "\", which FDB has no match for");
}

struct CloseDb { void operator()(sqlite3* db) const { sqlite3_close(db); } };
struct CloseStmt { void operator()(sqlite3_stmt* s) const { sqlite3_finalize(s); } };
using Stmt = std::unique_ptr<sqlite3_stmt, CloseStmt>;

Stmt prepare(sqlite3* db, const std::string& sql) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &raw, nullptr) != SQLITE_OK) {
        throw FdbError("SQLite to FDB: " + sql + ": " + sqlite3_errmsg(db));
    }
    return Stmt(raw);
}

// True while there is a row; a database error is not taken for the end.
bool step(sqlite3* db, const Stmt& st) {
    const int rc = sqlite3_step(st.get());
    if (rc == SQLITE_ROW) return true;
    if (rc != SQLITE_DONE) throw FdbError(std::string("SQLite to FDB: ") + sqlite3_errmsg(db));
    return false;
}

std::string column_text(const Stmt& st, int c) {
    const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(st.get(), c));
    return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(st.get(), c))) : std::string();
}

std::string sql_name(const std::string& name) {
    std::string out = "\"";
    for (char c : name) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

FdbValue column_value(const Stmt& st, int c, FdbDataType type, const std::string& where) {
    const int have = sqlite3_column_type(st.get(), c);
    if (have == SQLITE_NULL) return std::monostate{};
    auto bad = [&](const std::string& what) {
        return FdbError("SQLite to FDB: " + where + ": " + what + " (" + column_text(st, c) + ")");
    };
    switch (type) {
        case FdbDataType::INT32: {
            if (have != SQLITE_INTEGER) throw bad("not an integer");
            const int64_t v = sqlite3_column_int64(st.get(), c);
            if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max()) {
                throw bad("does not fit 32 bits");
            }
            return static_cast<int32_t>(v);
        }
        case FdbDataType::BOOL: {
            const int64_t v = sqlite3_column_int64(st.get(), c);
            if (have != SQLITE_INTEGER || (v != 0 && v != 1)) throw bad("not 0 or 1");
            return v == 1;
        }
        case FdbDataType::INT64:
            if (have != SQLITE_INTEGER) throw bad("not an integer");
            return static_cast<int64_t>(sqlite3_column_int64(st.get(), c));
        case FdbDataType::REAL:
            if (have != SQLITE_FLOAT && have != SQLITE_INTEGER) throw bad("not a number");
            return static_cast<float>(sqlite3_column_double(st.get(), c));
        case FdbDataType::TEXT_4:
        case FdbDataType::TEXT_8:
            if (have == SQLITE_BLOB) throw bad("a blob in a text column");
            return column_text(st, c);
        default:
            throw bad("a value in a column of type none");
    }
}

} // namespace

uint32_t fdb_hash(std::string_view s) {
    if (s.empty()) return 0;
    const auto* p = reinterpret_cast<const uint8_t*>(s.data());
    auto u16 = [](const uint8_t* q) { return static_cast<uint32_t>(q[0]) | static_cast<uint32_t>(q[1]) << 8; };
    auto s8 = [](uint8_t c) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(c))); };
    uint32_t h = static_cast<uint32_t>(s.size());
    for (size_t n = s.size() / 4; n; --n, p += 4) {
        h += u16(p);
        h = (h << 16) ^ (u16(p + 2) << 11) ^ h;
        h += h >> 11;
    }
    switch (s.size() % 4) {
        case 3:
            h += u16(p);
            h ^= h << 16;
            h ^= s8(p[2]) << 18;
            h += h >> 11;
            break;
        case 2:
            h += u16(p);
            h ^= h << 11;
            h += h >> 17;
            break;
        case 1:
            h += s8(p[0]);
            h ^= h << 10;
            h += h >> 1;
            break;
    }
    h ^= h << 3;
    h += h >> 5;
    h ^= h << 4;
    h += h >> 17;
    h ^= h << 25;
    h += h >> 6;
    return h;
}

uint32_t fdb_key_hash(const FdbValue& key) {
    if (const auto* i = std::get_if<int32_t>(&key)) return static_cast<uint32_t>(*i);
    if (const auto* b = std::get_if<bool>(&key)) return *b ? 1 : 0;
    if (const auto* s = std::get_if<std::string>(&key)) return fdb_hash(*s);
    if (const auto* l = std::get_if<int64_t>(&key)) return fdb_hash({reinterpret_cast<const char*>(l), 8});
    if (const auto* f = std::get_if<float>(&key)) {
        uint32_t bits;
        std::memcpy(&bits, f, 4);
        return bits;
    }
    return 0;
}

uint32_t fdb_bucket_count(const std::vector<FdbRow>& rows) {
    std::set<FdbValue> keys;
    for (const FdbRow& row : rows) keys.insert(row.fields.empty() ? FdbValue{} : row.fields[0]);
    if (keys.empty()) return 0;
    uint32_t n = 1;
    while (n < keys.size()) n *= 2;
    return n;
}

std::vector<uint8_t> fdb_write(const std::vector<FdbTable>& tables) {
    Buffer b;
    b.u32(static_cast<uint32_t>(tables.size()));
    b.u32(8);
    b.out.resize(8 + 8 * tables.size());

    for (size_t t = 0; t < tables.size(); ++t) {
        const FdbTable& table = tables[t];
        const size_t ncols = table.columns.size();

        // Schema: count, name, columns; then the columns; then the names.
        b.set(8 + 8 * t, b.pos());
        const size_t schema = b.out.size();
        b.u32(static_cast<uint32_t>(ncols));
        b.u32(0);
        b.u32(b.pos() + 4);
        for (const FdbColumn& c : table.columns) {
            b.u32(static_cast<uint32_t>(c.type));
            b.u32(0);
        }
        size_t padding_size = Buffer::pad_of(table.name);
        for (const FdbColumn& c : table.columns) padding_size += Buffer::pad_of(c.name);
        const char* padding = table.name_padding.size() == padding_size ? table.name_padding.data() : nullptr;
        b.set(schema + 4, b.pos());
        b.text(table.name, padding);
        if (padding) padding += Buffer::pad_of(table.name);
        for (size_t c = 0; c < ncols; ++c) {
            b.set(schema + 12 + 8 * c + 4, b.pos());
            b.text(table.columns[c].name, padding);
            if (padding) padding += Buffer::pad_of(table.columns[c].name);
        }

        for (const FdbRow& row : table.rows) {
            if (row.fields.size() != ncols) {
                throw FdbError("FDB write: table " + table.name + " has a row of " +
                               std::to_string(row.fields.size()) + " fields for " + std::to_string(ncols) + " columns");
            }
            for (size_t c = 0; c < ncols; ++c) {
                if (!fits(row.fields[c], table.columns[c].type)) {
                    throw FdbError("FDB write: table " + table.name + ", column " + table.columns[c].name +
                                   ": a value does not have the column's type");
                }
            }
        }
        uint32_t bucket_count = table.bucket_count.value_or(0);
        if (!table.bucket_count || (bucket_count == 0 && !table.rows.empty())) bucket_count = fdb_bucket_count(table.rows);

        b.set(8 + 8 * t + 4, b.pos());
        b.u32(bucket_count);
        b.u32(b.pos() + 4);
        const size_t buckets = b.out.size();
        for (uint32_t i = 0; i < bucket_count; ++i) b.u32(kNone);

        std::vector<std::vector<uint32_t>> chains(bucket_count);
        for (size_t i = 0; i < table.rows.size(); ++i) {
            const auto& f = table.rows[i].fields;
            chains[(f.empty() ? 0 : fdb_key_hash(f[0])) % bucket_count].push_back(static_cast<uint32_t>(i));
        }
        for (uint32_t i = 0; i < bucket_count; ++i) {
            size_t slot = buckets + 4 * size_t(i);
            for (uint32_t row : chains[i]) {
                b.set(slot, b.pos());
                b.u32(b.pos() + 8);          // the row info, right after this link
                slot = b.out.size();
                b.u32(kNone);                // the next row's link
                write_row(b, table, table.rows[row]);
            }
        }
    }
    return std::move(b.out);
}

std::vector<FdbTable> fdb_tables_from_sqlite(const std::string& sqlite_path) {
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open_v2(sqlite_path.c_str(), &raw, SQLITE_OPEN_READONLY, nullptr);
    std::unique_ptr<sqlite3, CloseDb> db(raw);
    if (rc != SQLITE_OK) throw FdbError("SQLite to FDB: cannot open " + sqlite_path + ": " + sqlite3_errmsg(raw));

    std::vector<FdbTable> tables;
    auto names = prepare(raw, "SELECT name FROM sqlite_master WHERE type='table' "
                              "AND name NOT LIKE 'sqlite\\_%' ESCAPE '\\' ORDER BY rowid");
    while (step(raw, names)) {
        FdbTable table;
        table.name = column_text(names, 0);
        auto info = prepare(raw, "PRAGMA table_info(" + sql_name(table.name) + ")");
        while (step(raw, info)) {
            const std::string column = column_text(info, 1);
            table.columns.push_back({column, fdb_type(column_text(info, 2), table.name + "." + column)});
        }
        auto rows = prepare(raw, "SELECT * FROM " + sql_name(table.name));
        while (step(raw, rows)) {
            FdbRow row;
            for (size_t c = 0; c < table.columns.size(); ++c) {
                row.fields.push_back(column_value(rows, static_cast<int>(c), table.columns[c].type,
                                                  table.name + "." + table.columns[c].name));
            }
            table.rows.push_back(std::move(row));
        }
        tables.push_back(std::move(table));
    }
    return tables;
}

void sqlite_to_fdb(const std::string& sqlite_path, const std::string& fdb_path) {
    const std::vector<uint8_t> bytes = fdb_write(fdb_tables_from_sqlite(sqlite_path));
    std::ofstream out(fdb_path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) throw FdbError("SQLite to FDB: cannot write " + fdb_path);
}

} // namespace lu::assets
