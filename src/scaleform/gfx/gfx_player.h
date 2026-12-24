#pragma once
// gfx_player.h — runs a movie: its timelines and its ActionScript 2 code.
//
// What is on the stage is a tree of GfxNode, to be drawn by whoever has the pictures and fonts.
// Built in are the parts of ActionScript that the game's movies use. The game itself is not
// there: what a movie asks it goes to GfxHost::call, and what the game would tell the movie can
// be told with call() and set().
//
//     GfxPlayer player(host);
//     player.open("ui/messagebox.gfx");
//     player.advance();                       // one frame
//     draw(player.root());
//
// Nothing here throws because of a movie: what goes wrong is in log().

#include "scaleform/gfx/gfx_actions.h"
#include "scaleform/gfx/gfx_scene.h"

#include <functional>
#include <memory>

namespace lu::assets {

struct GfxObject;
struct GfxNode;

struct GfxValue {
    enum class Kind : uint8_t { Undefined, Null, Bool, Number, String, Object } kind = Kind::Undefined;
    double number = 0;  // Bool: 0 or 1
    std::string text;
    GfxObject* object = nullptr;  // the player's

    GfxValue() = default;
    GfxValue(bool v) : kind(Kind::Bool), number(v) {}
    GfxValue(int v) : kind(Kind::Number), number(v) {}
    GfxValue(double v) : kind(Kind::Number), number(v) {}
    GfxValue(const char* v) : kind(Kind::String), text(v) {}
    GfxValue(std::string v) : kind(Kind::String), text(std::move(v)) {}
    GfxValue(GfxObject* v) : kind(v ? Kind::Object : Kind::Null), object(v) {}
    static GfxValue null() { GfxValue v; v.kind = Kind::Null; return v; }
    bool is_undefined() const { return kind == Kind::Undefined; }
};

struct GfxHost {
    // A file a movie names, another movie or XML, by its path from the movie that names it. Returns
    // its bytes and its own full path, or nothing.
    struct File { std::string path; std::vector<uint8_t> bytes; };
    std::function<std::optional<File>(const std::string& name, const std::string& from)> load;
    // ExternalInterface.call and fscommand
    std::function<GfxValue(const std::string& name, const std::vector<GfxValue>& arguments)> call;
    // The size of a node's text in pixels
    std::function<std::pair<double, double>(const GfxNode& node)> measure;
    // The size of a picture a script loads, by the name it gives; nothing: it is not there
    std::function<std::optional<std::pair<double, double>>(const std::string& name, const std::string& from)> picture_size;
};

// A movie as the player keeps it.
struct GfxMovie {
    std::string path;
    int version = 0;
    GfxScene scene;
    GfxCodeList code;
};

struct GfxTextState {
    std::string text;                 // as set; HTML if `html`
    bool html = false;
    std::optional<GfxColor> color;    // in place of the field's own
    std::optional<double> size;
    std::optional<std::string> align;
    std::optional<bool> multiline, word_wrap;
    std::string auto_size = "none";
};

// Something on the stage.
struct GfxNode {
    const GfxMovie* movie = nullptr;
    const GfxCharacter* character = nullptr;  // nullptr: made by a script, only what it draws and holds
    bool whole = false;               // the movie's own timeline
    bool own_root = false;            // _lockroot: what is inside has this as its _root
    uint16_t id = 0;
    uint8_t button = 0;               // 0 up, 1 the mouse is over it, 2 pressed
    std::string name;
    GfxNode* parent = nullptr;
    int depth = 0;                    // timeline depth - 16384; what scripts make is at 0 and above
    GfxPlacement placement;           // as placed by the timeline; name, matrix and color are those below
    size_t frame = 0, born = 0;       // born: the frame of the parent that placed it
    bool scripted = false;            // a script moved it, so its timeline does not any more
    bool playing = true;
    double x = 0, y = 0, x_scale = 1, y_scale = 1, rotation = 0, skew = 0;  // radians
    GfxColorTransform color;
    bool visible = true;
    std::optional<GfxTextState> text;           // of a text field, once changed or made by a script
    std::optional<GfxEditText> made_field;      // a text field a script made
    std::vector<GfxShape> drawn;                // by beginFill, lineTo and so on
    std::vector<std::string> pictures;          // of the fills in `drawn`: GfxFill::bitmap counts in here
    std::string picture;                        // a picture loaded in place of a movie
    double picture_width = 0, picture_height = 0;
    std::map<int, std::unique_ptr<GfxNode>> children;
    GfxNode* mask = nullptr;          // setMask
    bool is_mask = false;

    GfxMatrix matrix() const;
    const GfxTimeline* timeline() const;  // nullptr: not a clip
    const GfxEditText* field() const;     // nullptr: not a text field
    GfxObject* object = nullptr;      // how scripts see it
};

class GfxPlayer {
public:
    explicit GfxPlayer(GfxHost host);
    ~GfxPlayer();
    GfxPlayer(const GfxPlayer&) = delete;
    GfxPlayer& operator=(const GfxPlayer&) = delete;

    // Shows the first frame, with its scripts run. false: the file cannot be read.
    bool open(const std::string& name);
    bool open(const std::string& path, const GfxFile& file);
    // The time of one frame passes.
    void advance();

    // The size of the window it is in, for movies that fit themselves to it (Stage.scaleMode
    // "noScale"); before open() or later. Without it the stage has the size the movie names.
    void resize(double width, double height);
    GfxBox stage() const;
    bool fits_itself();

    GfxNode& root();
    double frames_per_second() const;
    size_t frames_run() const;

    // "_root.window.title.text" or "window.title.text"
    GfxValue get(const std::string& path);
    bool set(const std::string& path, const GfxValue& value);
    GfxValue call(const std::string& path, const std::vector<GfxValue>& arguments = {});
    // One line of ActionScript of the simple kind: a call, an assignment or a name. Throws GfxError.
    GfxValue run_line(const std::string& line);
    std::string text_of(const GfxValue& value);
    // For answers of GfxHost::call: {name: value}, [value, value] and the member of an object
    GfxValue object(const std::vector<std::pair<std::string, GfxValue>>& members);
    GfxValue list(std::vector<GfxValue> items);
    GfxValue member(const GfxValue& of, const std::string& name);
    std::vector<std::string> members(const GfxValue& of);  // their names

    // Of a text field: its text without tags, and its box, which can follow the text
    std::string shown_text(const GfxNode& node) const;
    GfxBox text_box(const GfxNode& node) const;

    // The functions the movie itself has: what the game can call. members: what each reads from its
    // first parameter, which often is an object with everything in it.
    struct Callable { std::string name; std::vector<std::string> parameters, members; };
    std::vector<Callable> functions();
    std::optional<Callable> describe(const GfxValue& function) const;  // without its name; nothing: built in, or no function

    // The mouse, in the movie's pixels
    void mouse_move(double x, double y);
    void mouse_button(bool down);

    const std::vector<std::string>& log() const;  // trace(), calls of the game and mistakes
    void clear_log();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

// The text without its tags.
std::string gfx_plain_text(const std::string& html);

} // namespace lu::assets
