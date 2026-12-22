#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// References:
//   - lcdr/utils fdb_to_sqlite (github.com/lcdr/utils) — FDB format documentation and SQLite converter
//   - DarkflameServer (github.com/DarkflameUniverse/DarkflameServer) — CDClient table usage reference

// FDB (Flat DataBase) parser for LEGO Universe's cdclient.fdb.
//
// Loaded by legouniverse.exe in CreateDataCache (0x00fae126) and LoadFDBFile (0x00faa180).
// README.md has the full layout.

struct FdbError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

enum class FdbDataType : uint32_t {
    NOTHING  = 0,   // NULL (4 bytes: 0x00000000)
    INT32    = 1,   // 32-bit signed integer
    UNUSED_2 = 2,   // Unused — gap in enum, not in DLU eSqliteDataType or shipped cdclient.fdb
    REAL     = 3,   // 32-bit float
    TEXT_4   = 4,   // String via 4-byte pointer indirection
    BOOL     = 5,   // 32-bit boolean (0 or 1)
    INT64    = 6,   // 64-bit signed integer via pointer indirection
    UNUSED_7 = 7,   // Unused — gap in enum, not in DLU eSqliteDataType or shipped cdclient.fdb
    TEXT_8   = 8,   // String via pointer indirection (same as TEXT_4 in practice)
};

using FdbValue = std::variant<
    std::monostate,   // NOTHING / NULL
    int32_t,          // INT32
    float,            // REAL
    std::string,      // TEXT_4 / TEXT_8
    bool,             // BOOL
    int64_t           // INT64
>;

struct FdbColumn {
    std::string name;
    FdbDataType type;
};

struct FdbRow {
    std::vector<FdbValue> fields;
    // The bytes that pad each text field to 4 bytes, one after the other. The original
    // tool did not clear its buffer, so many are leftovers of other strings. Kept only so
    // that fdb_write can reproduce a file; ignored when it does not fit the texts.
    std::string text_padding;
};

struct FdbTable {
    std::string name;
    std::vector<FdbColumn> columns;
    std::vector<FdbRow> rows;   // bucket by bucket, each bucket in chain order
    // Hash buckets in the file this was read from. Unset: fdb_write picks the count the
    // original tool would (fdb_bucket_count).
    std::optional<uint32_t> bucket_count;
    // Like FdbRow::text_padding, for the table's name and then its columns' names.
    std::string name_padding;
};
} // namespace lu::assets
