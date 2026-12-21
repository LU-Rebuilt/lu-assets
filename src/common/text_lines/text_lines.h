#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace lu::assets {

// A single line of a text-format file, preserved verbatim: `text` is the line content
// without its terminator, `terminator` is exactly what followed it in the file ("\r\n",
// "\n", or "" for a final line with no trailing newline). join_lines(split_lines(x)) == x
// for any input, which is what gives text formats (.ast, .zal, .scm, ...) byte-identical
// round-trips while still letting parsers derive structured views from `text`.
struct TextLine {
    std::string text;
    std::string terminator;
};

inline std::vector<TextLine> split_lines(std::span<const uint8_t> data) {
    std::vector<TextLine> lines;
    size_t start = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        if (data[i] != '\n') continue;
        size_t text_end = i;
        const char* term = "\n";
        if (text_end > start && data[text_end - 1] == '\r') {
            text_end--;
            term = "\r\n";
        }
        lines.push_back({std::string(reinterpret_cast<const char*>(data.data()) + start,
                                     text_end - start),
                         term});
        start = i + 1;
    }
    if (start < data.size()) { // final line without a trailing newline
        lines.push_back({std::string(reinterpret_cast<const char*>(data.data()) + start,
                                     data.size() - start),
                         ""});
    }
    return lines;
}

// Why join_lines(lines) would not split back into `lines`, or "" if it would: a '\n'
// inside a line's text, a text ending in '\r' before a "\n" terminator (it would read
// back as "\r\n"), a terminator other than "\r\n"/"\n" (only the last line may have
// none), or an empty last line with no terminator (no line at all).
inline std::string text_lines_problem(const std::vector<TextLine>& lines) {
    for (size_t i = 0; i < lines.size(); ++i) {
        const TextLine& l = lines[i];
        const std::string at = "line " + std::to_string(i + 1) + ": ";
        if (l.text.find('\n') != std::string::npos) return at + "a '\\n' inside the text";
        if (!l.text.empty() && l.text.back() == '\r' && l.terminator == "\n") {
            return at + "text ends in '\\r' before a \"\\n\" terminator";
        }
        if (l.terminator != "\r\n" && l.terminator != "\n") {
            if (!l.terminator.empty() || i + 1 != lines.size()) {
                return at + "terminator must be \"\\r\\n\" or \"\\n\" (only the last line may have none)";
            }
            if (l.text.empty()) return at + "an empty last line with no terminator";
        }
    }
    return "";
}

inline std::vector<uint8_t> join_lines(const std::vector<TextLine>& lines) {
    std::vector<uint8_t> out;
    for (const TextLine& line : lines) {
        out.insert(out.end(), line.text.begin(), line.text.end());
        out.insert(out.end(), line.terminator.begin(), line.terminator.end());
    }
    return out;
}

} // namespace lu::assets
