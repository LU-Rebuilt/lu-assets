#pragma once
// gfx_content.h — what is inside a movie's tags: texts, images, names and scripts, to look at
// and to change.
//
// Each record is read from one tag and encodes back to the same bytes. To change one: edit
// the record, encode it and put it in place with gfx_replace_tag().
//
// Layouts of the standard tags are Adobe's (SWF 19); tags from 1000 on are Scaleform's.
// Checked over the client's files, see README.md.

#include "scaleform/gfx/gfx_types.h"

#include <array>
#include <optional>

namespace lu::assets {

// Where a tag is: its place in GfxFile::tags, then in the tags of the sprite there, and so on.
using GfxTagPath = std::vector<size_t>;

// The images' file format, from ExporterInfo. LU's say 14.
inline constexpr uint16_t kGfxImageDds = 14;

// Tag 1000, the first tag of a .gfx file.
struct GfxExporterInfo {
    uint16_t version = 0;                // 0x0304 in every 1.10.64 file
    std::optional<uint32_t> flags;       // from version 0x010A on
    uint16_t image_format = 0;
    std::string prefix, swf_name;
    std::vector<uint8_t> rest;           // from version 0x036F on, code offsets; in no LU file
};

// Tag 1001 (DefineExternalImage) or 1009 (the same with a wider ID).
struct GfxImage {
    uint16_t tag = 1001;
    uint32_t id = 0;
    uint16_t format = kGfxImageDds;
    uint16_t width = 0, height = 0;      // of the image in the movie. The file may have
                                         // another size, a power of two; it is stretched
    std::string export_name;
    std::string file;                    // beside the movie
    std::vector<uint8_t> rest;           // 1009 from exporter 0x036E on: a flags byte
};

// Tag 1003 (DefineExternalGradient): the image of a gradient fill.
struct GfxGradient {
    uint16_t id = 0, format = kGfxImageDds, size = 0;
    std::string file;
};

// Tag 37 (DefineEditText): a text field.
struct GfxEditText {
    enum Flag : uint16_t {
        HasText = 0x8000, WordWrap = 0x4000, Multiline = 0x2000, Password = 0x1000, ReadOnly = 0x0800,
        HasColor = 0x0400, HasMaxLength = 0x0200, HasFont = 0x0100, HasFontClass = 0x0080, AutoSize = 0x0040,
        HasLayout = 0x0020, NoSelect = 0x0010, Border = 0x0008, WasStatic = 0x0004, Html = 0x0002, UseOutlines = 0x0001,
    };
    struct Layout {
        uint8_t align = 0;               // left, right, center, justify
        uint16_t left_margin = 0, right_margin = 0;  // these four in twips
        int16_t indent = 0, leading = 0;
    };
    uint16_t id = 0;
    GfxRect bounds;                      // twips
    uint8_t bounds_bits = 0;             // bits per number, kept for the same bytes
    uint16_t flags = 0;                  // the Has... ones follow from the fields when writing
    std::optional<uint16_t> font;
    uint16_t height = 0;                 // of the font, twips
    std::optional<std::array<uint8_t, 4>> color;  // RGBA
    std::optional<uint16_t> max_length;
    std::optional<Layout> layout;
    std::string variable;                // the script variable it shows, or empty
    std::optional<std::string> text;     // at the start; HTML with the Html flag
};

// Tag 56 (ExportAssets), or 57 and 71 (ImportAssets): character IDs and their names.
struct GfxAssets {
    uint16_t tag = 56;
    std::string url;                     // imports: the movie they come from
    uint16_t reserved = 0;               // 71 only: SWF demands 1 and 0 here (0x0001), and
                                         // all 1,521 tags have them
    std::vector<std::pair<uint16_t, std::string>> names;
};

// A script and the strings it uses. ActionScript 2 keeps nearly all of them in a list (the
// constant pool) at its start.
struct GfxScript {
    size_t code_offset = 0;              // in the tag: 2 for tag 59, after the sprite's ID
    std::optional<uint16_t> sprite;      // tag 59 (DoInitAction): the sprite it belongs to
    std::vector<std::string> pool;
    std::vector<std::string> literals;   // strings pushed directly; only to look at
};

struct GfxContent {
    template <class T> struct At { GfxTagPath path; T value; };
    std::optional<At<GfxExporterInfo>> exporter;
    std::vector<At<GfxImage>> images;
    std::vector<At<GfxGradient>> gradients;
    std::vector<At<GfxEditText>> texts;
    std::vector<At<GfxAssets>> exports, imports;
    std::vector<At<std::string>> labels; // tag 43, of the movie's and the sprites' frames
    std::vector<At<GfxScript>> scripts;  // tags 12 and 59; not those of buttons and placements
};

// Throws GfxError for a tag that ends early.
GfxContent gfx_content(const GfxFile& file);

GfxExporterInfo gfx_decode_exporter(std::span<const uint8_t> tag);
GfxImage gfx_decode_image(uint16_t tag_type, std::span<const uint8_t> tag);
GfxGradient gfx_decode_gradient(std::span<const uint8_t> tag);
GfxEditText gfx_decode_text(std::span<const uint8_t> tag);
GfxAssets gfx_decode_assets(uint16_t tag_type, std::span<const uint8_t> tag);
GfxScript gfx_decode_script(uint16_t tag_type, std::span<const uint8_t> tag);

// Throw GfxError for what a tag cannot hold: a file name over 255 bytes, a NUL in a text.
std::vector<uint8_t> gfx_encode(const GfxExporterInfo& info);
std::vector<uint8_t> gfx_encode(const GfxImage& image);
std::vector<uint8_t> gfx_encode(const GfxGradient& gradient);
std::vector<uint8_t> gfx_encode(const GfxEditText& text);
std::vector<uint8_t> gfx_encode(const GfxAssets& assets);
// The script's tag with another list of strings of the same length. Jumps in the code are
// relative and the list is before all of it, so nothing else changes.
std::vector<uint8_t> gfx_with_pool(uint16_t tag_type, std::span<const uint8_t> tag, const std::vector<std::string>& pool);

GfxTag gfx_tag_at(const GfxFile& file, const GfxTagPath& path);
// Give a tag other bytes; the sprites around it are written again.
void gfx_replace_tag(GfxFile& file, const GfxTagPath& path, std::vector<uint8_t> data);

} // namespace lu::assets
