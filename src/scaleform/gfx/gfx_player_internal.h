#pragma once
// gfx_player_internal.h — the parts of GfxPlayer: gfx_player.cpp has the stage, gfx_player_vm.cpp
// runs code, gfx_player_classes.cpp has what is built into ActionScript.

#include "scaleform/gfx/gfx_player.h"

#include <deque>
#include <unordered_map>

namespace lu::assets {

struct GfxProperty {
    GfxValue value;
    GfxObject *getter = nullptr, *setter = nullptr;
    bool hidden = false, fixed = false;
};

struct GfxObject {
    virtual ~GfxObject() = default;
    GfxObject* proto = nullptr;
    std::unordered_map<std::string, GfxProperty> props;
    std::vector<std::string> order;  // as they came, for for..in
    GfxValue boxed;                  // of new String("x") and the like
};

struct GfxCall {
    GfxPlayer::Impl& p;
    GfxValue self;
    const std::vector<GfxValue>& args;
    bool made = false;               // by `new`
    GfxValue arg(size_t i) const { return i < args.size() ? args[i] : GfxValue(); }
};
using GfxNative = std::function<GfxValue(GfxCall&)>;

struct GfxProgram {
    std::vector<GfxAction> actions;
    size_t index(size_t offset) const;  // of the action there, or behind it
};

struct GfxClipObject : GfxObject {
    GfxNode* node = nullptr;         // nullptr once it is gone
    std::string path;                // for messages about it then
};

struct GfxFunction : GfxObject {
    GfxNative native;
    std::shared_ptr<const GfxProgram> program;
    size_t begin = 0, end = 0;       // actions
    GfxAction::Function info;
    bool second = false;             // DefineFunction2
    std::vector<GfxObject*> scope;
    std::shared_ptr<const std::vector<std::string>> pool;
    GfxClipObject* home = nullptr;
};
struct GfxArray : GfxObject { std::vector<GfxValue> items; };
struct GfxSuper : GfxObject { GfxObject* base = nullptr; GfxValue self; };

struct GfxThrown { GfxValue value; };
struct GfxStop { std::string why; };  // a script that does not end

struct GfxPlayer::Impl {
    explicit Impl(GfxHost h);

    GfxHost host;
    std::vector<std::unique_ptr<GfxObject>> objects;
    std::map<std::string, std::unique_ptr<GfxMovie>> movies;
    std::unique_ptr<GfxNode> root;
    std::vector<std::unique_ptr<GfxNode>> gone;  // until nothing runs any more
    std::vector<std::string> log;
    GfxObject* global = nullptr;
    GfxObject *object_proto = nullptr, *function_proto = nullptr, *array_proto = nullptr, *string_proto = nullptr, *number_proto = nullptr, *boolean_proto = nullptr,
              *clip_proto = nullptr, *text_proto = nullptr, *button_proto = nullptr;
    // Object.registerClass, for each movie: two can use one name
    std::map<std::pair<const GfxMovie*, std::string>, GfxObject*> registered;
    const GfxMovie* running = nullptr;             // whose code it is
    double time = 0;                 // milliseconds
    size_t frames = 0;
    size_t steps = 0;                // of the script that runs
    int depth = 0;                   // of calls
    std::vector<std::string> methods;  // that run now, for messages
    int names = 0;
    double mouse_x = 0, mouse_y = 0;
    std::optional<GfxBox> window;    // resize()
    GfxBox stage() const { return window ? *window : root && root->movie ? root->movie->scene.stage : GfxBox{}; }
    GfxClipObject *over = nullptr, *pressed = nullptr;
    GfxValue focus;

    struct Task { GfxClipObject* clip; std::function<void()> run; };
    std::deque<Task> queue;
    struct Timer { int id; double at, every; GfxValue what; std::string method; std::vector<GfxValue> args; bool once; };
    std::vector<Timer> timers;
    int next_timer = 1;

    // Objects
    template <typename T> T* make(GfxObject* proto) {
        if (objects.size() > 4000000) throw GfxStop{"it made too many objects"};
        auto o = std::make_unique<T>();
        o->proto = proto;
        T* out = o.get();
        objects.push_back(std::move(o));
        return out;
    }
    GfxObject* object() { return make<GfxObject>(object_proto); }
    GfxArray* array(std::vector<GfxValue> items = {}) { auto* a = make<GfxArray>(array_proto); a->items = std::move(items); return a; }
    GfxFunction* function(GfxNative f) { auto* o = make<GfxFunction>(function_proto); o->native = std::move(f); return o; }
    void define(GfxObject* on, const std::string& name, GfxValue v);  // not seen by for..in
    void method(GfxObject* on, const std::string& name, GfxNative f) { define(on, name, function(std::move(f))); }
    void accessor(GfxObject* on, const std::string& name, GfxNative get, GfxNative set);
    GfxFunction* add_class(GfxObject* on, const std::string& name, GfxNative constructor, GfxObject* prototype = nullptr);
    GfxObject* prototype_of(GfxObject* constructor);

    GfxValue get(const GfxValue& of, const std::string& name, GfxObject** holder = nullptr);
    void set(const GfxValue& of, const std::string& name, const GfxValue& v);
    bool has(GfxObject* of, const std::string& name);
    bool remove(GfxObject* of, const std::string& name);
    std::vector<std::string> names_of(GfxObject* of);
    static void put(GfxObject* on, const std::string& name, GfxValue v);
    // Of the kinds with properties of their own. nullopt or false: not one of them
    std::optional<GfxValue> special(GfxObject* of, const std::string& name);
    bool set_special(GfxObject* of, const std::string& name, const GfxValue& v);

    double number(const GfxValue& v);
    std::string text(const GfxValue& v);
    static bool truth(const GfxValue& v);
    GfxValue primitive(const GfxValue& v, bool as_text = false);
    bool equal(const GfxValue& a, const GfxValue& b);
    static bool same(const GfxValue& a, const GfxValue& b);
    bool instance_of(const GfxValue& v, GfxObject* constructor);
    static std::string number_text(double v, int radix = 10);

    // Code
    struct Frame {
        std::vector<GfxValue> stack;
        std::vector<GfxValue> registers;
        std::vector<GfxObject*> scope;
        GfxValue self;
        GfxClipObject *home = nullptr, *target = nullptr;
        std::shared_ptr<const std::vector<std::string>> pool;
        GfxObject* base = nullptr;   // whose method runs, for super
        GfxValue pop();
    };
    struct Outcome { enum { End, Return, Jump } how = End; GfxValue value; size_t to = 0; };
    std::map<const void*, std::shared_ptr<const GfxProgram>> programs;
    std::shared_ptr<const GfxProgram> program(const std::vector<uint8_t>& code);
    Outcome run(const std::shared_ptr<const GfxProgram>& program, size_t begin, size_t end, Frame& f);
    void run_code(const std::vector<uint8_t>& code, GfxClipObject* clip);
    GfxValue call(const GfxValue& f, const GfxValue& self, const std::vector<GfxValue>& args, GfxObject* base = nullptr, bool made = false);
    GfxValue call_method(const GfxValue& on, const std::string& name, const std::vector<GfxValue>& args);
    GfxValue create(const GfxValue& constructor, const std::vector<GfxValue>& args);
    GfxValue variable(Frame& f, const std::string& name);
    void set_variable(Frame& f, const std::string& name, const GfxValue& v);
    GfxValue resolve(const std::string& path, GfxClipObject* from);
    // Runs it with the limits on, writes down what goes wrong, then does what waits
    void safely(const std::string& what, const std::function<void()>& work);
    void drain();

    // The stage
    GfxMovie* movie(const std::string& name, const std::string& from);
    GfxMovie* add_movie(const std::string& path, const GfxFile& file);
    void run_classes(GfxMovie& m);
    std::map<const GfxTimeline*, std::vector<std::map<uint16_t, std::pair<GfxPlacement, size_t>>>> states;
    const std::vector<std::map<uint16_t, std::pair<GfxPlacement, size_t>>>& frames_of(const GfxTimeline& t);
    GfxNode* add_node(GfxNode& parent, const GfxMovie* m, uint16_t id, int depth, const std::string& name, const GfxPlacement* placement, size_t born, GfxObject* init = nullptr);
    GfxNode* add_empty(GfxNode& parent, const std::string& name, int depth);
    void give_object(GfxNode& n);
    void place(GfxNode& n, const GfxPlacement& p, bool first);
    void enter(GfxNode& n);          // its frame: places things and lines up the scripts
    void go_to(GfxNode& n, size_t frame, bool play);
    void go_to(GfxNode& n, const GfxValue& frame, bool play);
    void remove(GfxNode& n);
    void bury(std::unique_ptr<GfxNode> n);
    bool load_into(GfxNode& n, const std::string& name);
    void show_movie(GfxNode& n, GfxMovie& m);
    static GfxNode* child(GfxNode& n, const std::string& name);
    static GfxNode* node_of(const GfxValue& v);
    GfxBox bounds(const GfxNode& n) const;  // in its own space
    GfxBox field_box(const GfxNode& n) const;
    GfxBox bounds_in(const GfxNode& n, const GfxNode* space) const;
    GfxBox moved_box(const GfxNode& n) const;  // in what it is in
    static GfxMatrix to_root(const GfxNode& n);
    static std::string path_of(const GfxNode& n);
    GfxNode* root_of(GfxNode* n) const;
    int next_depth(const GfxNode& n) const;
    std::vector<GfxNode*> all_nodes();
    std::string shown_text(const GfxNode& n) const;
    std::pair<double, double> text_size(const GfxNode& n) const;
    GfxTextState& text_state(GfxNode& n);
    void event(GfxNode& n, const std::string& handler, const std::string& clip_event);
    void broadcast(const GfxValue& to, const std::string& name, const std::vector<GfxValue>& args);
    GfxNode* node_at(GfxNode& n, double x, double y);
    void say(const std::string& line);

    void add_classes();
    void add_clip_classes();
    void add_xml_classes();
    GfxObject* xml_proto = nullptr;
};

GfxMatrix gfx_times(const GfxMatrix& outer, const GfxMatrix& inner);
std::optional<GfxMatrix> gfx_inverse(const GfxMatrix& m);

} // namespace lu::assets
