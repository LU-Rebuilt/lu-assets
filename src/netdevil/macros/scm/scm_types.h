#pragma once

#include "common/text_lines/text_lines.h"

#include <optional>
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
// blank lines and other text are left out. For a list of a macro's commands; scm_run_steps
// says what running it does.
std::vector<std::string> scm_commands(const ScmFile& f);

// One line a macro sends.
struct ScmStep {
    std::string text;              // sent as if typed into the chat: a command if it starts
                                   // with '/', else ordinary chat ("Done!")
    std::optional<int> pause;      // send "/pause <n>" before it
    bool is_command() const { return !text.empty() && text[0] == '/'; }
};

// What running the macro sends, in order, by the rules of the macro runner of a development
// client (SlashCommandRunMacro; released clients have none, and what the server did with the
// commands is not in any client):
//   - spaces at a line's end are cut;
//   - empty lines and lines that start with '#' send nothing;
//   - "-p<n>" puts a "/pause <n>" before every line after it, until the next "-p" (n as
//     atoi reads it: 0 if it is no number);
//   - any other line that starts with '-' sends nothing;
//   - every other line is sent as it is. A space, tab or byte-order mark before a '/' stays,
//     so such a line is not a command to the chat.
std::vector<ScmStep> scm_run_steps(const ScmFile& f);

} // namespace lu::assets
