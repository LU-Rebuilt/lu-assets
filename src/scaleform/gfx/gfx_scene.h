#pragma once
// gfx_scene.h — a movie as something to draw: shapes, fonts and texts by character ID, and what
// each frame places. Read only; to change a movie see gfx_content.h.
//
// Lengths are in pixels (20 twips), glyphs in em units, colors in bytes. y goes down. What a
// movie does through its scripts is not here, except stop().

#include "scaleform/gfx/gfx_content.h"

#include <map>
#include <set>
#include <variant>

namespace lu::assets {

// x' = a x + c y + tx, y' = b x + d y + ty
struct GfxMatrix { double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0; };
struct GfxBox { double x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
using GfxColor = std::array<uint8_t, 4>;  // RGBA

struct GfxColorTransform {
    std::array<double, 4> multiply{1, 1, 1, 1};
    std::array<double, 4> add{0, 0, 0, 0};  // after multiplying, in bytes
};

struct GfxFill {
    enum class Kind { Solid, Linear, Radial, Focal, Bitmap } kind = Kind::Solid;
    enum class Spread { Pad, Reflect, Repeat } spread = Spread::Pad;
    struct Stop { double at; GfxColor color; };  // 0 to 1
    GfxColor color{0, 0, 0, 255};
    GfxMatrix matrix;               // from the fill's own space: a gradient covers -819.2 to 819.2,
                                    // a bitmap one unit per pixel of its size in the movie
    std::vector<Stop> stops;
    double focal = 0;               // -1 to 1
    uint16_t bitmap = 0;            // character ID
    bool repeat = false, smooth = true;
};

struct GfxLine {
    enum class Cap { Round, Butt, Square };
    enum class Join { Round, Bevel, Miter };
    double width = 0;
    GfxColor color{0, 0, 0, 255};
    Cap cap = Cap::Round;
    Join join = Join::Round;
    double miter = 3;
};

// A line, or a curve with one control point.
struct GfxEdge {
    double x0 = 0, y0 = 0, cx = 0, cy = 0, x1 = 0, y1 = 0;
    bool curve = false;
};
using GfxOutline = std::vector<GfxEdge>;

// Drawn in order. A fill's outlines are closed and fill by the even-odd rule.
struct GfxLayer {
    int fill = -1, line = -1;       // index into the shape's styles; one of them is -1
    std::vector<GfxOutline> outlines;
    std::vector<GfxOutline> end;    // morph shapes: the same edges at the end
};

struct GfxShape {
    GfxBox bounds;
    std::vector<GfxFill> fills;
    std::vector<GfxLine> lines;
    std::vector<GfxLayer> layers;
    // Morph shapes: at ratio 1
    bool morph = false;
    GfxBox end_bounds;
    std::vector<GfxFill> end_fills;
    std::vector<GfxLine> end_lines;
};

struct GfxFont {
    std::string name;
    bool bold = false, italic = false;
    std::vector<uint16_t> codes;    // of the glyphs, UTF-16
    std::vector<std::vector<GfxOutline>> glyphs;  // empty: the exporter took them out, and the
                                                  // game uses the font library's
    std::vector<double> advances;
    double ascent = 0, descent = 0, leading = 0;
};

struct GfxStaticText {
    struct Glyph { uint32_t index; double advance; };
    struct Run {
        uint16_t font = 0;
        GfxColor color{0, 0, 0, 255};
        double height = 0, x = 0, y = 0;
        std::vector<Glyph> glyphs;
    };
    GfxBox bounds;
    GfxMatrix matrix;
    std::vector<Run> runs;
};

struct GfxBitmap {                  // a picture beside the movie, or a part of another one
    std::string file;
    double width = 0, height = 0;
    std::optional<uint16_t> part_of;
    GfxBox part;
};

// The game blurs with a box of blur_x by blur_y, `passes` times (GFxDisplayContext::EndFilters
// 0x006a87f0). Lengths are of the stage: they do not grow with the thing they are on.
struct GfxFilter {
    enum class Kind { Shadow, Blur, Glow, Other } kind = Kind::Other;  // Other: only its presence is read
    GfxColor color{0, 0, 0, 255};
    double blur_x = 0, blur_y = 0;
    double angle = 0, distance = 0; // of a shadow: radians, clockwise from the right
    double strength = 1;            // multiplies the blurred alpha
    bool inner = false, knockout = false;
    bool with_object = true;        // else only the shadow is seen
    int passes = 1;
};

struct GfxPlacement {
    bool remove = false;
    bool move = false;              // changes what is at this depth
    uint16_t depth = 0;
    std::optional<uint16_t> character;
    std::optional<GfxMatrix> matrix;
    std::optional<GfxColorTransform> color;
    std::optional<double> ratio;    // of a morph shape
    std::optional<uint16_t> clip;   // cuts what is above it, up to this depth
    std::string name;
    uint8_t blend = 0;              // 3 multiply, 4 screen, 5 lighten, 6 darken, 7 difference, 8 add,
                                    // 9 subtract, 10 invert, 11 alpha, 12 erase, 13 overlay, 14 hard light
    std::optional<std::vector<GfxFilter>> filters;
};

struct GfxTimeline {
    std::vector<std::vector<GfxPlacement>> frames;
    std::map<std::string, size_t> labels;
    std::set<size_t> stops;         // frames whose only action is stop()
};

struct GfxButton {
    struct Part { bool up, over, down, hit; GfxPlacement placement; };
    std::vector<Part> parts;
};

struct GfxCharacter {
    std::variant<GfxShape, GfxFont, GfxStaticText, GfxEditText, GfxBitmap, GfxTimeline, GfxButton> what;
    std::optional<GfxBox> scale9;   // boxes that keep their corners when they are stretched
};

struct GfxScene {
    GfxBox stage;
    double frames_per_second = 0;
    GfxColor background{255, 255, 255, 255};
    GfxTimeline root;
    std::map<uint16_t, GfxCharacter> characters;
    std::map<std::string, uint16_t> exports;
    std::map<uint16_t, std::pair<std::string, std::string>> imports;  // ID here: movie, name there
    std::vector<std::string> problems;  // tags that could not be read; the rest is there
};

GfxScene gfx_scene(const GfxFile& file);

// All code of a movie, for gfx_decompile and gfx_disassemble of gfx_actions.h.
struct GfxCode {
    enum class Where {
        Frame,                      // of the movie or a sprite
        Class,                      // before the first frame that uses `character`; classes are made there
        Clip,                       // a placed thing: `on` says for which event
        Button,
    } where = Where::Frame;
    std::optional<uint16_t> sprite; // that it is in; none: the movie itself
    size_t frame = 0;
    uint16_t character = 0;         // Class and Clip: whose; Button: the button
    std::string name;               // Clip: of the placed thing
    std::string on;                 // Clip: "onClipEvent(load)"; Button: "on(release)"
    std::vector<uint8_t> code;
};
struct GfxCodeList {
    std::vector<GfxCode> code;      // in the order of the file
    std::vector<std::string> problems;
};
GfxCodeList gfx_code(const GfxFile& file);

} // namespace lu::assets
