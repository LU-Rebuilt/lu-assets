#pragma once

// Lossless XML document: every byte of the source is kept, so xml_write(xml_parse(b))
// gives back b exactly. Whitespace between attributes, the quote character, entity
// spellings, the declaration, comments, a byte-order mark and line endings all stay as
// they were.
//
// It is the base for the XML-based LU formats (.lxfml, .lutriggers, .aud, ...): their
// typed readers read from it, and an editor that must keep a file's formatting edits
// this tree instead of regenerating the file.
//
// The parser checks structure (every element closed by its own name, quoted attribute
// values, nothing after an unclosed tag) and throws XmlError otherwise. It does not
// validate names or entities beyond that, and it reads bytes: UTF-8 and other
// ASCII-compatible encodings work; UTF-16 is rejected.

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace lu::assets {

struct XmlError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct XmlAttr {
    std::string pre = " ";   // whitespace before the name
    std::string name;
    std::string eq = "=";    // from the end of the name to the opening quote, e.g. " = "
    char quote = '"';
    std::string raw;         // value as written, entities not decoded

    std::string value() const;              // decoded value
    void set_value(std::string_view value); // encodes for the current quote
};

struct XmlNode {
    enum class Kind {
        Element,
        Text,                  // character data as written (entities not decoded)
        CData,                 // raw = "<![CDATA[...]]>"
        Comment,               // raw = "<!--...-->"
        ProcessingInstruction, // raw = "<?...?>", including the XML declaration
        Doctype,               // raw = "<!DOCTYPE ...>"
    };
    Kind kind = Kind::Element;
    std::string raw;           // non-elements: the exact bytes

    // Elements:
    std::string name;
    std::vector<XmlAttr> attrs;
    std::string tag_tail;      // whitespace before ">" or "/>"
    bool self_closing = false;
    std::vector<XmlNode> children;
    std::string end_tail;      // whitespace between "</name" and ">"

    bool is_element() const { return kind == Kind::Element; }
    const XmlAttr* attr(std::string_view attr_name) const;
    XmlAttr* attr(std::string_view attr_name);
    std::optional<std::string> attr_value(std::string_view attr_name) const;
    // First child element with this name, or null.
    const XmlNode* child(std::string_view child_name) const;
    XmlNode* child(std::string_view child_name);
    // Child elements, all or those with one name, in document order.
    std::vector<const XmlNode*> elements(std::string_view child_name = {}) const;
    // Decoded text of the Text and CData children, concatenated.
    std::string text() const;
};

struct XmlDocument {
    std::vector<XmlNode> nodes;  // top level: declaration, comments, whitespace, the root

    const XmlNode* root() const;  // the one top-level element
    XmlNode* root();
};

XmlDocument xml_parse(std::span<const uint8_t> data);
XmlDocument xml_parse(std::string_view text);
std::string xml_write(const XmlDocument& doc);
void xml_write_node(const XmlNode& node, std::string& out);

// Entity decoding (&lt; &gt; &amp; &quot; &apos; &#N; &#xN;; others are left as written)
// and encoding (& < > and the given quote; '\0' encodes both quotes).
std::string xml_decode(std::string_view raw);
std::string xml_encode(std::string_view value, char quote = '\0');

} // namespace lu::assets
