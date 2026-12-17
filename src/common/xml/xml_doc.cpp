#include "common/xml/xml_doc.h"

#include <cstring>

namespace lu::assets {

namespace {

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

bool is_name_char(char c) {
    return !is_space(c) && c != '=' && c != '>' && c != '/' && c != '<' && c != '"' &&
           c != '\'' && c != '\0';
}

class Parser {
public:
    explicit Parser(std::string_view s) : s_(s) {}

    XmlDocument parse() {
        if (s_.size() >= 2 && ((uint8_t(s_[0]) == 0xFF && uint8_t(s_[1]) == 0xFE) ||
                               (uint8_t(s_[0]) == 0xFE && uint8_t(s_[1]) == 0xFF)))
            throw XmlError("XML: UTF-16 is not supported");
        XmlDocument doc;
        int roots = 0;
        while (p_ < s_.size()) {
            XmlNode n = parse_node(nullptr);
            if (n.is_element()) ++roots;
            doc.nodes.push_back(std::move(n));
        }
        if (roots != 1)
            throw XmlError("XML: expected one root element, found " + std::to_string(roots));
        for (const auto& n : doc.nodes)
            if (n.kind == XmlNode::Kind::Text && !only_space(n.raw) && !is_bom_space(n.raw))
                throw XmlError("XML: text outside the root element");
        return doc;
    }

private:
    std::string_view s_;
    size_t p_ = 0;

    static bool only_space(std::string_view t) {
        for (char c : t) if (!is_space(c)) return false;
        return true;
    }
    static bool is_bom_space(std::string_view t) {
        return t.size() >= 3 && t.substr(0, 3) == "\xEF\xBB\xBF" && only_space(t.substr(3));
    }

    XmlError error(const std::string& what) const {
        return XmlError("XML: " + what + " at byte " + std::to_string(p_));
    }

    bool starts(std::string_view lit) const { return s_.substr(p_, lit.size()) == lit; }

    std::string take_until(std::string_view end, const char* what) {
        size_t e = s_.find(end, p_);
        if (e == std::string_view::npos) throw error(std::string("unterminated ") + what);
        std::string out(s_.substr(p_, e + end.size() - p_));
        p_ = e + end.size();
        return out;
    }

    std::string take_space() {
        size_t b = p_;
        while (p_ < s_.size() && is_space(s_[p_])) ++p_;
        return std::string(s_.substr(b, p_ - b));
    }

    std::string take_name() {
        size_t b = p_;
        while (p_ < s_.size() && is_name_char(s_[p_])) ++p_;
        if (b == p_) throw error("expected a name");
        return std::string(s_.substr(b, p_ - b));
    }

    XmlNode parse_node(const XmlNode* parent) {
        XmlNode n;
        if (s_[p_] != '<') {
            n.kind = XmlNode::Kind::Text;
            size_t e = s_.find('<', p_);
            if (e == std::string_view::npos) e = s_.size();
            n.raw = std::string(s_.substr(p_, e - p_));
            p_ = e;
            return n;
        }
        if (starts("<!--")) {
            n.kind = XmlNode::Kind::Comment;
            n.raw = take_until("-->", "comment");
        } else if (starts("<![CDATA[")) {
            if (!parent) throw error("CDATA outside the root element");
            n.kind = XmlNode::Kind::CData;
            n.raw = take_until("]]>", "CDATA section");
        } else if (starts("<?")) {
            n.kind = XmlNode::Kind::ProcessingInstruction;
            n.raw = take_until("?>", "processing instruction");
        } else if (starts("<!")) {
            if (parent) throw error("DOCTYPE inside an element");
            n.kind = XmlNode::Kind::Doctype;
            n.raw = take_doctype();
        } else if (starts("</")) {
            throw error("unexpected end tag");
        } else {
            parse_element(n);
        }
        return n;
    }

    std::string take_doctype() {
        // "<!DOCTYPE name [ internal subset ]>": brackets may hold '>'.
        size_t b = p_;
        int depth = 0;
        for (; p_ < s_.size(); ++p_) {
            char c = s_[p_];
            if (c == '[') ++depth;
            else if (c == ']') --depth;
            else if (c == '>' && depth <= 0) {
                ++p_;
                return std::string(s_.substr(b, p_ - b));
            }
        }
        throw error("unterminated DOCTYPE");
    }

    void parse_element(XmlNode& n) {
        ++p_;  // '<'
        n.kind = XmlNode::Kind::Element;
        n.name = take_name();
        for (;;) {
            std::string ws = take_space();
            if (p_ >= s_.size()) throw error("unterminated start tag <" + n.name + ">");
            if (starts("/>")) {
                n.tag_tail = std::move(ws);
                n.self_closing = true;
                p_ += 2;
                return;
            }
            if (s_[p_] == '>') {
                n.tag_tail = std::move(ws);
                ++p_;
                break;
            }
            if (ws.empty()) throw error("expected whitespace before an attribute in <" + n.name + ">");
            XmlAttr a;
            a.pre = std::move(ws);
            a.name = take_name();
            size_t eb = p_;
            take_space();
            if (p_ >= s_.size() || s_[p_] != '=') throw error("expected '=' after attribute " + a.name);
            ++p_;
            take_space();
            a.eq = std::string(s_.substr(eb, p_ - eb));
            if (p_ >= s_.size() || (s_[p_] != '"' && s_[p_] != '\''))
                throw error("unquoted value of attribute " + a.name);
            a.quote = s_[p_++];
            size_t e = s_.find(a.quote, p_);
            if (e == std::string_view::npos) throw error("unterminated value of attribute " + a.name);
            a.raw = std::string(s_.substr(p_, e - p_));
            p_ = e + 1;
            n.attrs.push_back(std::move(a));
        }
        // Content up to the matching end tag.
        for (;;) {
            if (p_ >= s_.size()) throw error("element <" + n.name + "> is not closed");
            if (starts("</")) {
                p_ += 2;
                std::string end = take_name();
                if (end != n.name) throw error("</" + end + "> closes <" + n.name + ">");
                n.end_tail = take_space();
                if (p_ >= s_.size() || s_[p_] != '>') throw error("unterminated end tag </" + end);
                ++p_;
                return;
            }
            n.children.push_back(parse_node(&n));
        }
    }
};

}  // namespace

// ── XmlAttr ──────────────────────────────────────────────────────────────────

std::string XmlAttr::value() const { return xml_decode(raw); }

void XmlAttr::set_value(std::string_view value) { raw = xml_encode(value, quote); }

// ── XmlNode ──────────────────────────────────────────────────────────────────

const XmlAttr* XmlNode::attr(std::string_view attr_name) const {
    for (const auto& a : attrs) if (a.name == attr_name) return &a;
    return nullptr;
}

XmlAttr* XmlNode::attr(std::string_view attr_name) {
    for (auto& a : attrs) if (a.name == attr_name) return &a;
    return nullptr;
}

std::optional<std::string> XmlNode::attr_value(std::string_view attr_name) const {
    if (const XmlAttr* a = attr(attr_name)) return a->value();
    return std::nullopt;
}

const XmlNode* XmlNode::child(std::string_view child_name) const {
    for (const auto& c : children) if (c.is_element() && c.name == child_name) return &c;
    return nullptr;
}

XmlNode* XmlNode::child(std::string_view child_name) {
    for (auto& c : children) if (c.is_element() && c.name == child_name) return &c;
    return nullptr;
}

std::vector<const XmlNode*> XmlNode::elements(std::string_view child_name) const {
    std::vector<const XmlNode*> out;
    for (const auto& c : children)
        if (c.is_element() && (child_name.empty() || c.name == child_name)) out.push_back(&c);
    return out;
}

std::string XmlNode::text() const {
    std::string out;
    for (const auto& c : children) {
        if (c.kind == Kind::Text) out += xml_decode(c.raw);
        else if (c.kind == Kind::CData) out += c.raw.substr(9, c.raw.size() - 12);
    }
    return out;
}

// ── XmlDocument ──────────────────────────────────────────────────────────────

const XmlNode* XmlDocument::root() const {
    for (const auto& n : nodes) if (n.is_element()) return &n;
    return nullptr;
}

XmlNode* XmlDocument::root() {
    for (auto& n : nodes) if (n.is_element()) return &n;
    return nullptr;
}

// ── Parse / write ────────────────────────────────────────────────────────────

XmlDocument xml_parse(std::string_view text) { return Parser(text).parse(); }

XmlDocument xml_parse(std::span<const uint8_t> data) {
    return xml_parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
}

void xml_write_node(const XmlNode& n, std::string& out) {
    if (!n.is_element()) {
        out += n.raw;
        return;
    }
    out += '<';
    out += n.name;
    for (const auto& a : n.attrs) {
        out += a.pre;
        out += a.name;
        out += a.eq;
        out += a.quote;
        out += a.raw;
        out += a.quote;
    }
    out += n.tag_tail;
    if (n.self_closing) {
        out += "/>";
        return;
    }
    out += '>';
    for (const auto& c : n.children) xml_write_node(c, out);
    out += "</";
    out += n.name;
    out += n.end_tail;
    out += '>';
}

std::string xml_write(const XmlDocument& doc) {
    std::string out;
    for (const auto& n : doc.nodes) xml_write_node(n, out);
    return out;
}

// ── Entities ─────────────────────────────────────────────────────────────────

namespace {

void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

}  // namespace

std::string xml_decode(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '&') {
            out += raw[i];
            continue;
        }
        size_t semi = raw.find(';', i);
        if (semi == std::string_view::npos || semi - i > 12) {
            out += raw[i];
            continue;
        }
        std::string_view ent = raw.substr(i + 1, semi - i - 1);
        if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "amp") out += '&';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (ent.size() > 1 && ent[0] == '#') {
            bool hex = ent[1] == 'x' || ent[1] == 'X';
            std::string digits(ent.substr(hex ? 2 : 1));
            char* end = nullptr;
            unsigned long cp = std::strtoul(digits.c_str(), &end, hex ? 16 : 10);
            if (digits.empty() || *end != '\0' || cp > 0x10FFFF) {
                out += raw[i];
                continue;
            }
            append_utf8(out, uint32_t(cp));
        } else {
            out += raw[i];
            continue;
        }
        i = semi;
    }
    return out;
}

std::string xml_encode(std::string_view value, char quote) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"':
                if (quote == '"' || quote == '\0') out += "&quot;"; else out += c;
                break;
            case '\'':
                if (quote == '\'' || quote == '\0') out += "&apos;"; else out += c;
                break;
            default: out += c;
        }
    }
    return out;
}

} // namespace lu::assets
