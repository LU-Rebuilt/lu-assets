#include "netdevil/zone/ast/ast_reader.h"
#include "common/text_lines/text_lines.h"

#include <algorithm>
#include <string>

namespace lu::assets {

namespace {

bool is_blank(const std::string& s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return c == ' ' || c == '\t'; });
}

// "L:" value: decimal digits, no sign, no leading zero (except "0"), fits in 32 bits.
bool parse_lot(const std::string& s, uint32_t& out) {
    if (s.empty() || s.size() > 10 || (s.size() > 1 && s[0] == '0')) return false;
    uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<uint64_t>(c - '0');
    }
    if (v > 0xFFFFFFFFull) return false;
    out = static_cast<uint32_t>(v);
    return true;
}

} // anonymous namespace

AstFile ast_parse(std::span<const uint8_t> data) {
    AstFile ast;
    if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        ast.utf8_bom = true;
        data = data.subspan(3);
    }
    size_t line_no = 0;
    for (TextLine& line : split_lines(data)) {
        ++line_no;
        AstEntry e;
        e.terminator = std::move(line.terminator);
        const std::string& t = line.text;
        if (t.size() >= 2 && t[0] == 'A' && t[1] == ':') {
            e.kind = AstEntry::Kind::Asset;
            e.text = t.substr(2);
        } else if (t.size() >= 2 && t[0] == 'L' && t[1] == ':') {
            e.kind = AstEntry::Kind::Lot;
            if (!parse_lot(t.substr(2), e.lot)) {
                throw AstError("AST: line " + std::to_string(line_no) + " is not \"L:<decimal LOT>\": " + t);
            }
        } else if (!t.empty() && t[0] == '#') {
            e.kind = AstEntry::Kind::Comment;
            e.text = t.substr(1);
        } else if (is_blank(t)) {
            e.kind = AstEntry::Kind::Blank;
            e.text = t;
        } else {
            e.kind = AstEntry::Kind::Other;
            e.text = t;
        }
        ast.entries.push_back(std::move(e));
    }
    return ast;
}

std::vector<std::string> ast_asset_paths(const AstFile& f) {
    std::vector<std::string> out;
    for (const AstEntry& e : f.entries) {
        if (e.kind != AstEntry::Kind::Asset) continue;
        std::string p = e.text;
        std::replace(p.begin(), p.end(), '\\', '/');
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<uint32_t> ast_lots(const AstFile& f) {
    std::vector<uint32_t> out;
    for (const AstEntry& e : f.entries) {
        if (e.kind == AstEntry::Kind::Lot) out.push_back(e.lot);
    }
    return out;
}

} // namespace lu::assets
