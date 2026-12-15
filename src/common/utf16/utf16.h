#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace lu::assets {

// Lossless conversion between the client's wide strings (UTF-16LE wchar_t on disk)
// and the std::string (UTF-8) the asset structs hold.
//
// The client never validates its wide strings, so a file may hold an unpaired
// surrogate. Those are kept with the WTF-8 convention: the lone surrogate is
// encoded as its own 3-byte sequence (ED A0..BF xx). Every UTF-16 sequence
// therefore maps to exactly one byte string and back, so readers can decode and
// writers re-encode without losing a single code unit.

struct Utf16Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

namespace utf16_detail {
inline void append_code_point(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}
} // namespace utf16_detail

// Decode `units` UTF-16 code units to UTF-8 (WTF-8 for unpaired surrogates).
inline std::string utf16_to_utf8(std::span<const uint16_t> units) {
    std::string out;
    out.reserve(units.size());
    for (size_t i = 0; i < units.size(); ++i) {
        uint32_t u = units[i];
        if (u >= 0xD800 && u <= 0xDBFF && i + 1 < units.size() &&
            units[i + 1] >= 0xDC00 && units[i + 1] <= 0xDFFF) {
            uint32_t cp = 0x10000 + ((u - 0xD800) << 10) + (units[i + 1] - 0xDC00);
            utf16_detail::append_code_point(out, cp);
            ++i;
        } else {
            utf16_detail::append_code_point(out, u);  // includes lone surrogates (WTF-8)
        }
    }
    return out;
}

// Decode `char_count` UTF-16LE code units starting at `bytes` (bytes.size() >= 2*char_count).
inline std::string utf16le_bytes_to_utf8(std::span<const uint8_t> bytes) {
    std::vector<uint16_t> units(bytes.size() / 2);
    for (size_t i = 0; i < units.size(); ++i) {
        units[i] = static_cast<uint16_t>(bytes[2 * i] | (bytes[2 * i + 1] << 8));
    }
    return utf16_to_utf8(units);
}

// Encode UTF-8 (or WTF-8) back to UTF-16 code units. Throws Utf16Error on bytes that
// are not well-formed (WTF-)8, so a bad string is never written silently mangled.
inline std::vector<uint16_t> utf8_to_utf16(std::string_view s) {
    std::vector<uint16_t> out;
    out.reserve(s.size());
    size_t i = 0;
    auto cont = [&](size_t k) -> uint32_t {
        if (i + k >= s.size()) throw Utf16Error("utf8_to_utf16: truncated sequence");
        uint8_t c = static_cast<uint8_t>(s[i + k]);
        if ((c & 0xC0) != 0x80) throw Utf16Error("utf8_to_utf16: bad continuation byte");
        return c & 0x3F;
    };
    while (i < s.size()) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        uint32_t cp;
        size_t len;
        if (c < 0x80) {
            cp = c; len = 1;
        } else if ((c & 0xE0) == 0xC0) {
            cp = ((c & 0x1Fu) << 6) | cont(1); len = 2;
            if (cp < 0x80) throw Utf16Error("utf8_to_utf16: overlong sequence");
        } else if ((c & 0xF0) == 0xE0) {
            cp = ((c & 0x0Fu) << 12) | (cont(1) << 6) | cont(2); len = 3;
            if (cp < 0x800) throw Utf16Error("utf8_to_utf16: overlong sequence");
        } else if ((c & 0xF8) == 0xF0) {
            cp = ((c & 0x07u) << 18) | (cont(1) << 12) | (cont(2) << 6) | cont(3); len = 4;
            if (cp < 0x10000 || cp > 0x10FFFF) throw Utf16Error("utf8_to_utf16: bad code point");
        } else {
            throw Utf16Error("utf8_to_utf16: bad lead byte");
        }
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<uint16_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<uint16_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<uint16_t>(cp));
        }
        i += len;
    }
    return out;
}

} // namespace lu::assets
