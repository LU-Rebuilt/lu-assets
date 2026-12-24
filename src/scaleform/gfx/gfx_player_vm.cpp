// gfx_player_vm.cpp — runs ActionScript 2 code: values, objects, calls and the actions.

#include "scaleform/gfx/gfx_player_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace lu::assets {

namespace {
using Kind = GfxValue::Kind;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr size_t kSteps = 4000000;  // of one script; the game stops none, but the longest of 1.10.64 need far less
constexpr int kDepth = 255;

double parse_number(const std::string& s) {
    size_t from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    if (from == std::string::npos) return kNaN;
    const std::string t = s.substr(from, to - from + 1);
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        char* end = nullptr;
        const unsigned long long v = std::strtoull(t.c_str() + 2, &end, 16);
        return *end ? kNaN : static_cast<double>(static_cast<int32_t>(static_cast<uint32_t>(v)));
    }
    if (t.find_first_not_of("0123456789+-.eE") != std::string::npos) return kNaN;
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    return *end ? kNaN : v;
}

int32_t int32(double v) {
    if (!std::isfinite(v)) return 0;
    const double m = std::fmod(std::trunc(v), 4294967296.0);
    return static_cast<int32_t>(static_cast<uint32_t>(static_cast<int64_t>(m)));
}
} // namespace

size_t GfxProgram::index(size_t offset) const {
    return static_cast<size_t>(std::lower_bound(actions.begin(), actions.end(), offset, [](const GfxAction& a, size_t o) { return a.offset < o; }) - actions.begin());
}

GfxValue GfxPlayer::Impl::Frame::pop() {
    if (stack.empty()) return {};
    GfxValue v = std::move(stack.back());
    stack.pop_back();
    return v;
}

// ── Values ──────────────────────────────────────────────────────────────────────────────────

std::string GfxPlayer::Impl::number_text(double v, int radix) {
    if (std::isnan(v)) return "NaN";
    if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
    if (radix != 10 && radix >= 2 && radix <= 36) {
        std::string out;
        uint64_t n = static_cast<uint64_t>(std::abs(std::trunc(v)));
        do { out.insert(out.begin(), "0123456789abcdefghijklmnopqrstuvwxyz"[n % static_cast<uint64_t>(radix)]); n /= static_cast<uint64_t>(radix); } while (n);
        return v < 0 ? "-" + out : out;
    }
    if (v == 0) return "0";
    char b[40];
    if (v == std::trunc(v) && std::abs(v) < 1e15) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.15g", v);
    std::string out = b;
    if (const size_t e = out.find('e'); e != std::string::npos)  // 1e-07 is written 1e-7
        while (out.size() > e + 3 && out[e + 2] == '0') out.erase(e + 2, 1);
    return out;
}

bool GfxPlayer::Impl::truth(const GfxValue& v) {
    switch (v.kind) {
        case Kind::Bool: return v.number != 0;
        case Kind::Number: return v.number != 0 && !std::isnan(v.number);
        case Kind::String: return !v.text.empty();
        case Kind::Object: return true;
        default: return false;
    }
}

GfxValue GfxPlayer::Impl::primitive(const GfxValue& v, bool as_text) {
    if (v.kind != Kind::Object) return v;
    if (auto* clip = dynamic_cast<GfxClipObject*>(v.object)) return clip->node ? path_of(*clip->node) : clip->path;
    for (const char* name : as_text ? std::array{"toString", "valueOf"} : std::array{"valueOf", "toString"}) {
        const GfxValue f = get(v, name);
        if (f.kind != Kind::Object) continue;
        const GfxValue out = call(f, v, {});
        if (out.kind != Kind::Object) return out;
    }
    return "[object Object]";
}

double GfxPlayer::Impl::number(const GfxValue& v) {
    switch (v.kind) {
        case Kind::Bool: case Kind::Number: return v.number;
        case Kind::String: return parse_number(v.text);
        case Kind::Object: {
            if (dynamic_cast<GfxClipObject*>(v.object)) return kNaN;
            const GfxValue p = primitive(v);
            return p.kind == Kind::Object ? kNaN : number(p);
        }
        default: return kNaN;
    }
}

std::string GfxPlayer::Impl::text(const GfxValue& v) {
    switch (v.kind) {
        case Kind::Undefined: return "undefined";
        case Kind::Null: return "null";
        case Kind::Bool: return v.number != 0 ? "true" : "false";
        case Kind::Number: return number_text(v.number);
        case Kind::String: return v.text;
        case Kind::Object: {
            const GfxValue p = primitive(v, true);
            return p.kind == Kind::Object ? "[object Object]" : text(p);
        }
    }
    return {};
}

bool GfxPlayer::Impl::same(const GfxValue& a, const GfxValue& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case Kind::Bool: case Kind::Number: return a.number == b.number;
        case Kind::String: return a.text == b.text;
        case Kind::Object: return a.object == b.object;
        default: return true;
    }
}

bool GfxPlayer::Impl::equal(const GfxValue& a, const GfxValue& b) {
    const bool none_a = a.kind == Kind::Undefined || a.kind == Kind::Null, none_b = b.kind == Kind::Undefined || b.kind == Kind::Null;
    if (none_a || none_b) return none_a && none_b;
    if (a.kind == Kind::Number && b.kind == Kind::Number && std::isnan(a.number) && std::isnan(b.number)) return true;  // so in the client
    if (a.kind == b.kind) return same(a, b);
    if (a.kind == Kind::Object || b.kind == Kind::Object) {
        const GfxValue p = primitive(a), q = primitive(b);
        return p.kind != Kind::Object && q.kind != Kind::Object && equal(p, q);
    }
    return number(a) == number(b);
}

bool GfxPlayer::Impl::instance_of(const GfxValue& v, GfxObject* constructor) {
    if (v.kind != Kind::Object || !constructor) return false;
    const GfxValue p = get(constructor, "prototype");
    if (p.kind != Kind::Object) return false;
    int n = 0;
    for (GfxObject* o = v.object->proto; o && n++ < 256; o = o->proto)
        if (o == p.object) return true;
    return false;
}

// ── Properties ──────────────────────────────────────────────────────────────────────────────

void GfxPlayer::Impl::put(GfxObject* on, const std::string& name, GfxValue v) {
    auto [it, fresh] = on->props.try_emplace(name);
    if (fresh) on->order.push_back(name);
    it->second.value = std::move(v);
}

void GfxPlayer::Impl::define(GfxObject* on, const std::string& name, GfxValue v) {
    put(on, name, std::move(v));
    on->props[name].hidden = true;
}

void GfxPlayer::Impl::accessor(GfxObject* on, const std::string& name, GfxNative get, GfxNative set) {
    put(on, name, {});
    GfxProperty& p = on->props[name];
    p.hidden = true;
    p.getter = function(std::move(get));
    p.setter = set ? function(std::move(set)) : nullptr;
}

GfxObject* GfxPlayer::Impl::prototype_of(GfxObject* constructor) {
    const GfxValue p = get(constructor, "prototype");
    return p.kind == Kind::Object ? p.object : object_proto;
}

GfxFunction* GfxPlayer::Impl::add_class(GfxObject* on, const std::string& name, GfxNative constructor, GfxObject* prototype) {
    GfxFunction* f = function(std::move(constructor));
    if (!prototype) prototype = object();
    define(f, "prototype", prototype);
    define(prototype, "constructor", f);
    define(on, name, f);
    return f;
}

GfxValue GfxPlayer::Impl::get(const GfxValue& of, const std::string& name, GfxObject** holder) {
    GfxObject* o = nullptr;
    switch (of.kind) {
        case Kind::String:
            if (name == "length") {
                size_t n = 0;
                for (char c : of.text) n += (static_cast<uint8_t>(c) & 0xC0) != 0x80;
                return static_cast<double>(n);
            }
            o = string_proto;
            break;
        case Kind::Number: o = number_proto; break;
        case Kind::Bool: o = boolean_proto; break;
        case Kind::Object: o = of.object; break;
        default: return {};
    }
    if (name == "__proto__") return of.kind == Kind::Object ? GfxValue(o->proto) : GfxValue(o);
    if (auto* s = dynamic_cast<GfxSuper*>(o)) {  // looks above, and calls with the real thing
        o = s->base ? s->base->proto : nullptr;
        if (!o) return {};
        return get(GfxValue(o), name, holder);
    }
    if (auto v = special(o, name)) return *v;
    int n = 0;
    for (GfxObject* at = o; at && n++ < 256; at = at->proto) {
        const auto it = at->props.find(name);
        if (it == at->props.end()) continue;
        if (holder) *holder = at;
        if (it->second.getter) return call(it->second.getter, of, {});
        return it->second.value;
    }
    // Object.prototype.__resolve
    n = 0;
    if (name != "__resolve")
        for (GfxObject* at = o; at && n++ < 256; at = at->proto)
            if (const auto it = at->props.find("__resolve"); it != at->props.end()) return call(it->second.value, of, {name});
    return {};
}

void GfxPlayer::Impl::set(const GfxValue& of, const std::string& name, const GfxValue& v) {
    if (of.kind != Kind::Object) return;
    GfxObject* o = of.object;
    if (auto* s = dynamic_cast<GfxSuper*>(o)) return set(s->self, name, v);
    if (name == "__proto__") {
        o->proto = v.kind == Kind::Object ? v.object : nullptr;
        return;
    }
    if (set_special(o, name, v)) return;
    int n = 0;
    for (GfxObject* at = o; at && n++ < 256; at = at->proto) {
        const auto it = at->props.find(name);
        if (it == at->props.end()) continue;
        if (it->second.getter || it->second.setter) {
            if (it->second.setter) call(it->second.setter, of, {v});
            return;
        }
        if (at == o && it->second.fixed) return;
        break;
    }
    put(o, name, v);
}

bool GfxPlayer::Impl::has(GfxObject* of, const std::string& name) {
    if (special(of, name)) return true;
    int n = 0;
    for (GfxObject* at = of; at && n++ < 256; at = at->proto)
        if (at->props.contains(name)) return true;
    return false;
}

bool GfxPlayer::Impl::remove(GfxObject* of, const std::string& name) {
    if (auto* a = dynamic_cast<GfxArray*>(of); a && !name.empty() && name.find_first_not_of("0123456789") == std::string::npos) {
        const size_t i = std::strtoull(name.c_str(), nullptr, 10);
        if (i < a->items.size()) a->items[i] = {};
        return true;
    }
    if (!of->props.erase(name)) return false;
    std::erase(of->order, name);
    return true;
}

std::vector<std::string> GfxPlayer::Impl::names_of(GfxObject* of) {
    std::vector<std::string> out;
    auto add = [&](const std::string& s) { if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s); };
    int n = 0;
    for (GfxObject* at = of; at && n++ < 256; at = at->proto) {
        if (auto* clip = dynamic_cast<GfxClipObject*>(at); clip && clip->node)
            for (const auto& [d, c] : clip->node->children) add(c->name);
        for (auto it = at->order.rbegin(); it != at->order.rend(); ++it)  // the last one first
            if (const auto p = at->props.find(*it); p != at->props.end() && !p->second.hidden) add(*it);
        if (auto* a = dynamic_cast<GfxArray*>(at))
            for (size_t i = a->items.size(); i-- > 0;) add(std::to_string(i));
    }
    return out;
}

// ── Calls ───────────────────────────────────────────────────────────────────────────────────

std::shared_ptr<const GfxProgram> GfxPlayer::Impl::program(const std::vector<uint8_t>& code) {
    auto& p = programs[&code];
    if (!p) {
        auto fresh = std::make_shared<GfxProgram>();
        fresh->actions = gfx_actions(code);
        p = std::move(fresh);
    }
    return p;
}

GfxValue GfxPlayer::Impl::call(const GfxValue& what, const GfxValue& self, const std::vector<GfxValue>& args, GfxObject* base, bool made) {
    if (what.kind != Kind::Object) return {};
    if (auto* s = dynamic_cast<GfxSuper*>(what.object)) {  // super(...): the constructor above
        if (!s->base) return {};
        GfxValue constructor;
        if (const auto it = s->base->props.find("__constructor__"); it != s->base->props.end()) constructor = it->second.value;
        else if (s->base->proto) constructor = get(GfxValue(s->base->proto), "constructor");
        return call(constructor, s->self, args, s->base->proto, true);
    }
    auto* f = dynamic_cast<GfxFunction*>(what.object);
    if (!f) return {};
    // As the client: a call too deep does nothing, and the one that made it goes on
    if (depth >= kDepth) {
        std::string last;
        for (size_t i = methods.size() - std::min<size_t>(methods.size(), 3); i < methods.size(); ++i) last += (last.empty() ? "" : ", ") + methods[i];
        const std::string line = "More than 255 calls inside each other: " + last;
        if (std::find(log.begin(), log.end(), line) == log.end()) say(line);
        return {};
    }
    ++depth;
    struct Leave { int& d; ~Leave() { if (d > 0) --d; } } leave{depth};
    if (f->native) {
        GfxCall c{*this, self, args, made};
        return f->native(c);
    }

    Frame frame;
    frame.scope = f->scope;
    frame.pool = f->pool;
    frame.home = frame.target = f->home;
    if (auto* clip = self.kind == Kind::Object ? dynamic_cast<GfxClipObject*>(self.object) : nullptr; clip && clip->node && !f->home) frame.home = frame.target = clip;
    frame.self = self;
    // Whose function it is, for super: also after Function.call and for getters
    if (!base && self.kind == Kind::Object) {
        int n = 0;
        for (GfxObject* at = self.object->proto; at && !base && n++ < 256; at = at->proto)
            for (const auto& [name, p] : at->props)
                if (p.getter == f || p.setter == f || (p.value.kind == Kind::Object && p.value.object == f)) base = at;
        if (!base) base = self.object->proto;
    }
    frame.base = base;
    GfxObject* locals = make<GfxObject>(nullptr);
    frame.scope.push_back(locals);
    frame.registers.resize(f->second ? std::max<size_t>(f->info.registers, 4) : 4);

    auto arguments = [&] {
        GfxArray* a = array(args);
        define(a, "callee", f);
        return a;
    };
    auto super = [&] {
        auto* s = make<GfxSuper>(nullptr);
        s->base = base;
        s->self = self;
        return s;
    };
    const uint16_t flags = f->second ? f->info.flags : 0;
    if (f->second) {
        size_t r = 1;
        auto preload = [&](const GfxValue& v) { if (r < frame.registers.size()) frame.registers[r] = v; ++r; };
        if (flags & 0x01) preload(self); else if (!(flags & 0x02)) define(locals, "this", self);
        if (flags & 0x04) preload(arguments()); else if (!(flags & 0x08)) define(locals, "arguments", arguments());
        if (flags & 0x10) preload(super()); else if (!(flags & 0x20)) define(locals, "super", super());
        if (flags & 0x40) { const GfxNode* top = root_of(frame.target ? frame.target->node : nullptr); preload(top && top->object ? GfxValue(top->object) : GfxValue()); }
        if (flags & 0x80) preload(frame.target && frame.target->node && frame.target->node->parent ? GfxValue(frame.target->node->parent->object) : GfxValue());
        if (flags & 0x100) preload(global);
    } else {
        define(locals, "this", self);
        define(locals, "arguments", arguments());
        define(locals, "super", super());
    }
    for (size_t i = 0; i < f->info.parameters.size(); ++i) {
        const auto& [reg, name] = f->info.parameters[i];
        const GfxValue v = i < args.size() ? args[i] : GfxValue();
        if (reg && reg < frame.registers.size()) frame.registers[reg] = v;
        else put(locals, name, v);
    }
    Outcome out = run(f->program, f->begin, f->end, frame);
    return out.how == Outcome::Return ? out.value : GfxValue();
}

GfxValue GfxPlayer::Impl::call_method(const GfxValue& on, const std::string& name, const std::vector<GfxValue>& args) {
    if (name.empty()) return call(on, on.kind == Kind::Object ? on : GfxValue(), args);
    GfxObject* holder = nullptr;
    const GfxValue f = get(on, name, &holder);
    methods.push_back(name);
    struct Leave { std::vector<std::string>& m; ~Leave() { m.pop_back(); } } leave{methods};
    if (auto* s = on.kind == Kind::Object ? dynamic_cast<GfxSuper*>(on.object) : nullptr) return call(f, s->self, args, holder);
    // What is found above the thing itself has its own super
    GfxObject* base = holder && on.kind == Kind::Object && holder != on.object ? holder : nullptr;
    return call(f, on, args, base);
}

GfxValue GfxPlayer::Impl::create(const GfxValue& constructor, const std::vector<GfxValue>& args) {
    if (constructor.kind != Kind::Object || !dynamic_cast<GfxFunction*>(constructor.object)) return {};
    GfxObject* proto = prototype_of(constructor.object);
    // An Array and what extends it keep their items the same way
    bool list = false;
    int n = 0;
    for (GfxObject* p = proto; p && n++ < 256; p = p->proto) list |= p == array_proto;
    GfxObject* o = list ? make<GfxArray>(proto) : make<GfxObject>(proto);
    define(o, "constructor", constructor);
    const GfxValue out = call(constructor, o, args, proto, true);
    return out.kind == Kind::Object && dynamic_cast<GfxFunction*>(constructor.object)->native ? out : GfxValue(o);
}

GfxValue GfxPlayer::Impl::resolve(const std::string& path, GfxClipObject* from) {
    // _root.a.b, a/b, ../a:b
    GfxValue at = from ? GfxValue(from) : GfxValue();
    size_t i = 0;
    bool first = true;
    if (!path.empty() && path[0] == '/') {
        at = root->object;
        i = 1;
        first = false;
    }
    while (i <= path.size()) {
        size_t end = path.find_first_of("./:", i);
        if (path.compare(i, 2, "..") == 0) end = i + 2;
        if (end == std::string::npos) end = path.size();
        const std::string part = path.substr(i, end - i);
        i = end + 1;
        if (part.empty()) continue;
        if (part == "..") {
            GfxNode* n = node_of(at);
            at = n && n->parent ? GfxValue(n->parent->object) : GfxValue();
        } else {
            GfxValue next = part == "this" && first ? at : get(at, part);
            if (next.is_undefined() && first) next = part == "_global" ? GfxValue(global) : get(GfxValue(global), part);
            at = next;
        }
        first = false;
        if (at.is_undefined()) return {};
    }
    return at;
}

GfxValue GfxPlayer::Impl::variable(Frame& f, const std::string& name) {
    if (name == "this") {
        for (size_t i = f.scope.size(); i-- > 0;)
            if (const auto it = f.scope[i]->props.find("this"); it != f.scope[i]->props.end()) return it->second.value;
        return f.self;
    }
    if (name == "_global") return global;
    for (size_t i = f.scope.size(); i-- > 0;)
        if (has(f.scope[i], name)) return get(GfxValue(f.scope[i]), name);
    if (f.target && f.target->node && has(f.target, name)) return get(GfxValue(f.target), name);
    if (f.home && f.home != f.target && f.home->node && has(f.home, name)) return get(GfxValue(f.home), name);
    if (has(global, name)) return get(GfxValue(global), name);
    if (name.find_first_of("./:") != std::string::npos) return resolve(name, f.target);
    return {};
}

void GfxPlayer::Impl::set_variable(Frame& f, const std::string& name, const GfxValue& v) {
    if (const size_t cut = name.find_last_of(".:/"); cut != std::string::npos && cut > 0) {
        set(resolve(name.substr(0, cut), f.target), name.substr(cut + 1), v);
        return;
    }
    for (size_t i = f.scope.size(); i-- > 0;)
        if (f.scope[i]->props.contains(name) || (dynamic_cast<GfxClipObject*>(f.scope[i]) == nullptr && f.scope[i]->proto && has(f.scope[i], name))) return set(GfxValue(f.scope[i]), name, v);
    if (f.target) set(GfxValue(f.target), name, v);
}

void GfxPlayer::Impl::run_code(const std::vector<uint8_t>& code, GfxClipObject* clip) {
    std::shared_ptr<const GfxProgram> p;
    try {
        p = program(code);
    } catch (const std::exception& e) {
        say(std::string("A script cannot be read: ") + e.what());
        return;
    }
    Frame f;
    f.self = clip;
    f.home = f.target = clip;
    f.registers.resize(4);
    run(p, 0, p->actions.size(), f);  // what throws is caught at the top, where `running` starts anew
}

void GfxPlayer::Impl::drain() {
    for (size_t n = 0; !queue.empty() && n < 200000; ++n) {
        const Task t = std::move(queue.front());
        queue.pop_front();
        if (t.clip && !t.clip->node) continue;
        steps = 0;
        depth = 0;
        const std::string where = t.clip ? path_of(*t.clip->node) : std::string();
        try {
            t.run();
        } catch (const GfxThrown& e) {
            say(where + ": nothing catches " + text(e.value));
        } catch (const GfxStop& e) {
            say(where + ": stopped, " + e.why);
        }
    }
}

void GfxPlayer::Impl::safely(const std::string& what, const std::function<void()>& work) {
    if (depth > 0) return work();  // inside a script
    steps = 0;
    try {
        work();
    } catch (const GfxThrown& e) {
        try { say(what + ": nothing catches " + text(e.value)); } catch (...) { say(what + ": nothing catches what it throws"); }
    } catch (const GfxStop& e) {
        say(what + ": stopped, " + e.why);
    }
    depth = 0;
    drain();
    depth = 0;
    gone.clear();
}

// ── The actions ─────────────────────────────────────────────────────────────────────────────

GfxPlayer::Impl::Outcome GfxPlayer::Impl::run(const std::shared_ptr<const GfxProgram>& program, size_t begin, size_t end, Frame& f) {
    const auto& actions = program->actions;
    struct With { size_t from, to, scopes; };
    std::vector<With> withs;
    auto constant = [&](double i) { return f.pool && i < static_cast<double>(f.pool->size()) ? GfxValue((*f.pool)[static_cast<size_t>(i)]) : GfxValue(); };
    auto pop = [&] { return f.pop(); };
    auto push = [&](GfxValue v) { f.stack.push_back(std::move(v)); };
    auto arguments = [&] {
        std::vector<GfxValue> out;
        const double n = number(pop());
        for (int i = 0; i < n && i < 1000 && !f.stack.empty(); ++i) out.push_back(pop());
        return out;
    };
    auto clip = [&]() -> GfxNode* { return f.target ? f.target->node : nullptr; };
    auto less = [&](const GfxValue& a, const GfxValue& b) -> GfxValue {  // a < b
        const GfxValue p = primitive(a), q = primitive(b);
        if (p.kind == Kind::String && q.kind == Kind::String) return p.text < q.text;
        const double x = number(p), y = number(q);
        return std::isnan(x) || std::isnan(y) ? GfxValue() : GfxValue(x < y);
    };
    static const char* const kProperties[] = {"_x", "_y", "_xscale", "_yscale", "_currentframe", "_totalframes", "_alpha", "_visible", "_width", "_height", "_rotation", "_target",
                                              "_framesloaded", "_name", "_droptarget", "_url", "_highquality", "_focusrect", "_soundbuftime", "_quality", "_xmouse", "_ymouse"};
    auto target = [&](const GfxValue& v) -> GfxValue {
        if (v.kind == Kind::Object) return v;
        const std::string path = text(v);
        return path.empty() ? GfxValue(f.target) : resolve(path, f.target);
    };

    for (size_t i = begin; i < end;) {
        const GfxAction& a = actions[i];
        while (!withs.empty() && (a.offset >= withs.back().to || a.offset < withs.back().from)) {
            f.scope.resize(withs.back().scopes);
            withs.pop_back();
        }
        if (++steps > kSteps) throw GfxStop{"it does not end"};
        ++i;
        auto jump = [&]() -> std::optional<Outcome> {
            const size_t to = program->index(a.target);
            if (to < begin || to > end) return Outcome{Outcome::Jump, {}, to};
            i = to;
            return std::nullopt;
        };
        switch (a.code) {
            case 0x00: return {};
            case 0x04: if (auto* n = clip()) go_to(*n, n->frame + 1, false); break;
            case 0x05: if (auto* n = clip(); n && n->frame) go_to(*n, n->frame - 1, false); break;
            case 0x06: if (auto* n = clip()) n->playing = true; break;
            case 0x07: if (auto* n = clip()) n->playing = false; break;
            case 0x08: case 0x09: break;  // quality, sounds
            case 0x0A: { const double b = number(pop()); push(number(pop()) + b); break; }
            case 0x0B: { const double b = number(pop()); push(number(pop()) - b); break; }
            case 0x0C: { const double b = number(pop()); push(number(pop()) * b); break; }
            case 0x0D: { const double b = number(pop()); push(number(pop()) / b); break; }
            case 0x3F: { const double b = number(pop()); push(std::fmod(number(pop()), b)); break; }
            case 0x0E: { const double b = number(pop()); push(number(pop()) == b); break; }
            case 0x0F: { const double b = number(pop()); push(number(pop()) < b); break; }
            case 0x10: { const bool b = truth(pop()), c = truth(pop()); push(b && c); break; }
            case 0x11: { const bool b = truth(pop()), c = truth(pop()); push(b || c); break; }
            case 0x12: push(!truth(pop())); break;
            case 0x13: { const std::string b = text(pop()); push(text(pop()) == b); break; }
            case 0x14: case 0x31: push(static_cast<double>(text(pop()).size())); break;
            case 0x15: case 0x35: {
                const double count = number(pop()), from = number(pop());
                const std::string s = text(pop());
                const size_t at = std::min(s.size(), static_cast<size_t>(std::max(0.0, std::isnan(from) ? 0 : from - 1)));
                push(s.substr(at, std::isnan(count) || count < 0 ? std::string::npos : static_cast<size_t>(count)));
                break;
            }
            case 0x17: pop(); break;
            case 0x18: push(std::trunc(number(pop()))); break;
            case 0x1C: push(variable(f, text(pop()))); break;
            case 0x1D: { const GfxValue v = pop(); set_variable(f, text(pop()), v); break; }
            case 0x20: case 0x8B: {
                const GfxValue v = a.code == 0x20 ? pop() : GfxValue(a.strings.empty() ? std::string() : a.strings[0]);
                if (v.kind == Kind::String && v.text.empty()) f.target = f.home;
                else if (GfxNode* n = node_of(target(v))) f.target = static_cast<GfxClipObject*>(n->object);
                else say("tellTarget: there is no " + text(v));
                break;
            }
            case 0x21: { const std::string b = text(pop()); push(text(pop()) + b); break; }
            case 0x22: { const double p = number(pop()); const GfxValue t = target(pop()); push(p >= 0 && p < 22 ? get(t, kProperties[static_cast<size_t>(p)]) : GfxValue()); break; }
            case 0x23: { const GfxValue v = pop(); const double p = number(pop()); const GfxValue t = target(pop()); if (p >= 0 && p < 22) set(t, kProperties[static_cast<size_t>(p)], v); break; }
            case 0x24: { const GfxValue depth_of = pop(), name = pop(), from = target(pop()); call_method(from, "duplicateMovieClip", {name, number(depth_of) - 16384}); break; }
            case 0x25: call_method(target(pop()), "removeMovieClip", {}); break;
            case 0x26: say("trace: " + text(pop())); break;
            case 0x27: { pop(); const bool limits = truth(pop()); pop(); if (limits) for (int k = 0; k < 4; ++k) pop(); break; }
            case 0x28: break;
            case 0x29: { const std::string b = text(pop()); push(text(pop()) < b); break; }
            case 0x68: { const std::string b = text(pop()); push(text(pop()) > b); break; }
            case 0x2A: throw GfxThrown{pop()};
            case 0x2B: { const GfxValue v = pop(), c = pop(); push(c.kind == Kind::Object && instance_of(v, c.object) ? v : GfxValue::null()); break; }
            case 0x2C: { pop(); arguments(); break; }
            case 0x30: { const double n = number(pop()); push(n > 0 ? std::floor(n * (std::rand() / (RAND_MAX + 1.0))) : 0.0); break; }
            case 0x32: case 0x36: { const std::string s = text(pop()); push(s.empty() ? 0.0 : static_cast<double>(static_cast<uint8_t>(s[0]))); break; }
            case 0x33: case 0x37: push(std::string(1, static_cast<char>(number(pop())))); break;
            case 0x34: push(std::floor(time)); break;
            case 0x3A: { const std::string name = text(pop()); const GfxValue o = pop(); push(o.kind == Kind::Object && remove(o.object, name)); break; }
            case 0x3B: {
                const std::string name = text(pop());
                bool done = false;
                for (size_t s = f.scope.size(); s-- > 0 && !done;) done = remove(f.scope[s], name);
                push(done || (f.target && remove(f.target, name)));
                break;
            }
            case 0x3C: case 0x41: {
                const GfxValue v = a.code == 0x3C ? pop() : GfxValue();
                const std::string name = text(pop());
                GfxObject* on = nullptr;
                for (size_t s = f.scope.size(); s-- > 0 && !on;)
                    if (!dynamic_cast<GfxClipObject*>(f.scope[s]) && !f.scope[s]->proto) on = f.scope[s];  // a function's own; not a with's
                if (!on) on = f.target;
                if (on && (a.code == 0x3C || !on->props.contains(name))) put(on, name, v);
                break;
            }
            case 0x3D: {
                const std::string name = text(pop());
                const auto args = arguments();
                const GfxValue fn = variable(f, name);
                if (fn.kind == Kind::Object && dynamic_cast<GfxSuper*>(fn.object)) push(call(fn, f.self, args));
                else {
                    // In with (x) it is a method of x, if x has one of that name
                    GfxValue on = f.target ? GfxValue(f.target) : GfxValue();
                    for (size_t w = withs.size(); w-- > 0;)
                        if (withs[w].scopes < f.scope.size() && has(f.scope[withs[w].scopes], name)) { on = f.scope[withs[w].scopes]; break; }
                    push(call(fn, on, args));
                }
                break;
            }
            case 0x3E: return {Outcome::Return, pop(), 0};
            case 0x40: { const std::string name = text(pop()); const auto args = arguments(); push(create(variable(f, name), args)); break; }
            case 0x53: { const GfxValue name = pop(), on = pop(); const auto args = arguments(); push(create(name.is_undefined() || (name.kind == Kind::String && name.text.empty()) ? on : get(on, text(name)), args)); break; }
            case 0x52: {
                const GfxValue name = pop(), on = pop();
                const auto args = arguments();
                if (name.is_undefined() || (name.kind == Kind::String && name.text.empty())) {
                    const bool super = on.kind == Kind::Object && dynamic_cast<GfxSuper*>(on.object);
                    push(call(on, super ? f.self : GfxValue(f.target), args));
                } else push(call_method(on, text(name), args));
                break;
            }
            case 0x42: push(array(arguments())); break;
            case 0x43: {
                const double n = number(pop());
                std::vector<std::pair<std::string, GfxValue>> all;
                for (int k = 0; k < n && !f.stack.empty(); ++k) { GfxValue v = pop(); all.emplace_back(text(pop()), std::move(v)); }
                GfxObject* o = object();
                for (auto it = all.rbegin(); it != all.rend(); ++it) put(o, it->first, it->second);
                push(o);
                break;
            }
            case 0x44: {
                const GfxValue v = pop();
                push(v.kind == Kind::Undefined ? "undefined" : v.kind == Kind::Null ? "null" : v.kind == Kind::Bool ? "boolean" : v.kind == Kind::Number ? "number" : v.kind == Kind::String ? "string"
                     : dynamic_cast<GfxFunction*>(v.object) ? "function" : dynamic_cast<GfxClipObject*>(v.object) && node_of(v) && !node_of(v)->field() ? "movieclip" : "object");
                break;
            }
            case 0x45: { GfxNode* n = node_of(pop()); push(n ? GfxValue(path_of(*n)) : GfxValue()); break; }
            case 0x46: case 0x55: {
                const GfxValue v = a.code == 0x46 ? variable(f, text(pop())) : pop();
                push(GfxValue::null());
                if (v.kind == Kind::Object) {
                    const auto names = names_of(v.object);
                    for (auto it = names.rbegin(); it != names.rend(); ++it) push(*it);
                }
                break;
            }
            case 0x47: {
                const GfxValue b = primitive(pop()), c = primitive(pop());
                if (b.kind == Kind::String || c.kind == Kind::String) push(text(c) + text(b));
                else push(number(c) + number(b));
                break;
            }
            case 0x48: { const GfxValue b = pop(), c = pop(); push(less(c, b)); break; }
            case 0x67: { const GfxValue b = pop(), c = pop(); push(less(b, c)); break; }
            case 0x49: { const GfxValue b = pop(); push(equal(pop(), b)); break; }
            case 0x66: { const GfxValue b = pop(); push(same(pop(), b)); break; }
            case 0x4A: push(number(pop())); break;
            case 0x4B: push(text(pop())); break;
            case 0x4C: push(f.stack.empty() ? GfxValue() : f.stack.back()); break;
            case 0x4D: { GfxValue b = pop(), c = pop(); push(std::move(b)); push(std::move(c)); break; }
            case 0x4E: { const GfxValue name = pop(); const GfxValue on = pop(); push(get(on, text(name))); break; }
            case 0x4F: { const GfxValue v = pop(); const std::string name = text(pop()); set(pop(), name, v); break; }
            case 0x50: push(number(pop()) + 1); break;
            case 0x51: push(number(pop()) - 1); break;
            case 0x54: { const GfxValue c = pop(), v = pop(); push(c.kind == Kind::Object && instance_of(v, c.object)); break; }
            case 0x60: { const int32_t b = int32(number(pop())); push(static_cast<double>(int32(number(pop())) & b)); break; }
            case 0x61: { const int32_t b = int32(number(pop())); push(static_cast<double>(int32(number(pop())) | b)); break; }
            case 0x62: { const int32_t b = int32(number(pop())); push(static_cast<double>(int32(number(pop())) ^ b)); break; }
            case 0x63: { const int32_t b = int32(number(pop())) & 31; push(static_cast<double>(static_cast<int32_t>(static_cast<uint32_t>(int32(number(pop()))) << b))); break; }
            case 0x64: { const int32_t b = int32(number(pop())) & 31; push(static_cast<double>(int32(number(pop())) >> b)); break; }
            case 0x65: { const int32_t b = int32(number(pop())) & 31; push(static_cast<double>(static_cast<uint32_t>(int32(number(pop()))) >> b)); break; }
            case 0x69: {
                const GfxValue above = pop(), below = pop();
                if (above.kind == Kind::Object && below.kind == Kind::Object) {
                    GfxObject* p = make<GfxObject>(prototype_of(above.object));
                    define(p, "__constructor__", above);
                    define(p, "constructor", below);
                    define(below.object, "prototype", p);
                }
                break;
            }
            case 0x81: if (auto* n = clip()) go_to(*n, a.numbers.empty() ? size_t{0} : size_t{a.numbers[0]}, false); break;
            case 0x8C: if (auto* n = clip(); n && !a.strings.empty()) go_to(*n, GfxValue(a.strings[0]), false); break;
            case 0x9F: {
                const GfxValue to = pop();
                if (auto* n = clip()) {
                    const bool play = !a.numbers.empty() && (a.numbers[0] & 1);
                    if (to.kind == Kind::Number && a.numbers.size() > 1) go_to(*n, GfxValue(to.number + a.numbers[1]), play);
                    else go_to(*n, to, play);
                }
                break;
            }
            case 0x9E: pop(); break;  // the actions of another frame, from Flash 4
            case 0x83: case 0x9A: {
                std::string url, window;
                if (a.code == 0x83) { if (a.strings.size() > 1) { url = a.strings[0]; window = a.strings[1]; } }
                else { const GfxValue w = pop(); url = text(pop()); window = text(w); }
                if (url.starts_with("FSCommand:")) {
                    say("game: " + url.substr(10) + "(" + window + ")");
                    if (host.call) host.call(url.substr(10), {window});
                } else say("getURL " + url);
                break;
            }
            case 0x87: if (!a.numbers.empty()) { if (f.registers.size() <= a.numbers[0]) f.registers.resize(a.numbers[0] + 1); f.registers[a.numbers[0]] = f.stack.empty() ? GfxValue() : f.stack.back(); } break;
            case 0x88: f.pool = std::make_shared<const std::vector<std::string>>(a.strings); break;
            case 0x8A: case 0x8D: break;  // everything is loaded
            case 0x8E: case 0x9B: {
                auto* fn = make<GfxFunction>(function_proto);
                fn->program = program;
                fn->info = *a.function;
                fn->second = a.code == 0x8E;
                fn->begin = i;
                fn->end = program->index(a.end + fn->info.size);
                fn->scope = f.scope;
                fn->pool = f.pool;
                fn->home = f.target ? f.target : f.home;
                GfxObject* p = object();
                define(p, "constructor", fn);
                define(fn, "prototype", p);
                i = fn->end;
                if (fn->info.name.empty()) push(fn);
                else {
                    GfxObject* on = f.target;
                    for (size_t s = f.scope.size(); s-- > 0;) if (!f.scope[s]->proto) { on = f.scope[s]; break; }
                    if (on) put(on, fn->info.name, fn);
                }
                break;
            }
            case 0x8F: {
                const size_t from = i, tried = program->index(a.end + a.numbers[1]), caught = program->index(a.end + a.numbers[1] + a.numbers[2]),
                             finished = program->index(a.end + a.numbers[1] + a.numbers[2] + a.numbers[3]);
                Outcome out;
                std::optional<GfxValue> error;
                try {
                    out = run(program, from, tried, f);
                } catch (const GfxThrown& e) { error = e.value; }
                if (error && (a.numbers[0] & 1)) {
                    if (a.numbers[0] & 4) { if (f.registers.size() <= a.numbers[4]) f.registers.resize(a.numbers[4] + 1); f.registers[a.numbers[4]] = *error; }
                    else {
                        GfxObject* on = f.target;
                        for (size_t s = f.scope.size(); s-- > 0;) if (!f.scope[s]->proto) { on = f.scope[s]; break; }
                        if (on && !a.strings.empty()) put(on, a.strings[0], *error);
                    }
                    error.reset();
                    try {
                        out = run(program, tried, caught, f);
                    } catch (const GfxThrown& e) { error = e.value; }
                }
                if (a.numbers[0] & 2)
                    if (const Outcome last = run(program, caught, finished, f); last.how == Outcome::Return) return last;
                if (error) throw GfxThrown{*error};
                if (out.how == Outcome::Return) return out;
                i = out.how == Outcome::Jump ? out.to : finished;
                if (i < begin || i > end) return {Outcome::Jump, {}, i};
                break;
            }
            case 0x94: {
                const GfxValue on = pop();
                withs.push_back({a.end, a.end + (a.numbers.empty() ? 0 : a.numbers[0]), f.scope.size()});
                f.scope.push_back(on.kind == Kind::Object ? on.object : object());
                break;
            }
            case 0x96:
                for (const GfxPushValue& v : a.values) switch (v.kind) {
                    case GfxPushValue::Kind::String: push(v.text); break;
                    case GfxPushValue::Kind::Null: push(GfxValue::null()); break;
                    case GfxPushValue::Kind::Undefined: push({}); break;
                    case GfxPushValue::Kind::Register: push(v.number < static_cast<double>(f.registers.size()) ? f.registers[static_cast<size_t>(v.number)] : GfxValue()); break;
                    case GfxPushValue::Kind::Bool: push(v.number != 0); break;
                    case GfxPushValue::Kind::Constant: push(constant(v.number)); break;
                    default: push(v.number);
                }
                break;
            case 0x99: if (auto out = jump()) return *out; break;
            case 0x9D: if (truth(pop())) if (auto out = jump()) return *out; break;
            default: say("An unknown action " + std::to_string(a.code)); break;
        }
    }
    return {};
}

} // namespace lu::assets
