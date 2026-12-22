#pragma once
#include "netdevil/database/fdb/fdb_types.h"

namespace lu::assets {

// All three throw FdbError for a file that is cut short, has a pointer outside the file, a
// field type FDB does not have, a row that does not fit its table, or a looping row chain.

// Table schemas only (column names and types); rows stay empty.
std::vector<FdbTable> fdb_parse(std::span<const uint8_t> data);

// Every table with all its rows. fdb_write turns the result back into the same bytes
// (0.179.12's older layout excepted, see fdb_writer.h).
// This is the native in-memory form LWODataCache indexes (lwo_data_cache.h).
std::vector<FdbTable> fdb_parse_full(std::span<const uint8_t> data);

// Convert an FDB to a SQLite database, in DarkflameServer's CDServer.sqlite schema.
// Text keeps its bytes as they are: FDB text is Windows-1252, not UTF-8. With utf8_text it is
// converted to UTF-8, for programs that show the text and do not write it back. An existing file
// at output_path is replaced. Throws FdbError if SQLite refuses anything.
void fdb_to_sqlite_direct(std::span<const uint8_t> data, const std::string& output_path,
                          bool utf8_text = false);

} // namespace lu::assets
