#pragma once

#include "common/text_lines/text_lines.h"

#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct ScmError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ScmFile {
    // Every line of the file as stored (a UTF-8 BOM on the first line included), with
    // its terminator. This is the whole model: scm_write writes exactly these lines, so
    // editing, adding or removing a line changes the file. scm_commands() picks out the
    // slash commands.
    std::vector<TextLine> lines;
};

// The slash-command lines: those that start with '/' once a UTF-8 BOM (first line) and
// leading spaces/tabs are skipped, returned without that prefix. Comment lines ('#'),
// blank lines and other text are left out. This is a textual split; how the client's
// macro runner treats non-'/' lines has not been checked against the client.
std::vector<std::string> scm_commands(const ScmFile& f);

} // namespace lu::assets
