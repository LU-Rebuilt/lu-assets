#include "netdevil/zone/ast/ast_writer.h"

#include <string>

namespace lu::assets {

std::vector<uint8_t> ast_write(const AstFile& f) {
    std::string out;
    if (f.utf8_bom) out += "\xEF\xBB\xBF";
    for (size_t i = 0; i < f.entries.size(); ++i) {
        const AstEntry& e = f.entries[i];
        if (e.text.find('\n') != std::string::npos ||
            (!e.text.empty() && e.text.back() == '\r' && e.terminator == "\n")) {
            throw AstError("ast_write: entry " + std::to_string(i) + " has a line break in its text");
        }
        if (e.terminator != "\r\n" && e.terminator != "\n" &&
            !(e.terminator.empty() && i + 1 == f.entries.size())) {
            throw AstError("ast_write: entry " + std::to_string(i) +
                           " must end in \"\\r\\n\" or \"\\n\" (only the last may end in nothing)");
        }
        switch (e.kind) {
        case AstEntry::Kind::Asset:   out += "A:" + e.text; break;
        case AstEntry::Kind::Lot:     out += "L:" + std::to_string(e.lot); break;
        case AstEntry::Kind::Comment: out += "#" + e.text; break;
        case AstEntry::Kind::Blank:
            if (e.text.find_first_not_of(" \t") != std::string::npos) {
                throw AstError("ast_write: blank entry " + std::to_string(i) + " holds text");
            }
            if (e.text.empty() && e.terminator.empty()) {
                throw AstError("ast_write: an empty last line with no terminator is no line at all");
            }
            out += e.text;
            break;
        case AstEntry::Kind::Other:
            if (e.text.rfind("A:", 0) == 0 || e.text.rfind("L:", 0) == 0 || e.text.rfind('#', 0) == 0 ||
                e.text.find_first_not_of(" \t") == std::string::npos) {
                throw AstError("ast_write: entry " + std::to_string(i) +
                               " is marked Other but would read back as another kind");
            }
            out += e.text;
            break;
        }
        out += e.terminator;
    }
    return {out.begin(), out.end()};
}

} // namespace lu::assets
