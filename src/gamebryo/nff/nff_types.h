#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct NffError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

constexpr uint32_t NFF_MAGIC = 0x0046464E;  // "NFF\0"

enum NffFlags : uint32_t {
    NFF_BOLD = 0x1,
    NFF_STRIKEOUT = 0x4,
    NFF_UNDERLINE = 0x8,
    NFF_ANTIALIASED = 0x1000,
};

// One character: where it is in its texture, in pixels.
struct NffGlyph {
    uint16_t character = 0;  // UTF-16 code unit
    uint8_t texture = 0;     // index into NffFile::textures
    uint16_t left = 0, top = 0, right = 0, bottom = 0;
};

struct NffTexture {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t bits_per_pixel = 32;
    std::vector<uint8_t> pixels;  // RGBA in the client's fonts, top row first
};

// Gamebryo font (.nff): a font drawn into textures, for the client's debug text.
struct NffFile {
    std::string name;               // e.g. "Arial_14"
    uint32_t point_size = 0;        // the size in the name
    uint32_t char_height = 0;       // height of a line
    uint16_t max_glyph_height = 0;
    uint16_t max_glyph_width = 0;
    uint32_t flags = 0;             // NffFlags
    std::vector<NffGlyph> glyphs;   // the first one stands in for characters not in the font
    std::vector<NffTexture> textures;
};

} // namespace lu::assets
