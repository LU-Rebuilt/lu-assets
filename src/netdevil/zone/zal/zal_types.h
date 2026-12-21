#pragma once

#include "common/text_lines/text_lines.h"

#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct ZalError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ZalFile {
    // One line per asset path, as stored (backslashes, lower case in every client file),
    // with its terminator ("\r\n" in every client file). This is the whole model:
    // zal_write writes exactly these lines, so editing, adding or removing a line
    // changes the file. zal_asset_paths() gives the paths with forward slashes.
    std::vector<TextLine> lines;
};

// The non-blank lines' paths, backslashes turned into forward slashes.
std::vector<std::string> zal_asset_paths(const ZalFile& f);

} // namespace lu::assets
