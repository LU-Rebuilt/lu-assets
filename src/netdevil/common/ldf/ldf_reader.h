#pragma once
#include "netdevil/common/ldf/ldf_types.h"
#include "common/binary_reader/binary_reader.h"

#include <utility>

namespace lu::assets {

// LUZ binary LDF config: u32 count, then (wstr8 key, wstr8 value) pairs.
// Used in LUZ path waypoint configs. Returns raw string key-value pairs, decoded
// losslessly from UTF-16 to UTF-8 (WTF-8 for unpaired surrogates).
using LdfConfig = std::vector<std::pair<std::string, std::string>>;
LdfConfig ldf_parse_binary(BinaryReader& r);

// Parse a text LDF string into a vector of typed entries.
//
// Input is the ASCII-decoded content of the UTF-16LE config field, e.g.:
//   "create_physics=7:1\nadd_to_navmesh=7:1\ncustom_config_names=0:\n"
//
// Entries with unrecognised type_ids are stored with LdfType::Unknown;
// `raw_value` holds the verbatim value string for inspection.
std::vector<LdfEntry> ldf_parse(std::string_view text);

// Parse config text the way the 1.10.64 client does (LwoNameValue::FromString @ 010fa220,
// SetValueFromString @ 010f5010, SplitTypeAndValue @ 010f4ea0). Use this for text that
// came out of a client data file (.lvl object/particle/sound configs):
//   - the text ends at the first U+0000 (the client works on a C string);
//   - entries are split at every ',' and every '\n'; a '\r' is NOT stripped and stays
//     part of the value, as in the client;
//   - an entry with no '=' is dropped; the key is everything before the first '=';
//   - the type is _wtoi() of the text before the first ':' (so " 1x" is 1 and "abc" is
//     0), the value everything after it; with no ':' the entry has type_id -1, type
//     Unknown and an empty value.
// Entries are returned in file order, duplicates included (the client keeps the last
// one of a key, since it stores them in a map).
std::vector<LdfEntry> ldf_parse_name_value(std::string_view utf8_text);

// The typed value of a text value, as ldf_parse / ldf_parse_name_value give it in
// LdfEntry::value (a number that does not parse is 0; a string type keeps the text).
LdfValue ldf_parse_value(LdfType type, std::string_view raw);

// Convert a LdfEntry's value back to its text representation ("type:value").
// Useful for round-trip checks or debug output.
std::string ldf_entry_to_string(const LdfEntry& e, bool include_key = true);

} // namespace lu::assets
