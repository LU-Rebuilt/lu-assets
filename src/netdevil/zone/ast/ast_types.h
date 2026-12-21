#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct AstError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// One line of an .ast file. Every line is one of these kinds, decided by how it starts:
//   "A:" -> Asset: a file to load; `text` is the path after the prefix, as stored
//           (backslashes, original case).
//   "L:" -> Lot:   an object template (LOT, a CDClient Objects id) to preload; `lot` is
//           the number. ast_parse throws on an "L:" line that is not a plain decimal
//           number (none in the client history).
//   "#"  -> Comment: `text` is everything after the '#'.
//   empty or only spaces/tabs -> Blank: `text` is the whitespace.
//   anything else -> Other: `text` is the whole line (none in the client history).
// `terminator` is what ended the line on disk ("\r\n", "\n", or "" for a last line with
// no newline). ast_write builds every line from these fields, so edits are written.
struct AstEntry {
    enum class Kind { Blank, Comment, Asset, Lot, Other };
    Kind kind = Kind::Asset;
    std::string text;
    uint32_t lot = 0;
    std::string terminator = "\r\n";
};

struct AstFile {
    bool utf8_bom = false;  // the file starts with EF BB BF (none in the client history)
    std::vector<AstEntry> entries;
};

// The Asset entries' paths, with backslashes turned into forward slashes.
std::vector<std::string> ast_asset_paths(const AstFile& f);

// The Lot entries' numbers, in file order.
std::vector<uint32_t> ast_lots(const AstFile& f);

} // namespace lu::assets
