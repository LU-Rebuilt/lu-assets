#pragma once
#include "netdevil/database/fdb/fdb_types.h"

#include <string>
#include <string_view>

namespace lu::assets {

// Write tables as an FDB file, laid out as NetDevil's tool did from 0.185.20 on. The
// result of fdb_parse_full comes back byte for byte. (0.179.12 has an older layout; its
// tables come back with the same content in the newer one.)
//
// Rows are hashed on their first column, as the client looks them up. Rows that share a
// bucket keep the order they have in FdbTable::rows. Throws FdbError if a row does not
// match its columns, a text contains a NUL, or the file would pass 4 GiB.
std::vector<uint8_t> fdb_write(const std::vector<FdbTable>& tables);

// The client's hash for text keys, and for the 8 bytes of int64 keys: Paul Hsieh's
// SuperFastHash. Integer keys are used as they are.
uint32_t fdb_hash(std::string_view bytes);

// The hash of a row whose first field is `key`. Its bucket is this modulo the bucket count.
uint32_t fdb_key_hash(const FdbValue& key);

// Buckets for these rows: the number of different keys, rounded up to a power of two; 0 for
// no rows. The original tool gives the same number in all but 8 to 10 tables of a file,
// where it gives more. The client works with any number.
uint32_t fdb_bucket_count(const std::vector<FdbRow>& rows);

// Read a SQLite database into tables. Column types are the names fdb_to_sqlite_direct
// writes, or common SQL ones. Throws FdbError for a type it does not know and for a value
// that does not fit its column.
std::vector<FdbTable> fdb_tables_from_sqlite(const std::string& sqlite_path);

// Convert a SQLite database to an FDB file: fdb_write of fdb_tables_from_sqlite.
void sqlite_to_fdb(const std::string& sqlite_path, const std::string& fdb_path);

} // namespace lu::assets
