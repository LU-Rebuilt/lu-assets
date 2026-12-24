// gfx_player_classes.cpp — what is built into ActionScript: Object, Array, String, Math,
// MovieClip, TextField and so on, as far as the game's movies use it.

#include "scaleform/gfx/gfx_player_internal.h"

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <limits>
#include <utility>

namespace lu::assets {

namespace {
using Kind = GfxValue::Kind;
constexpr double kPi = 3.14159265358979323846;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

std::u32string letters(const std::string& s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        const size_t n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        char32_t v = n == 1 ? c : c & (0xFF >> (n + 1));
        for (size_t k = 1; k < n && i + k < s.size(); ++k) v = v << 6 | (static_cast<uint8_t>(s[i + k]) & 0x3F);
        out += v;
        i += n;
    }
    return out;
}
std::string bytes(const std::u32string& s) {
    std::string out;
    for (char32_t c : s) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | c >> 12); out += static_cast<char>(0x80 | (c >> 6 & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else { out += static_cast<char>(0xF0 | c >> 18); out += static_cast<char>(0x80 | (c >> 12 & 0x3F)); out += static_cast<char>(0x80 | (c >> 6 & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return out;
}
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string upper(std::string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c -= 32; return s; }

bool index_of(const std::string& name, size_t& out) {
    if (name.empty() || name.size() > 9 || name.find_first_not_of("0123456789") != std::string::npos || (name.size() > 1 && name[0] == '0')) return false;
    out = static_cast<size_t>(std::stoul(name));
    return true;
}
size_t clamp_index(double v, size_t n, double none) {  // from the end if negative
    if (std::isnan(v)) v = none;
    v = std::trunc(v);
    if (v < 0) v += static_cast<double>(n);
    return static_cast<size_t>(std::clamp(v, 0.0, static_cast<double>(n)));
}
GfxColor color_of(double rgb) {
    const uint32_t v = std::isfinite(rgb) ? static_cast<uint32_t>(static_cast<int64_t>(rgb)) : 0;
    return {static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 255};
}
double rgb_of(const GfxColor& c) { return c[0] * 65536.0 + c[1] * 256.0 + c[2]; }
bool is_object(const GfxValue& v) { return v.kind == Kind::Object; }
GfxArray* list_of(const GfxValue& v) { return is_object(v) ? dynamic_cast<GfxArray*>(v.object) : nullptr; }

GfxClipObject* root_object(GfxPlayer::Impl& p) { return p.root ? static_cast<GfxClipObject*>(p.root->object) : nullptr; }

// What a script draws
struct Pen { double x = 0, y = 0; bool filling = false, open = false; };
GfxShape& sheet(GfxNode& n) {
    if (n.drawn.empty()) n.drawn.emplace_back();
    return n.drawn.back();
}
void grow(GfxShape& s, double x, double y) {
    const bool drawn = s.bounds.x0 != 0 || s.bounds.y0 != 0 || s.bounds.x1 != 0 || s.bounds.y1 != 0 ||
                       std::any_of(s.layers.begin(), s.layers.end(), [](const GfxLayer& l) { return std::any_of(l.outlines.begin(), l.outlines.end(), [](const GfxOutline& o) { return !o.empty(); }); });
    if (!drawn) {
        s.bounds = {x, y, x, y};
        return;
    }
    s.bounds = {std::min(s.bounds.x0, x), std::min(s.bounds.y0, y), std::max(s.bounds.x1, x), std::max(s.bounds.y1, y)};
}
} // namespace

// ── Properties of arrays, clips and text fields ─────────────────────────────────────────────

std::optional<GfxValue> GfxPlayer::Impl::special(GfxObject* of, const std::string& name) {
    if (auto* a = dynamic_cast<GfxArray*>(of)) {
        if (name == "length") return static_cast<double>(a->items.size());
        size_t i = 0;
        if (index_of(name, i) && i < a->items.size()) return a->items[i];
        return std::nullopt;
    }
    auto* o = dynamic_cast<GfxClipObject*>(of);
    if (!o || !o->node) return std::nullopt;
    GfxNode& n = *o->node;
    auto parent_box = [&] { return moved_box(n); };
    if (name.size() > 1 && name[0] == '_') {
        if (name == "_x") return n.x;
        if (name == "_y") return n.y;
        if (name == "_xscale") return n.x_scale * 100;
        if (name == "_yscale") return n.y_scale * 100;
        if (name == "_rotation") return n.rotation * 180 / kPi;
        if (name == "_alpha") return n.color.multiply[3] * 100;
        if (name == "_visible") return n.visible;
        if (name == "_width") { const GfxBox b = parent_box(); return b.x1 - b.x0; }
        if (name == "_height") { const GfxBox b = parent_box(); return b.y1 - b.y0; }
        if (name == "_currentframe") return static_cast<double>(n.frame + 1);
        if (name == "_totalframes" || name == "_framesloaded") return static_cast<double>(n.timeline() ? n.timeline()->frames.size() : 1);
        if (name == "_name") return n.parent ? n.name : std::string();
        if (name == "_parent") return n.parent ? GfxValue(n.parent->object) : GfxValue();
        if (name == "_root") return GfxValue(root_of(&n)->object);
        if (name == "_level0") return root ? GfxValue(root->object) : GfxValue();
        if (name == "_lockroot") return n.own_root;
        if (name == "_target") {
            std::string path = path_of(n);
            path = path.size() > 7 ? path.substr(7) : ".";
            std::replace(path.begin(), path.end(), '.', '/');
            return path;
        }
        if (name == "_url") return n.movie ? n.movie->path : std::string();
        if (name == "_xmouse" || name == "_ymouse") {
            const auto back = gfx_inverse(to_root(n)).value_or(GfxMatrix{});
            return name == "_xmouse" ? back.a * mouse_x + back.c * mouse_y + back.tx : back.b * mouse_x + back.d * mouse_y + back.ty;
        }
        if (name == "_quality") return "HIGH";
    }
    if (n.field()) {
        const GfxEditText& f = *n.field();
        if (name == "text") return shown_text(n);
        if (name == "htmlText") return n.text ? n.text->text : f.text.value_or("");
        if (name == "length") return static_cast<double>(letters(shown_text(n)).size());
        if (name == "textWidth") return text_size(n).first;
        if (name == "textHeight") return text_size(n).second;
        if (name == "textColor") return rgb_of(n.text && n.text->color ? *n.text->color : f.color.value_or(GfxColor{0, 0, 0, 255}));
        if (name == "html") return n.text ? n.text->html : (f.flags & GfxEditText::Html) != 0;
        if (name == "autoSize") return n.text ? n.text->auto_size : std::string(f.flags & GfxEditText::AutoSize ? "left" : "none");
        if (name == "multiline") return n.text && n.text->multiline ? *n.text->multiline : (f.flags & GfxEditText::Multiline) != 0;
        if (name == "wordWrap") return n.text && n.text->word_wrap ? *n.text->word_wrap : (f.flags & GfxEditText::WordWrap) != 0;
        if (name == "type") return f.flags & GfxEditText::ReadOnly ? "dynamic" : "input";
        if (name == "variable") return f.variable;
        if (name == "maxscroll" || name == "scroll" || name == "bottomScroll") if (!of->props.contains(name)) return 1.0;
        if (name == "maxhscroll" || name == "hscroll") if (!of->props.contains(name)) return 0.0;
        return std::nullopt;
    }
    if (name == "transform") {
        GfxObject* t = object();
        const auto clip = [o]() -> GfxNode* { return o->node; };
        accessor(t, "matrix", [clip](GfxCall& c) -> GfxValue {
            GfxObject* m = c.p.object();
            const GfxMatrix is = clip() ? clip()->matrix() : GfxMatrix{};
            for (const auto& [k, v] : {std::pair{"a", is.a}, {"b", is.b}, {"c", is.c}, {"d", is.d}, {"tx", is.tx}, {"ty", is.ty}}) put(m, k, v);
            if (const GfxValue cls = c.p.resolve("flash.geom.Matrix", nullptr); is_object(cls)) m->proto = c.p.prototype_of(cls.object);
            return m;
        }, [clip](GfxCall& c) -> GfxValue {
            if (!clip() || !is_object(c.arg(0))) return {};
            auto v = [&](const char* k) { return c.p.number(c.p.get(c.arg(0), k)); };
            GfxPlacement p = clip()->placement;
            p.matrix = GfxMatrix{v("a"), v("b"), v("c"), v("d"), v("tx"), v("ty")};
            p.color = clip()->color;
            const GfxPlacement was = clip()->placement;
            c.p.place(*clip(), p, true);
            clip()->placement = was;
            clip()->scripted = true;
            return {};
        });
        accessor(t, "colorTransform", [clip](GfxCall& c) -> GfxValue {
            GfxObject* m = c.p.object();
            static const char* const kNames[] = {"red", "green", "blue", "alpha"};
            if (clip()) for (size_t i = 0; i < 4; ++i) {
                put(m, std::string(kNames[i]) + "Multiplier", clip()->color.multiply[i]);
                put(m, std::string(kNames[i]) + "Offset", clip()->color.add[i]);
            }
            if (const GfxValue cls = c.p.resolve("flash.geom.ColorTransform", nullptr); is_object(cls)) m->proto = c.p.prototype_of(cls.object);
            return m;
        }, [clip](GfxCall& c) -> GfxValue {
            static const char* const kNames[] = {"red", "green", "blue", "alpha"};
            if (clip() && is_object(c.arg(0))) for (size_t i = 0; i < 4; ++i) {
                const double m = c.p.number(c.p.get(c.arg(0), std::string(kNames[i]) + "Multiplier")), a = c.p.number(c.p.get(c.arg(0), std::string(kNames[i]) + "Offset"));
                clip()->color.multiply[i] = std::isnan(m) ? 1 : m;
                clip()->color.add[i] = std::isnan(a) ? 0 : a;
                clip()->scripted = true;
            }
            return {};
        });
        return GfxValue(t);
    }
    if (GfxNode* c = child(n, name)) return GfxValue(c->object);
    return std::nullopt;
}

GfxBox GfxPlayer::Impl::moved_box(const GfxNode& n) const { return n.parent ? bounds_in(n, n.parent) : bounds_in(n, nullptr); }

bool GfxPlayer::Impl::set_special(GfxObject* of, const std::string& name, const GfxValue& v) {
    if (auto* a = dynamic_cast<GfxArray*>(of)) {
        size_t i = 0;
        if (name == "length") {
            const double n = number(v);
            if (n >= 0 && n < 1e6) a->items.resize(static_cast<size_t>(n));
            return true;
        }
        if (!index_of(name, i) || i > 1000000) return false;
        if (i >= a->items.size()) a->items.resize(i + 1);
        a->items[i] = v;
        return true;
    }
    auto* o = dynamic_cast<GfxClipObject*>(of);
    if (!o || !o->node) return false;
    GfxNode& n = *o->node;
    if (name.size() > 1 && name[0] == '_') {
        double* to = nullptr;
        double value = 0;
        if (name == "_visible") {
            n.visible = truth(v.kind == Kind::String ? GfxValue(number(v)) : v);
            return true;
        }
        if (name == "_name") { n.name = text(v); return true; }
        if (name == "_lockroot") { n.own_root = truth(v); return true; }
        for (const char* fixed : {"_parent", "_currentframe", "_totalframes", "_framesloaded", "_target", "_url", "_xmouse", "_ymouse", "_quality", "_root", "_level0"})
            if (name == fixed) return true;
        if (name == "_x") to = &n.x, value = number(v);
        else if (name == "_y") to = &n.y, value = number(v);
        else if (name == "_xscale") to = &n.x_scale, value = number(v) / 100;
        else if (name == "_yscale") to = &n.y_scale, value = number(v) / 100;
        else if (name == "_rotation") to = &n.rotation, value = number(v) * kPi / 180;
        else if (name == "_alpha") to = &n.color.multiply[3], value = number(v) / 100;
        else if (name == "_width" || name == "_height") {
            const double wanted = number(v);
            if (n.field()) {  // a text field gets another box
                if (!std::isfinite(wanted)) return true;
                GfxEditText f = *n.field();
                if (name == "_width") f.bounds.x_max = f.bounds.x_min + static_cast<int32_t>(wanted * 20 / std::max(1e-6, n.x_scale));
                else f.bounds.y_max = f.bounds.y_min + static_cast<int32_t>(wanted * 20 / std::max(1e-6, n.y_scale));
                n.made_field = f;
                return true;
            }
            if (!(wanted >= 0)) return true;  // less than nothing changes nothing
            // Measured without its own scale, which can be 0
            to = name == "_width" ? &n.x_scale : &n.y_scale;
            const double was = std::exchange(*to, 1.0);
            const GfxBox b = moved_box(n);
            const double is = name == "_width" ? b.x1 - b.x0 : b.y1 - b.y0;
            *to = was;
            value = is > 0 ? wanted / is : was;
        } else return false;
        if (std::isfinite(value)) *to = value;
        n.scripted = true;
        return true;
    }
    if (n.field()) {
        if (name == "text" || name == "htmlText") {
            GfxTextState& t = text_state(n);
            t.text = v.is_undefined() && name == "text" ? std::string("undefined") : text(v);
            if (name == "text") t.html = false;
            else t.html = true;
        } else if (name == "textColor") text_state(n).color = color_of(number(v));
        else if (name == "html") text_state(n).html = truth(v);
        else if (name == "autoSize") text_state(n).auto_size = v.kind == Kind::Bool ? (truth(v) ? "left" : "none") : text(v);
        else if (name == "multiline") text_state(n).multiline = truth(v);
        else if (name == "wordWrap") text_state(n).word_wrap = truth(v);
        else return false;
        return true;
    }
    if (name == "transform") {
        const GfxValue mine = *special(of, "transform");
        for (const char* k : {"matrix", "colorTransform"})
            if (const GfxValue x = get(v, k); is_object(x)) set(mine, k, x);
        return true;
    }
    if (name == "filters") {
        put(of, name, v);
        std::vector<GfxFilter> all;
        if (auto* a = list_of(v)) for (const GfxValue& f : a->items) {
            if (!is_object(f)) continue;
            auto num = [&](const char* k, double none) { const double x = number(get(f, k)); return std::isnan(x) ? none : x; };
            GfxFilter out;
            const std::string kind = text(get(f, "_filter"));
            out.kind = kind == "shadow" ? GfxFilter::Kind::Shadow : kind == "glow" ? GfxFilter::Kind::Glow : kind == "blur" ? GfxFilter::Kind::Blur : GfxFilter::Kind::Other;
            out.color = color_of(num("color", 0));
            out.color[3] = static_cast<uint8_t>(std::lround(std::clamp(num("alpha", 1), 0.0, 1.0) * 255));
            out.blur_x = num("blurX", 4);
            out.blur_y = num("blurY", 4);
            out.strength = num("strength", 1);
            out.distance = num("distance", 0);
            out.angle = num("angle", 45) * kPi / 180;
            out.passes = static_cast<int>(std::clamp(num("quality", 1), 1.0, 15.0));
            out.inner = truth(get(f, "inner"));
            out.knockout = truth(get(f, "knockout"));
            all.push_back(out);
        }
        n.placement.filters = std::move(all);
        return true;
    }
    return false;
}

// ── Classes ─────────────────────────────────────────────────────────────────────────────────

void GfxPlayer::Impl::add_classes() {
    object_proto = make<GfxObject>(nullptr);
    function_proto = make<GfxObject>(object_proto);
    global = make<GfxObject>(object_proto);
    array_proto = object();
    string_proto = object();
    number_proto = object();
    boolean_proto = object();
    clip_proto = object();
    text_proto = object();
    button_proto = object();
    define(global, "_global", global);
    define(global, "NaN", kNaN);
    define(global, "Infinity", std::numeric_limits<double>::infinity());
    define(global, "undefined", {});

    // Object
    GfxFunction* object_class = add_class(global, "Object", [](GfxCall& c) -> GfxValue { return is_object(c.arg(0)) ? c.arg(0) : c.made ? c.self : GfxValue(c.p.object()); }, object_proto);
    method(object_class, "registerClass", [](GfxCall& c) -> GfxValue {
        const GfxMovie* m = c.p.running ? c.p.running : c.p.root ? c.p.root->movie : nullptr;
        if (is_object(c.arg(1))) c.p.registered[{m, c.p.text(c.arg(0))}] = c.arg(1).object;
        else c.p.registered.erase({m, c.p.text(c.arg(0))});
        return true;
    });
    method(object_proto, "toString", [](GfxCall& c) -> GfxValue { return is_object(c.self) && dynamic_cast<GfxFunction*>(c.self.object) ? "[type Function]" : "[object Object]"; });
    method(object_proto, "valueOf", [](GfxCall& c) -> GfxValue { return is_object(c.self) && !c.self.object->boxed.is_undefined() ? c.self.object->boxed : c.self; });
    method(object_proto, "hasOwnProperty", [](GfxCall& c) -> GfxValue { const std::string n = c.p.text(c.arg(0)); return is_object(c.self) && (c.p.special(c.self.object, n) || c.self.object->props.contains(n)); });
    method(object_proto, "isPropertyEnumerable", [](GfxCall& c) -> GfxValue { const auto it = is_object(c.self) ? c.self.object->props.find(c.p.text(c.arg(0))) : decltype(c.self.object->props.end()){}; return is_object(c.self) && it != c.self.object->props.end() && !it->second.hidden; });
    method(object_proto, "isPrototypeOf", [](GfxCall& c) -> GfxValue { for (GfxObject* o = is_object(c.arg(0)) ? c.arg(0).object->proto : nullptr; o; o = o->proto) if (is_object(c.self) && o == c.self.object) return true; return false; });
    method(object_proto, "addProperty", [](GfxCall& c) -> GfxValue {
        if (!is_object(c.self) || !is_object(c.arg(1))) return false;
        const std::string n = c.p.text(c.arg(0));
        put(c.self.object, n, {});
        GfxProperty& p = c.self.object->props[n];
        p.getter = c.arg(1).object;
        p.setter = is_object(c.arg(2)) ? c.arg(2).object : nullptr;
        return true;
    });
    method(object_proto, "watch", [](GfxCall&) -> GfxValue { return false; });
    method(object_proto, "unwatch", [](GfxCall&) -> GfxValue { return false; });

    // Function
    add_class(global, "Function", [](GfxCall&) -> GfxValue { return {}; }, function_proto);
    method(function_proto, "call", [](GfxCall& c) -> GfxValue { return c.p.call(c.self, c.arg(0), c.args.empty() ? std::vector<GfxValue>{} : std::vector<GfxValue>(c.args.begin() + 1, c.args.end())); });
    method(function_proto, "apply", [](GfxCall& c) -> GfxValue { const auto* a = list_of(c.arg(1)); return c.p.call(c.self, c.arg(0), a ? a->items : std::vector<GfxValue>{}); });

    method(global, "ASSetPropFlags", [](GfxCall& c) -> GfxValue {
        if (!is_object(c.arg(0))) return {};
        GfxObject* o = c.arg(0).object;
        std::vector<std::string> names;
        if (auto* a = list_of(c.arg(1))) for (const auto& v : a->items) names.push_back(c.p.text(v));
        else if (c.arg(1).kind == Kind::String) {
            std::string all = c.arg(1).text;
            for (size_t i = 0; i <= all.size();) { const size_t e = std::min(all.find(',', i), all.size()); names.push_back(all.substr(i, e - i)); i = e + 1; }
        } else names = o->order;
        const int on = static_cast<int>(c.p.number(c.arg(2))), off = c.args.size() > 3 ? static_cast<int>(c.p.number(c.arg(3))) : 0;
        for (const auto& n : names) if (const auto it = o->props.find(n); it != o->props.end()) {
            if (off & 1) it->second.hidden = false;
            if (on & 1) it->second.hidden = true;
            if (off & 4) it->second.fixed = false;
            if (on & 4) it->second.fixed = true;
        }
        return {};
    });

    // Boolean, Number, String
    add_class(global, "Boolean", [](GfxCall& c) -> GfxValue { if (c.made && is_object(c.self)) { c.self.object->boxed = truth(c.arg(0)); return c.self; } return truth(c.arg(0)); }, boolean_proto);
    method(boolean_proto, "toString", [](GfxCall& c) -> GfxValue { return c.p.text(is_object(c.self) ? c.self.object->boxed : c.self); });
    GfxFunction* number_class = add_class(global, "Number", [](GfxCall& c) -> GfxValue { const double v = c.args.empty() ? 0 : c.p.number(c.arg(0)); if (c.made && is_object(c.self)) { c.self.object->boxed = v; return c.self; } return v; }, number_proto);
    define(number_class, "MAX_VALUE", std::numeric_limits<double>::max());
    define(number_class, "MIN_VALUE", std::numeric_limits<double>::denorm_min());
    define(number_class, "NaN", kNaN);
    define(number_class, "POSITIVE_INFINITY", std::numeric_limits<double>::infinity());
    define(number_class, "NEGATIVE_INFINITY", -std::numeric_limits<double>::infinity());
    method(number_proto, "toString", [](GfxCall& c) -> GfxValue { return number_text(c.p.number(is_object(c.self) ? c.self.object->boxed : c.self), c.args.empty() ? 10 : static_cast<int>(c.p.number(c.arg(0)))); });
    GfxFunction* string_class = add_class(global, "String", [](GfxCall& c) -> GfxValue { std::string v = c.args.empty() ? std::string() : c.p.text(c.arg(0)); if (c.made && is_object(c.self)) { c.self.object->boxed = v; return c.self; } return v; }, string_proto);
    method(string_class, "fromCharCode", [](GfxCall& c) -> GfxValue { std::u32string out; for (const auto& v : c.args) out += static_cast<char32_t>(std::max(0.0, c.p.number(v))); return bytes(out); });
    auto str = [this](const char* name, std::function<GfxValue(GfxCall&, const std::u32string&)> f) {
        method(string_proto, name, [f = std::move(f)](GfxCall& c) { return f(c, letters(c.p.text(is_object(c.self) && !c.self.object->boxed.is_undefined() ? c.self.object->boxed : c.self))); });
    };
    str("toString", [](GfxCall&, const auto& s) { return bytes(s); });
    str("valueOf", [](GfxCall&, const auto& s) { return bytes(s); });
    str("charAt", [](GfxCall& c, const auto& s) -> GfxValue { const double i = c.p.number(c.arg(0)); return i >= 0 && i < static_cast<double>(s.size()) ? bytes(s.substr(static_cast<size_t>(i), 1)) : std::string(); });
    str("charCodeAt", [](GfxCall& c, const auto& s) -> GfxValue { const double i = c.p.number(c.arg(0)); return i >= 0 && i < static_cast<double>(s.size()) ? static_cast<double>(s[static_cast<size_t>(i)]) : kNaN; });
    str("indexOf", [](GfxCall& c, const auto& s) -> GfxValue { const size_t at = s.find(letters(c.p.text(c.arg(0))), clamp_index(c.p.number(c.arg(1)), s.size(), 0)); return at == std::u32string::npos ? -1.0 : static_cast<double>(at); });
    str("lastIndexOf", [](GfxCall& c, const auto& s) -> GfxValue { const size_t at = s.rfind(letters(c.p.text(c.arg(0))), c.args.size() > 1 ? clamp_index(c.p.number(c.arg(1)), s.size(), 0) : std::u32string::npos); return at == std::u32string::npos ? -1.0 : static_cast<double>(at); });
    str("substr", [](GfxCall& c, const auto& s) -> GfxValue { const size_t from = clamp_index(c.p.number(c.arg(0)), s.size(), 0); const double n = c.args.size() > 1 ? c.p.number(c.arg(1)) : 1e9; return bytes(s.substr(from, n <= 0 ? 0 : static_cast<size_t>(std::isnan(n) ? 0 : n))); });
    str("substring", [](GfxCall& c, const auto& s) -> GfxValue {
        auto at = [&](size_t i, double none) { const double v = c.args.size() > i ? c.p.number(c.arg(i)) : none; return static_cast<size_t>(std::clamp(std::isnan(v) ? 0 : v, 0.0, static_cast<double>(s.size()))); };
        size_t a = at(0, 0), b = at(1, 1e9);
        if (a > b) std::swap(a, b);
        return bytes(s.substr(a, b - a));
    });
    str("slice", [](GfxCall& c, const auto& s) -> GfxValue { const size_t a = clamp_index(c.p.number(c.arg(0)), s.size(), 0), b = c.args.size() > 1 ? clamp_index(c.p.number(c.arg(1)), s.size(), 0) : s.size(); return a < b ? bytes(s.substr(a, b - a)) : std::string(); });
    str("concat", [](GfxCall& c, const auto& s) -> GfxValue { std::string out = bytes(s); for (const auto& v : c.args) out += c.p.text(v); return out; });
    str("toLowerCase", [](GfxCall&, const auto& s) -> GfxValue { return lower(bytes(s)); });
    str("toUpperCase", [](GfxCall&, const auto& s) -> GfxValue { return upper(bytes(s)); });
    str("split", [](GfxCall& c, const auto& s) -> GfxValue {
        std::vector<GfxValue> out;
        const std::u32string by = letters(c.p.text(c.arg(0)));
        if (c.args.empty()) out.push_back(bytes(s));
        else if (by.empty()) for (char32_t ch : s) out.push_back(bytes(std::u32string(1, ch)));
        else for (size_t i = 0;;) { const size_t e = s.find(by, i); out.push_back(bytes(s.substr(i, e == std::u32string::npos ? e : e - i))); if (e == std::u32string::npos) break; i = e + by.size(); }
        return c.p.array(std::move(out));
    });

    // Array
    GfxFunction* array_class = add_class(global, "Array", [](GfxCall& c) -> GfxValue {
        GfxArray* a = c.made ? list_of(c.self) : c.p.array();
        if (!a) a = c.p.array();
        if (c.args.size() == 1 && c.arg(0).kind == Kind::Number) a->items.resize(static_cast<size_t>(std::clamp(c.arg(0).number, 0.0, 1e6)));
        else a->items = c.args;
        return a;
    }, array_proto);
    for (const auto& [n, v] : {std::pair{"CASEINSENSITIVE", 1}, {"DESCENDING", 2}, {"UNIQUESORT", 4}, {"RETURNINDEXEDARRAY", 8}, {"NUMERIC", 16}}) define(array_class, n, v);
    auto arr = [this](const char* name, std::function<GfxValue(GfxCall&, std::vector<GfxValue>&)> f) {
        method(array_proto, name, [f = std::move(f)](GfxCall& c) -> GfxValue { auto* a = list_of(c.self); return a ? f(c, a->items) : GfxValue(); });
    };
    arr("push", [](GfxCall& c, auto& l) -> GfxValue { l.insert(l.end(), c.args.begin(), c.args.end()); return static_cast<double>(l.size()); });
    arr("pop", [](GfxCall&, auto& l) -> GfxValue { if (l.empty()) return {}; GfxValue v = l.back(); l.pop_back(); return v; });
    arr("shift", [](GfxCall&, auto& l) -> GfxValue { if (l.empty()) return {}; GfxValue v = l.front(); l.erase(l.begin()); return v; });
    arr("unshift", [](GfxCall& c, auto& l) -> GfxValue { l.insert(l.begin(), c.args.begin(), c.args.end()); return static_cast<double>(l.size()); });
    arr("reverse", [](GfxCall& c, auto& l) -> GfxValue { std::reverse(l.begin(), l.end()); return c.self; });
    arr("concat", [](GfxCall& c, auto& l) -> GfxValue { auto out = l; for (const auto& v : c.args) if (auto* a = list_of(v)) out.insert(out.end(), a->items.begin(), a->items.end()); else out.push_back(v); return c.p.array(std::move(out)); });
    arr("join", [](GfxCall& c, auto& l) -> GfxValue { const std::string by = c.args.empty() ? "," : c.p.text(c.arg(0)); std::string out; for (size_t i = 0; i < l.size(); ++i) out += (i ? by : "") + c.p.text(l[i]); return out; });
    arr("toString", [](GfxCall& c, auto& l) -> GfxValue { std::string out; for (size_t i = 0; i < l.size(); ++i) out += (i ? "," : "") + c.p.text(l[i]); return out; });
    arr("slice", [](GfxCall& c, auto& l) -> GfxValue { const size_t a = clamp_index(c.p.number(c.arg(0)), l.size(), 0), b = c.args.size() > 1 ? clamp_index(c.p.number(c.arg(1)), l.size(), 0) : l.size(); return c.p.array(a < b ? std::vector<GfxValue>(l.begin() + static_cast<ptrdiff_t>(a), l.begin() + static_cast<ptrdiff_t>(b)) : std::vector<GfxValue>{}); });
    arr("splice", [](GfxCall& c, auto& l) -> GfxValue {
        const size_t a = clamp_index(c.p.number(c.arg(0)), l.size(), 0);
        const double want = c.args.size() > 1 ? c.p.number(c.arg(1)) : 1e9;
        const size_t n = std::min(l.size() - a, static_cast<size_t>(std::max(0.0, std::isnan(want) ? 0 : want)));
        const auto at = l.begin() + static_cast<ptrdiff_t>(a);
        std::vector<GfxValue> out(at, at + static_cast<ptrdiff_t>(n));
        l.erase(at, at + static_cast<ptrdiff_t>(n));
        if (c.args.size() > 2) l.insert(l.begin() + static_cast<ptrdiff_t>(a), c.args.begin() + 2, c.args.end());
        return c.p.array(std::move(out));
    });
    auto sort = [](GfxCall& c, std::vector<GfxValue>& l, const GfxValue& how, const std::function<GfxValue(const GfxValue&)>& key) -> GfxValue {
        const int flags = how.kind == Kind::Number ? static_cast<int>(how.number) : 0;
        auto less = [&](const GfxValue& a, const GfxValue& b) {
            if (is_object(how) && dynamic_cast<GfxFunction*>(how.object)) return c.p.number(c.p.call(how, {}, {a, b})) < 0;
            const GfxValue x = key(a), y = key(b);
            int r;
            if (flags & 16) { const double p = c.p.number(x), q = c.p.number(y); r = p < q ? -1 : p > q; }
            else { std::string p = c.p.text(x), q = c.p.text(y); if (flags & 1) { p = lower(p); q = lower(q); } r = p.compare(q); }
            return flags & 2 ? r > 0 : r < 0;
        };
        // A script's own order may contradict itself, so no std::sort
        for (size_t i = 1; i < l.size(); ++i)
            for (size_t j = i; j > 0 && less(l[j], l[j - 1]); --j) std::swap(l[j], l[j - 1]);
        return c.self;
    };
    arr("sort", [sort](GfxCall& c, auto& l) { const GfxValue how = is_object(c.arg(0)) || c.args.size() < 2 ? c.arg(0) : c.arg(1); return sort(c, l, how, [](const GfxValue& v) { return v; }); });
    arr("sortOn", [sort](GfxCall& c, auto& l) {
        const GfxValue field = list_of(c.arg(0)) && !list_of(c.arg(0))->items.empty() ? list_of(c.arg(0))->items[0] : c.arg(0), how = list_of(c.arg(1)) && !list_of(c.arg(1))->items.empty() ? list_of(c.arg(1))->items[0] : c.arg(1);
        const std::string name = c.p.text(field);
        return sort(c, l, how, [&c, name](const GfxValue& v) { return c.p.get(v, name); });
    });

    // Math
    GfxObject* math = object();
    define(global, "Math", math);
    for (const auto& [n, v] : {std::pair{"PI", kPi}, {"E", 2.718281828459045}, {"LN2", 0.6931471805599453}, {"LN10", 2.302585092994046}, {"LOG2E", 1.4426950408889634}, {"LOG10E", 0.4342944819032518}, {"SQRT2", 1.4142135623730951}, {"SQRT1_2", 0.7071067811865476}}) define(math, n, v);
    using One = double (*)(double);
    for (const auto& [n, f] : {std::pair<const char*, One>{"abs", std::fabs}, {"sin", std::sin}, {"cos", std::cos}, {"tan", std::tan}, {"asin", std::asin}, {"acos", std::acos}, {"atan", std::atan}, {"sqrt", std::sqrt}, {"exp", std::exp}, {"log", std::log},
                               {"floor", std::floor}, {"ceil", std::ceil}, {"round", [](double v) { return std::floor(v + 0.5); }}})
        method(math, n, [f](GfxCall& c) -> GfxValue { return f(c.p.number(c.arg(0))); });
    method(math, "atan2", [](GfxCall& c) -> GfxValue { return std::atan2(c.p.number(c.arg(0)), c.p.number(c.arg(1))); });
    method(math, "pow", [](GfxCall& c) -> GfxValue { return std::pow(c.p.number(c.arg(0)), c.p.number(c.arg(1))); });
    method(math, "random", [](GfxCall&) -> GfxValue { return std::rand() / (RAND_MAX + 1.0); });
    method(math, "max", [](GfxCall& c) -> GfxValue { double v = -std::numeric_limits<double>::infinity(); for (const auto& a : c.args) { const double x = c.p.number(a); if (std::isnan(x)) return kNaN; v = std::max(v, x); } return v; });
    method(math, "min", [](GfxCall& c) -> GfxValue { double v = std::numeric_limits<double>::infinity(); for (const auto& a : c.args) { const double x = c.p.number(a); if (std::isnan(x)) return kNaN; v = std::min(v, x); } return v; });

    method(global, "parseInt", [](GfxCall& c) -> GfxValue {
        std::string s = c.p.text(c.arg(0));
        s.erase(0, std::min(s.find_first_not_of(" \t\r\n"), s.size()));
        int radix = c.args.size() > 1 ? static_cast<int>(c.p.number(c.arg(1))) : 10;
        const bool minus = !s.empty() && s[0] == '-';
        size_t i = minus || (!s.empty() && s[0] == '+');
        if (s.size() > i + 1 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X') && (c.args.size() < 2 || radix == 16)) { radix = 16; i += 2; }
        double v = 0;
        const size_t from = i;
        for (; i < s.size(); ++i) {
            const char ch = s[i];
            const int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'z' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'Z' ? ch - 'A' + 10 : 99;
            if (d >= radix) break;
            v = v * radix + d;
        }
        return i == from ? kNaN : minus ? -v : v;
    });
    method(global, "parseFloat", [](GfxCall& c) -> GfxValue { const std::string s = c.p.text(c.arg(0)); char* end = nullptr; const double v = std::strtod(s.c_str(), &end); return end == s.c_str() ? kNaN : v; });
    method(global, "isNaN", [](GfxCall& c) -> GfxValue { return std::isnan(c.p.number(c.arg(0))); });
    method(global, "isFinite", [](GfxCall& c) -> GfxValue { return std::isfinite(c.p.number(c.arg(0))); });
    method(global, "getTimer", [](GfxCall& c) -> GfxValue { return std::floor(c.p.time); });
    method(global, "trace", [](GfxCall& c) -> GfxValue { c.p.say("trace: " + c.p.text(c.arg(0))); return {}; });
    method(global, "fscommand", [](GfxCall& c) -> GfxValue { c.p.say("game: " + c.p.text(c.arg(0)) + "(" + c.p.text(c.arg(1)) + ")"); if (c.p.host.call) c.p.host.call(c.p.text(c.arg(0)), {c.arg(1)}); return {}; });
    method(global, "updateAfterEvent", [](GfxCall&) -> GfxValue { return {}; });
    method(global, "escape", [](GfxCall& c) -> GfxValue { return c.p.text(c.arg(0)); });
    method(global, "unescape", [](GfxCall& c) -> GfxValue { return c.p.text(c.arg(0)); });
    for (const bool once : {false, true}) method(global, once ? "setTimeout" : "setInterval", [once](GfxCall& c) -> GfxValue {
        // (function, time, ...) or (object, "method", time, ...)
        const bool on_object = c.arg(1).kind == Kind::String && is_object(c.arg(0)) && !dynamic_cast<GfxFunction*>(c.arg(0).object);
        const size_t t = on_object ? 2 : 1;
        const double ms = c.p.number(c.arg(t));
        if (!is_object(c.arg(0)) || std::isnan(ms) || c.p.timers.size() > 1000) return {};
        c.p.timers.push_back({c.p.next_timer, c.p.time + ms, ms, c.arg(0), on_object ? c.arg(1).text : std::string(), c.args.size() > t + 1 ? std::vector<GfxValue>(c.args.begin() + static_cast<ptrdiff_t>(t) + 1, c.args.end()) : std::vector<GfxValue>{}, once});
        return c.p.next_timer++;
    });
    for (const char* n : {"clearInterval", "clearTimeout"}) method(global, n, [](GfxCall& c) -> GfxValue { const double id = c.p.number(c.arg(0)); std::erase_if(c.p.timers, [&](const Timer& t) { return t.id == id; }); return {}; });

    // Date
    GfxObject* date = object();
    GfxFunction* date_class = add_class(global, "Date", [](GfxCall& c) -> GfxValue {
        double ms = static_cast<double>(std::time(nullptr)) * 1000;
        if (c.args.size() == 1) ms = c.p.number(c.arg(0));
        else if (c.args.size() > 1) {
            std::tm t{};
            t.tm_year = static_cast<int>(c.p.number(c.arg(0)));
            if (t.tm_year > 1900) t.tm_year -= 1900;
            t.tm_mon = static_cast<int>(c.p.number(c.arg(1)));
            auto part = [&](size_t i, int none) { return c.args.size() > i ? static_cast<int>(c.p.number(c.arg(i))) : none; };
            t.tm_mday = part(2, 1); t.tm_hour = part(3, 0); t.tm_min = part(4, 0); t.tm_sec = part(5, 0); t.tm_isdst = -1;
            ms = static_cast<double>(std::mktime(&t)) * 1000;
        }
        if (is_object(c.self)) c.self.object->boxed = ms;
        return c.self;
    }, date);
    (void)date_class;
    static const std::pair<const char*, int (*)(const std::tm&)> kDate[] = {{"getFullYear", [](const std::tm& t) { return t.tm_year + 1900; }}, {"getMonth", [](const std::tm& t) { return t.tm_mon; }}, {"getDate", [](const std::tm& t) { return t.tm_mday; }},
        {"getDay", [](const std::tm& t) { return t.tm_wday; }}, {"getHours", [](const std::tm& t) { return t.tm_hour; }}, {"getMinutes", [](const std::tm& t) { return t.tm_min; }}, {"getSeconds", [](const std::tm& t) { return t.tm_sec; }}};
    for (const auto& [n, f] : kDate) method(date, n, [f](GfxCall& c) -> GfxValue { const std::time_t t = is_object(c.self) ? static_cast<std::time_t>(c.p.number(c.self.object->boxed) / 1000) : 0; const std::tm* l = std::localtime(&t); return l ? GfxValue(f(*l)) : GfxValue(); });
    method(date, "getTime", [](GfxCall& c) -> GfxValue { return is_object(c.self) ? c.self.object->boxed : GfxValue(); });
    method(date, "getMilliseconds", [](GfxCall&) -> GfxValue { return 0.0; });

    // Things that tell listeners
    GfxObject* broadcaster = object();
    define(global, "AsBroadcaster", broadcaster);
    auto listens = [this](GfxObject* o) {
        define(o, "_listeners", array());
        method(o, "addListener", [](GfxCall& c) -> GfxValue { auto* a = list_of(c.p.get(c.self, "_listeners")); if (!a) return false; std::erase_if(a->items, [&](const GfxValue& v) { return same(v, c.arg(0)); }); a->items.push_back(c.arg(0)); return true; });
        method(o, "removeListener", [](GfxCall& c) -> GfxValue { auto* a = list_of(c.p.get(c.self, "_listeners")); return a && std::erase_if(a->items, [&](const GfxValue& v) { return same(v, c.arg(0)); }) > 0; });
        method(o, "broadcastMessage", [](GfxCall& c) -> GfxValue { if (!c.args.empty()) c.p.broadcast(c.self, c.p.text(c.arg(0)), {c.args.begin() + 1, c.args.end()}); return {}; });
    };
    method(broadcaster, "initialize", [listens](GfxCall& c) -> GfxValue { if (is_object(c.arg(0))) listens(c.arg(0).object); return {}; });
    GfxObject *mouse = object(), *key = object(), *stage = object(), *selection = object();
    for (auto* o : {mouse, key, stage, selection}) listens(o);
    define(global, "Mouse", mouse);
    define(global, "Key", key);
    define(global, "Stage", stage);
    define(global, "Selection", selection);
    for (const char* n : {"show", "hide", "setCursorType"}) method(mouse, n, [](GfxCall&) -> GfxValue { return 1; });
    method(mouse, "getTopMostEntity", [](GfxCall& c) -> GfxValue { return c.p.over ? GfxValue(c.p.over) : GfxValue(); });
    for (const auto& [n, v] : {std::pair{"BACKSPACE", 8}, {"TAB", 9}, {"ENTER", 13}, {"SHIFT", 16}, {"CONTROL", 17}, {"CAPSLOCK", 20}, {"ESCAPE", 27}, {"SPACE", 32}, {"PGUP", 33}, {"PGDN", 34}, {"END", 35}, {"HOME", 36}, {"LEFT", 37}, {"UP", 38}, {"RIGHT", 39}, {"DOWN", 40}, {"INSERT", 45}, {"DELETEKEY", 46}}) define(key, n, v);
    for (const char* n : {"isDown", "isToggled"}) method(key, n, [](GfxCall&) -> GfxValue { return false; });
    for (const char* n : {"getCode", "getAscii"}) method(key, n, [](GfxCall&) -> GfxValue { return 0; });
    auto stage_box = [](GfxCall& c) { return c.p.stage(); };
    accessor(stage, "width", [stage_box](GfxCall& c) -> GfxValue { const GfxBox b = stage_box(c); return b.x1 - b.x0; }, nullptr);
    accessor(stage, "height", [stage_box](GfxCall& c) -> GfxValue { const GfxBox b = stage_box(c); return b.y1 - b.y0; }, nullptr);
    accessor(stage, "visibleRect", [stage_box](GfxCall& c) -> GfxValue { const GfxBox b = stage_box(c); GfxObject* o = c.p.object(); put(o, "x", b.x0); put(o, "y", b.y0); put(o, "width", b.x1 - b.x0); put(o, "height", b.y1 - b.y0); return o; }, nullptr);
    put(stage, "scaleMode", "showAll");
    put(stage, "align", "");
    method(selection, "getFocus", [](GfxCall& c) -> GfxValue { GfxNode* n = node_of(c.p.focus); return n ? GfxValue(path_of(*n)) : GfxValue::null(); });
    method(selection, "setFocus", [](GfxCall& c) -> GfxValue { const GfxValue was = c.p.focus; c.p.focus = is_object(c.arg(0)) ? c.arg(0) : c.arg(0).kind == Kind::String ? c.p.resolve(c.arg(0).text, nullptr) : GfxValue::null(); if (!same(was, c.p.focus)) c.p.broadcast(c.self, "onSetFocus", {was, c.p.focus}); return true; });
    for (const char* n : {"getBeginIndex", "getEndIndex", "getCaretIndex"}) method(selection, n, [](GfxCall&) -> GfxValue { return -1; });
    method(selection, "setSelection", [](GfxCall&) -> GfxValue { return {}; });

    add_clip_classes();
}

// XML and XMLNode, to read. Nodes are plain objects: nodeName, nodeType (1 element, 3 text),
// nodeValue, attributes, childNodes, firstChild, lastChild, nextSibling, previousSibling, parentNode.
void GfxPlayer::Impl::add_xml_classes() {
    xml_proto = object();
    add_class(global, "XMLNode", [](GfxCall& c) -> GfxValue {
        if (!c.made && is_object(c.arg(0))) return c.arg(0);  // XMLNode(x) says what x is
        if (is_object(c.self)) { put(c.self.object, "nodeType", c.arg(0)); put(c.self.object, "nodeValue", c.arg(1)); put(c.self.object, "childNodes", c.p.array()); }
        return c.self;
    }, xml_proto);
    method(xml_proto, "hasChildNodes", [](GfxCall& c) -> GfxValue { auto* a = list_of(c.p.get(c.self, "childNodes")); return a && !a->items.empty(); });

    // Fills `into` with what is in the text. false: it is no XML
    const auto parse = [](Impl& p, GfxObject* into, const std::string& text) {
        pugi::xml_document doc;
        const bool blanks = !truth(p.get(GfxValue(into), "ignoreWhite"));
        const auto result = doc.load_buffer(text.data(), text.size(), pugi::parse_default | (blanks ? pugi::parse_ws_pcdata : 0u));
        const auto fill = [&](const auto& self, const pugi::xml_node& from, GfxObject* to) -> void {
            GfxArray* list = p.array();
            put(to, "childNodes", list);
            GfxObject* last = nullptr;
            for (const pugi::xml_node& n : from.children()) {
                const bool element = n.type() == pugi::node_element;
                if (!element && n.type() != pugi::node_pcdata && n.type() != pugi::node_cdata) continue;
                GfxObject* o = p.make<GfxObject>(p.xml_proto);
                put(o, "nodeType", element ? 1 : 3);
                put(o, "nodeName", element ? GfxValue(std::string(n.name())) : GfxValue::null());
                put(o, "nodeValue", element ? GfxValue::null() : GfxValue(std::string(n.value())));
                put(o, "parentNode", to);
                put(o, "previousSibling", last ? GfxValue(last) : GfxValue::null());
                put(o, "nextSibling", GfxValue::null());
                if (last) put(last, "nextSibling", o);
                GfxObject* attributes = p.object();
                for (const auto& a : n.attributes()) put(attributes, a.name(), std::string(a.value()));
                put(o, "attributes", attributes);
                if (element) self(self, n, o);
                else { put(o, "childNodes", p.array()); put(o, "firstChild", GfxValue::null()); put(o, "lastChild", GfxValue::null()); }
                list->items.push_back(o);
                last = o;
            }
            put(to, "firstChild", list->items.empty() ? GfxValue::null() : list->items.front());
            put(to, "lastChild", list->items.empty() ? GfxValue::null() : list->items.back());
        };
        fill(fill, doc, into);
        put(into, "status", result ? 0 : -9);
        return static_cast<bool>(result);
    };
    GfxObject* proto = make<GfxObject>(xml_proto);
    add_class(global, "XML", [parse](GfxCall& c) -> GfxValue { if (is_object(c.self)) parse(c.p, c.self.object, c.args.empty() ? std::string() : c.p.text(c.arg(0))); return c.self; }, proto);
    method(proto, "parseXML", [parse](GfxCall& c) -> GfxValue { if (is_object(c.self)) parse(c.p, c.self.object, c.p.text(c.arg(0))); return {}; });
    method(proto, "load", [parse](GfxCall& c) -> GfxValue {
        const std::string name = c.p.text(c.arg(0));
        const auto file = c.p.host.load ? c.p.host.load(name, c.p.root && c.p.root->movie ? c.p.root->movie->path : std::string()) : std::nullopt;
        if (!file) c.p.say("There is no file " + name);
        Impl* p = &c.p;
        const GfxValue self = c.self;
        p->queue.push_back({nullptr, [p, self, parse, file] {
            bool done = false;
            if (file && is_object(self)) done = parse(*p, self.object, std::string(file->bytes.begin(), file->bytes.end()));
            if (is_object(self)) put(self.object, "loaded", done);
            p->call_method(self, "onLoad", {done});
        }});
        return file.has_value();
    });
    for (const char* n : {"send", "sendAndLoad"}) method(proto, n, [](GfxCall&) -> GfxValue { return {}; });
}

void GfxPlayer::Impl::add_clip_classes() {
    auto clip = [this](GfxObject* on, const char* name, std::function<GfxValue(GfxCall&, GfxNode&)> f) {
        method(on, name, [f = std::move(f)](GfxCall& c) -> GfxValue { GfxNode* n = node_of(c.self); return n ? f(c, *n) : GfxValue(); });
    };
    add_class(global, "MovieClip", [](GfxCall& c) -> GfxValue { return c.self; }, clip_proto);
    add_class(global, "Button", [](GfxCall& c) -> GfxValue { return c.self; }, button_proto);
    add_class(global, "TextField", [](GfxCall& c) -> GfxValue { return c.self; }, text_proto);
    for (GfxObject* on : {clip_proto, button_proto, text_proto}) {
        put(on, "enabled", true);
        on->props["enabled"].hidden = true;
        clip(on, "toString", [](GfxCall&, GfxNode& n) -> GfxValue { return path_of(n); });
        clip(on, "getDepth", [](GfxCall&, GfxNode& n) -> GfxValue { return n.depth; });
        clip(on, "removeMovieClip", [](GfxCall& c, GfxNode& n) -> GfxValue { if (n.depth >= 0) c.p.remove(n); return {}; });
        clip(on, "removeTextField", [](GfxCall& c, GfxNode& n) -> GfxValue { if (n.depth >= 0) c.p.remove(n); return {}; });
        clip(on, "swapDepths", [](GfxCall& c, GfxNode& n) -> GfxValue {
            if (!n.parent) return {};
            GfxNode* other = node_of(c.arg(0));
            const double to = other ? other->depth : c.p.number(c.arg(0));
            if (std::isnan(to) || to == n.depth || (other && other->parent != n.parent)) return {};
            auto& all = n.parent->children;
            const int from = n.depth, at = static_cast<int>(to);
            auto mine = std::move(all[from]);
            all.erase(from);
            if (const auto it = all.find(at); it != all.end()) {
                auto theirs = std::move(it->second);
                all.erase(it);
                theirs->depth = from;
                all[from] = std::move(theirs);
            }
            mine->depth = at;
            all[at] = std::move(mine);
            return {};
        });
        for (const bool down : {true, false}) clip(on, down ? "localToGlobal" : "globalToLocal", [down](GfxCall& c, GfxNode& n) -> GfxValue {
            std::optional<GfxMatrix> m = to_root(n);
            if (!down) m = gfx_inverse(*m);
            if (!m || !is_object(c.arg(0))) return {};
            const double x = c.p.number(c.p.get(c.arg(0), "x")), y = c.p.number(c.p.get(c.arg(0), "y"));
            c.p.set(c.arg(0), "x", m->a * x + m->c * y + m->tx);
            c.p.set(c.arg(0), "y", m->b * x + m->d * y + m->ty);
            return {};
        });
        for (const char* name : {"getBounds", "getRect"}) clip(on, name, [](GfxCall& c, GfxNode& n) -> GfxValue {
            const GfxNode* space = node_of(c.arg(0));
            const GfxBox b = c.p.bounds_in(n, space ? space : &n);
            GfxObject* o = c.p.object();
            put(o, "xMin", b.x0); put(o, "xMax", b.x1); put(o, "yMin", b.y0); put(o, "yMax", b.y1);
            return o;
        });
        clip(on, "hitTest", [](GfxCall& c, GfxNode& n) -> GfxValue {
            const GfxBox b = c.p.bounds_in(n, nullptr);
            if (const GfxNode* o = node_of(c.arg(0))) { const GfxBox d = c.p.bounds_in(*o, nullptr); return b.x0 < d.x1 && d.x0 < b.x1 && b.y0 < d.y1 && d.y0 < b.y1; }
            const double x = c.p.number(c.arg(0)), y = c.p.number(c.arg(1));
            return x >= b.x0 && x < b.x1 && y >= b.y0 && y < b.y1;
        });
    }
    clip(clip_proto, "play", [](GfxCall&, GfxNode& n) -> GfxValue { n.playing = true; return {}; });
    clip(clip_proto, "stop", [](GfxCall&, GfxNode& n) -> GfxValue { n.playing = false; return {}; });
    clip(clip_proto, "gotoAndPlay", [](GfxCall& c, GfxNode& n) -> GfxValue { c.p.go_to(n, c.arg(0), true); return {}; });
    clip(clip_proto, "gotoAndStop", [](GfxCall& c, GfxNode& n) -> GfxValue { c.p.go_to(n, c.arg(0), false); return {}; });
    clip(clip_proto, "nextFrame", [](GfxCall& c, GfxNode& n) -> GfxValue { c.p.go_to(n, n.frame + 1, false); return {}; });
    clip(clip_proto, "prevFrame", [](GfxCall& c, GfxNode& n) -> GfxValue { c.p.go_to(n, n.frame ? n.frame - 1 : 0, false); return {}; });
    clip(clip_proto, "getNextHighestDepth", [](GfxCall& c, GfxNode& n) -> GfxValue { return c.p.next_depth(n); });
    clip(clip_proto, "getInstanceAtDepth", [](GfxCall& c, GfxNode& n) -> GfxValue { const double d = c.p.number(c.arg(0)); if (std::isnan(d)) return {}; const auto it = n.children.find(static_cast<int>(d)); return it != n.children.end() && it->second->object ? GfxValue(it->second->object) : GfxValue(); });
    clip(clip_proto, "createEmptyMovieClip", [](GfxCall& c, GfxNode& n) -> GfxValue { const double d = c.p.number(c.arg(1)); return GfxValue(c.p.add_empty(n, c.p.text(c.arg(0)), std::isnan(d) ? c.p.next_depth(n) : static_cast<int>(d))->object); });
    clip(clip_proto, "attachMovie", [](GfxCall& c, GfxNode& n) -> GfxValue {
        const std::string link = c.p.text(c.arg(0));
        const double d = c.p.number(c.arg(2));
        const GfxMovie* from = nullptr;
        std::optional<uint16_t> id;
        // From its own movie first, then from any
        std::vector<const GfxMovie*> all{n.movie};
        for (const auto& [path, m] : c.p.movies) if (m && m.get() != n.movie) all.push_back(m.get());
        for (const GfxMovie* m : all) {
            if (!m || id) continue;
            if (const auto it = m->scene.exports.find(link); it != m->scene.exports.end()) { id = it->second; from = m; continue; }
            for (const auto& [i, what] : m->scene.imports) if (what.second == link && !id) { id = i; from = m; }
        }
        if (!id) { c.p.say(path_of(n) + ".attachMovie: nothing is called " + link); return {}; }
        GfxNode* made = c.p.add_node(n, from, *id, std::isnan(d) ? c.p.next_depth(n) : static_cast<int>(d), c.p.text(c.arg(1)), nullptr, 0, is_object(c.arg(3)) ? c.arg(3).object : nullptr);
        return made && made->object ? GfxValue(made->object) : GfxValue();
    });
    clip(clip_proto, "duplicateMovieClip", [](GfxCall& c, GfxNode& n) -> GfxValue {
        if (!n.parent || !n.movie || n.whole || !n.character) return {};
        GfxPlacement p = n.placement;
        p.matrix = n.matrix();
        p.color = n.color;
        GfxNode* made = c.p.add_node(*n.parent, n.movie, n.id, static_cast<int>(c.p.number(c.arg(1))), c.p.text(c.arg(0)), &p, 0, is_object(c.arg(2)) ? c.arg(2).object : nullptr);
        return made && made->object ? GfxValue(made->object) : GfxValue();
    });
    clip(clip_proto, "createTextField", [](GfxCall& c, GfxNode& n) -> GfxValue {
        auto num = [&](size_t i) { const double v = c.p.number(c.arg(i)); return std::isnan(v) ? 0 : v; };
        GfxNode* made = c.p.add_empty(n, c.p.text(c.arg(0)), static_cast<int>(num(1)));
        made->x = num(2);
        made->y = num(3);
        GfxEditText f;
        f.bounds = {0, static_cast<int32_t>(num(4) * 20), 0, static_cast<int32_t>(num(5) * 20)};
        f.height = 240;
        f.flags = GfxEditText::ReadOnly;
        f.color = GfxColor{0, 0, 0, 255};
        made->made_field = f;
        c.p.give_object(*made);
        return GfxValue(made->object);
    });
    clip(clip_proto, "loadMovie", [](GfxCall& c, GfxNode& n) -> GfxValue { c.p.load_into(n, c.p.text(c.arg(0))); return {}; });
    clip(clip_proto, "unloadMovie", [](GfxCall& c, GfxNode& n) -> GfxValue { std::vector<GfxNode*> all; for (const auto& [d, x] : n.children) all.push_back(x.get()); for (GfxNode* x : all) c.p.remove(*x); n.picture.clear(); n.whole = false; n.character = nullptr; return {}; });
    clip(clip_proto, "getBytesLoaded", [](GfxCall&, GfxNode&) -> GfxValue { return 1000; });
    clip(clip_proto, "getBytesTotal", [](GfxCall&, GfxNode&) -> GfxValue { return 1000; });
    clip(clip_proto, "setMask", [](GfxCall& c, GfxNode& n) -> GfxValue { if (n.mask) n.mask->is_mask = false; n.mask = node_of(c.arg(0)); if (n.mask) n.mask->is_mask = true; return {}; });
    for (const char* name : {"startDrag", "stopDrag", "attachAudio", "getSWFVersion", "focusGroupMask"}) clip(clip_proto, name, [](GfxCall&, GfxNode&) -> GfxValue { return {}; });

    clip(clip_proto, "attachBitmap", [](GfxCall& c, GfxNode& n) -> GfxValue {
        const std::string file = c.p.text(c.p.get(c.arg(0), "_file"));
        const double depth = c.p.number(c.arg(1));
        if (!is_object(c.arg(0)) || std::isnan(depth)) return {};
        GfxNode* made = c.p.add_empty(n, {}, static_cast<int>(depth));
        made->picture = file;
        made->picture_width = c.p.number(c.p.get(c.arg(0), "width"));
        made->picture_height = c.p.number(c.p.get(c.arg(0), "height"));
        return {};
    });

    // Drawing
    auto pens = std::make_shared<std::map<GfxObject*, Pen>>();
    auto start = [pens](GfxNode& n) {
        Pen& pen = (*pens)[n.object];
        GfxShape& s = sheet(n);
        if (s.layers.empty() || !pen.open) return;
        if (s.layers.back().outlines.empty() || !s.layers.back().outlines.back().empty()) s.layers.back().outlines.emplace_back();
    };
    clip(clip_proto, "clear", [pens](GfxCall&, GfxNode& n) -> GfxValue { n.drawn.clear(); n.pictures.clear(); pens->erase(n.object); return {}; });
    clip(clip_proto, "lineStyle", [pens](GfxCall& c, GfxNode& n) -> GfxValue {
        GfxShape& s = sheet(n);
        const double width = c.p.number(c.arg(0)), alpha = c.args.size() > 2 ? c.p.number(c.arg(2)) : 100;
        if (std::isnan(width)) return {};
        GfxLine l;
        l.width = width;
        l.color = color_of(c.p.number(c.arg(1)));
        l.color[3] = static_cast<uint8_t>(std::lround(std::clamp(alpha, 0.0, 100.0) * 255 / 100));
        s.lines.push_back(l);
        return {};
    });
    clip(clip_proto, "beginFill", [pens](GfxCall& c, GfxNode& n) -> GfxValue {
        GfxShape& s = sheet(n);
        GfxFill f;
        f.color = color_of(c.p.number(c.arg(0)));
        const double alpha = c.args.size() > 1 ? c.p.number(c.arg(1)) : 100;
        f.color[3] = static_cast<uint8_t>(std::lround(std::clamp(std::isnan(alpha) ? 100 : alpha, 0.0, 100.0) * 255 / 100));
        s.fills.push_back(f);
        s.layers.push_back({static_cast<int>(s.fills.size()) - 1, -1, {{}}, {}});
        Pen& pen = (*pens)[n.object];
        pen.filling = pen.open = true;
        return {};
    });
    clip(clip_proto, "beginGradientFill", [pens](GfxCall& c, GfxNode& n) -> GfxValue {
        GfxShape& s = sheet(n);
        GfxFill f;
        f.kind = c.p.text(c.arg(0)) == "radial" ? GfxFill::Kind::Radial : GfxFill::Kind::Linear;
        auto *colors = list_of(c.arg(1)), *alphas = list_of(c.arg(2)), *ratios = list_of(c.arg(3));
        for (size_t i = 0; colors && i < colors->items.size(); ++i) {
            GfxColor col = color_of(c.p.number(colors->items[i]));
            if (alphas && i < alphas->items.size()) col[3] = static_cast<uint8_t>(std::lround(std::clamp(c.p.number(alphas->items[i]), 0.0, 100.0) * 255 / 100));
            f.stops.push_back({ratios && i < ratios->items.size() ? c.p.number(ratios->items[i]) / 255 : 0, col});
        }
        const GfxValue m = c.arg(4);
        auto num = [&](const char* k) { const double v = c.p.number(c.p.get(m, k)); return std::isnan(v) ? 0 : v; };
        if (c.p.text(c.p.get(m, "matrixType")) == "box") {
            const double w = num("w"), h = num("h"), r = num("r");
            f.matrix = {std::cos(r) * w / 1638.4, std::sin(r) * h / 1638.4, -std::sin(r) * w / 1638.4, std::cos(r) * h / 1638.4, num("x") + w / 2, num("y") + h / 2};
        } else f.matrix = {num("a") / 1, num("b"), num("c"), num("d"), num("tx"), num("ty")};
        s.fills.push_back(f);
        s.layers.push_back({static_cast<int>(s.fills.size()) - 1, -1, {{}}, {}});
        Pen& pen = (*pens)[n.object];
        pen.filling = pen.open = true;
        return {};
    });
    clip(clip_proto, "beginBitmapFill", [pens](GfxCall& c, GfxNode& n) -> GfxValue {
        GfxShape& s = sheet(n);
        GfxFill f;
        f.kind = GfxFill::Kind::Bitmap;
        f.bitmap = static_cast<uint16_t>(n.pictures.size());
        n.pictures.push_back(c.p.text(c.p.get(c.arg(0), "_file")));
        if (is_object(c.arg(1))) {
            auto num = [&](const char* k, double none) { const double v = c.p.number(c.p.get(c.arg(1), k)); return std::isnan(v) ? none : v; };
            f.matrix = {num("a", 1), num("b", 0), num("c", 0), num("d", 1), num("tx", 0), num("ty", 0)};
        }
        f.repeat = c.args.size() < 3 || truth(c.arg(2));
        s.fills.push_back(f);
        s.layers.push_back({static_cast<int>(s.fills.size()) - 1, -1, {{}}, {}});
        Pen& pen = (*pens)[n.object];
        pen.filling = pen.open = true;
        return {};
    });
    clip(clip_proto, "endFill", [pens](GfxCall&, GfxNode& n) -> GfxValue { Pen& pen = (*pens)[n.object]; pen.filling = pen.open = false; return {}; });
    clip(clip_proto, "moveTo", [pens, start](GfxCall& c, GfxNode& n) -> GfxValue { Pen& pen = (*pens)[n.object]; pen.x = c.p.number(c.arg(0)); pen.y = c.p.number(c.arg(1)); start(n); return {}; });
    for (const bool curve : {false, true}) clip(clip_proto, curve ? "curveTo" : "lineTo", [pens, curve](GfxCall& c, GfxNode& n) -> GfxValue {
        Pen& pen = (*pens)[n.object];
        GfxShape& s = sheet(n);
        GfxEdge e;
        e.x0 = pen.x;
        e.y0 = pen.y;
        e.curve = curve;
        if (curve) { e.cx = c.p.number(c.arg(0)); e.cy = c.p.number(c.arg(1)); }
        e.x1 = c.p.number(c.arg(curve ? 2 : 0));
        e.y1 = c.p.number(c.arg(curve ? 3 : 1));
        if (!std::isfinite(e.x1) || !std::isfinite(e.y1) || (curve && (!std::isfinite(e.cx) || !std::isfinite(e.cy)))) return {};
        for (auto [x, y] : {std::pair{e.x0, e.y0}, {e.x1, e.y1}}) grow(s, x, y);
        if (curve) grow(s, (e.x0 + 2 * e.cx + e.x1) / 4, (e.y0 + 2 * e.cy + e.y1) / 4);
        if (pen.filling && !s.layers.empty()) {
            if (s.layers.back().outlines.empty()) s.layers.back().outlines.emplace_back();
            s.layers.back().outlines.back().push_back(e);
        }
        if (!s.lines.empty()) s.layers.insert(pen.filling ? s.layers.end() - 1 : s.layers.end(), {-1, static_cast<int>(s.lines.size()) - 1, {{e}}, {}});
        pen.x = e.x1;
        pen.y = e.y1;
        return {};
    });

    // Text fields
    clip(text_proto, "getTextFormat", [](GfxCall& c, GfxNode& n) -> GfxValue {
        GfxObject* o = c.p.object();
        if (const GfxValue cls = c.p.get(GfxValue(c.p.global), "TextFormat"); is_object(cls)) o->proto = c.p.prototype_of(cls.object);
        const GfxEditText& f = *n.field();
        put(o, "size", n.text && n.text->size ? *n.text->size : f.height / 20.0);
        put(o, "color", rgb_of(n.text && n.text->color ? *n.text->color : f.color.value_or(GfxColor{0, 0, 0, 255})));
        static const char* const kAlign[] = {"left", "right", "center", "justify"};
        put(o, "align", n.text && n.text->align ? *n.text->align : std::string(kAlign[f.layout ? f.layout->align & 3 : 0]));
        for (const char* k : {"bold", "italic", "underline"}) put(o, k, false);
        return o;
    });
    for (const char* name : {"setTextFormat", "setNewTextFormat"}) clip(text_proto, name, [](GfxCall& c, GfxNode& n) -> GfxValue {
        const GfxValue f = c.args.empty() ? GfxValue() : c.args.back();
        if (!is_object(f)) return {};
        GfxTextState& t = c.p.text_state(n);
        // It counts for all of the text that is there, whatever its tags say
        const auto drop = [&](const std::string& attribute) {
            for (size_t i = 0; t.html && (i = t.text.find(" " + attribute + "=", i)) != std::string::npos;) {
                const size_t from = i + attribute.size() + 2;
                if (from >= t.text.size() || (t.text[from] != '"' && t.text[from] != '\'')) { i = from; continue; }
                const size_t end = t.text.find(t.text[from], from + 1);
                if (end == std::string::npos) break;
                t.text.erase(i, end + 1 - i);
            }
        };
        for (const char* k : {"size", "color", "align"}) if (const GfxValue v = c.p.get(f, k); v.kind != Kind::Null && !v.is_undefined()) drop(k);
        if (const double v = c.p.number(c.p.get(f, "size")); !std::isnan(v) && c.p.get(f, "size").kind != Kind::Null) t.size = std::max(0.0, v);
        if (const double v = c.p.number(c.p.get(f, "color")); !std::isnan(v)) t.color = color_of(v);
        if (const GfxValue v = c.p.get(f, "align"); v.kind == Kind::String) t.align = v.text;
        return {};
    });
    clip(text_proto, "replaceText", [](GfxCall& c, GfxNode& n) -> GfxValue {
        std::u32string s = letters(c.p.shown_text(n));
        const size_t a = clamp_index(c.p.number(c.arg(0)), s.size(), 0), b = clamp_index(c.p.number(c.arg(1)), s.size(), 0);
        if (a <= b) s.replace(a, b - a, letters(c.p.text(c.arg(2))));
        c.p.set(c.self, "text", bytes(s));
        return {};
    });
    for (const char* name : {"addListener", "removeListener"}) method(text_proto, name, [](GfxCall&) -> GfxValue { return true; });
    clip(text_proto, "getLineCount", [](GfxCall& c, GfxNode& n) -> GfxValue { const std::string s = c.p.shown_text(n); return static_cast<double>(std::count(s.begin(), s.end(), '\n') + 1); });
    add_class(global, "TextFormat", [](GfxCall& c) -> GfxValue {
        static const char* const kNames[] = {"font", "size", "color", "bold", "italic", "underline", "url", "target", "align", "leftMargin", "rightMargin", "indent", "leading"};
        for (size_t i = 0; i < std::size(kNames); ++i) c.p.set(c.self, kNames[i], i < c.args.size() ? c.arg(i) : GfxValue::null());
        return c.self;
    });

    // Color
    GfxObject* color = object();
    add_class(global, "Color", [](GfxCall& c) -> GfxValue { if (is_object(c.self)) c.p.define(c.self.object, "_colored", c.arg(0).kind == Kind::String ? c.p.resolve(c.arg(0).text, root_object(c.p)) : c.arg(0)); return c.self; }, color);
    auto of_color = [](GfxCall& c) { return node_of(c.p.get(c.self, "_colored")); };
    method(color, "setRGB", [of_color](GfxCall& c) -> GfxValue { if (GfxNode* n = of_color(c)) { const GfxColor v = color_of(c.p.number(c.arg(0))); for (size_t i = 0; i < 3; ++i) { n->color.multiply[i] = 0; n->color.add[i] = v[i]; } n->scripted = true; } return {}; });
    method(color, "getRGB", [of_color](GfxCall& c) -> GfxValue { GfxNode* n = of_color(c); return n ? GfxValue(n->color.add[0] * 65536 + n->color.add[1] * 256 + n->color.add[2]) : GfxValue(); });
    static const std::pair<const char*, const char*> kParts[] = {{"ra", "rb"}, {"ga", "gb"}, {"ba", "bb"}, {"aa", "ab"}};
    method(color, "setTransform", [of_color](GfxCall& c) -> GfxValue {
        if (GfxNode* n = of_color(c)) for (size_t i = 0; i < 4; ++i) {
            if (const double v = c.p.number(c.p.get(c.arg(0), kParts[i].first)); !std::isnan(v)) n->color.multiply[i] = v / 100;
            if (const double v = c.p.number(c.p.get(c.arg(0), kParts[i].second)); !std::isnan(v)) n->color.add[i] = v;
            n->scripted = true;
        }
        return {};
    });
    method(color, "getTransform", [of_color](GfxCall& c) -> GfxValue { GfxNode* n = of_color(c); if (!n) return {}; GfxObject* o = c.p.object(); for (size_t i = 0; i < 4; ++i) { put(o, kParts[i].first, n->color.multiply[i] * 100); put(o, kParts[i].second, n->color.add[i]); } return o; });

    // MovieClipLoader: everything is there at once, but its listeners hear of it afterwards
    GfxObject* loader = object();
    add_class(global, "MovieClipLoader", [](GfxCall& c) -> GfxValue { c.p.call_method(c.p.get(GfxValue(c.p.global), "AsBroadcaster"), "initialize", {c.self}); return c.self; }, loader);
    method(loader, "loadClip", [](GfxCall& c) -> GfxValue {
        GfxNode* n = node_of(c.arg(1).kind == Kind::String ? c.p.resolve(c.arg(1).text, root_object(c.p)) : c.arg(1));
        if (!n) return false;
        const bool done = c.p.load_into(*n, c.p.text(c.arg(0)));
        auto* o = static_cast<GfxClipObject*>(n->object);
        const GfxValue self = c.self;
        Impl* p = &c.p;
        p->queue.push_back({o, [p, self, o, done] {
            for (const char* e : {"onLoadStart", "onLoadProgress", "onLoadComplete"}) if (done) p->broadcast(self, e, {GfxValue(o), 1000, 1000});
            if (done) p->broadcast(self, "onLoadInit", {GfxValue(o)});
            else p->broadcast(self, "onLoadError", {GfxValue(o), "URLNotFound"});
        }});
        return true;  // whether it is there is heard later
    });
    method(loader, "unloadClip", [](GfxCall& c) -> GfxValue { c.p.call_method(c.arg(0), "unloadMovie", {}); return true; });
    method(loader, "getProgress", [](GfxCall& c) -> GfxValue { GfxObject* o = c.p.object(); put(o, "bytesLoaded", 1000); put(o, "bytesTotal", 1000); return o; });

    // Sounds are silent; files other than movies are not there
    GfxObject* sound = object();
    add_class(global, "Sound", [](GfxCall& c) -> GfxValue { return c.self; }, sound);
    for (const char* n : {"attachSound", "start", "stop", "setVolume", "setPan", "loadSound", "setTransform"}) method(sound, n, [](GfxCall&) -> GfxValue { return {}; });
    method(sound, "getVolume", [](GfxCall&) -> GfxValue { return 100; });
    method(sound, "getPan", [](GfxCall&) -> GfxValue { return 0; });
    add_xml_classes();
    {
        GfxObject* proto = object();
        add_class(global, "LoadVars", [](GfxCall& c) -> GfxValue { return c.self; }, proto);
        method(proto, "load", [](GfxCall& c) -> GfxValue { c.p.say("There is no file " + c.p.text(c.arg(0))); const GfxValue self = c.self; Impl* p = &c.p; p->queue.push_back({nullptr, [p, self] { p->call_method(self, "onLoad", {false}); }}); return false; });
        for (const char* n : {"send", "sendAndLoad"}) method(proto, n, [](GfxCall&) -> GfxValue { return {}; });
    }
    GfxFunction* shared = add_class(global, "SharedObject", [](GfxCall& c) -> GfxValue { return c.self; });
    method(shared, "getLocal", [](GfxCall& c) -> GfxValue { GfxObject* o = c.p.object(); put(o, "data", c.p.object()); c.p.method(o, "flush", [](GfxCall&) -> GfxValue { return true; }); return o; });
    GfxObject* menu = object();
    add_class(global, "ContextMenu", [](GfxCall& c) -> GfxValue { return c.self; }, menu);
    method(menu, "hideBuiltInItems", [](GfxCall&) -> GfxValue { return {}; });
    GfxObject* system = object();
    define(global, "System", system);
    GfxObject* capabilities = object();
    put(system, "capabilities", capabilities);
    put(system, "security", object());
    method(get(GfxValue(system), "security").object, "allowDomain", [](GfxCall&) -> GfxValue { return true; });
    put(capabilities, "language", "en");
    put(capabilities, "os", "Windows");
    add_class(global, "Error", [](GfxCall& c) -> GfxValue { put(c.self.object, "message", c.args.empty() ? GfxValue("Error") : c.arg(0)); put(c.self.object, "name", "Error"); return c.self; });
    method(get(get(GfxValue(global), "Error"), "prototype").object, "toString", [](GfxCall& c) -> GfxValue { return c.p.get(c.self, "message"); });

    // flash.*
    GfxObject *flash = object(), *external = object(), *geom = object(), *filters = object(), *display = object();
    put(global, "flash", flash);
    global->props["flash"].hidden = true;
    put(flash, "external", external);
    put(flash, "geom", geom);
    put(flash, "filters", filters);
    put(flash, "display", display);
    GfxObject* interface = object();
    put(external, "ExternalInterface", interface);
    put(interface, "available", true);
    method(interface, "call", [](GfxCall& c) -> GfxValue {
        if (c.args.empty()) return {};
        std::string line = "game: " + c.p.text(c.arg(0)) + "(";
        for (size_t i = 1; i < c.args.size(); ++i) line += (i > 1 ? ", " : "") + c.p.text(c.arg(i));
        c.p.say(line + ")");
        return c.p.host.call ? c.p.host.call(c.p.text(c.arg(0)), {c.args.begin() + 1, c.args.end()}) : GfxValue();
    });
    method(interface, "addCallback", [](GfxCall& c) -> GfxValue {  // what the game may call
        GfxValue table = c.p.get(GfxValue(c.p.global), "_callbacks");
        if (!is_object(table)) { table = c.p.object(); c.p.define(c.p.global, "_callbacks", table); }
        const GfxValue self = c.arg(1), f = c.arg(2);
        put(table.object, c.p.text(c.arg(0)), c.p.function([self, f](GfxCall& k) { return k.p.call(f, self, k.args); }));
        return true;
    });

    auto fields = [this](GfxObject* on, const char* name, std::vector<std::pair<const char*, GfxValue>> all) {
        return add_class(on, name, [all = std::move(all)](GfxCall& c) -> GfxValue { for (size_t i = 0; i < all.size(); ++i) c.p.set(c.self, all[i].first, i < c.args.size() ? c.arg(i) : all[i].second); return c.self; });
    };
    GfxObject* matrix = prototype_of(fields(geom, "Matrix", {{"a", 1.0}, {"b", 0.0}, {"c", 0.0}, {"d", 1.0}, {"tx", 0.0}, {"ty", 0.0}}));
    auto matrix_of = [](GfxCall& c, const GfxValue& v) { auto n = [&](const char* k) { const double x = c.p.number(c.p.get(v, k)); return std::isnan(x) ? 0 : x; }; return GfxMatrix{n("a"), n("b"), n("c"), n("d"), n("tx"), n("ty")}; };
    auto store = [](GfxCall& c, const GfxMatrix& m) { for (const auto& [k, v] : {std::pair{"a", m.a}, {"b", m.b}, {"c", m.c}, {"d", m.d}, {"tx", m.tx}, {"ty", m.ty}}) c.p.set(c.self, k, v); };
    method(matrix, "identity", [store](GfxCall& c) -> GfxValue { store(c, {}); return {}; });
    method(matrix, "translate", [matrix_of, store](GfxCall& c) -> GfxValue { store(c, gfx_times({1, 0, 0, 1, c.p.number(c.arg(0)), c.p.number(c.arg(1))}, matrix_of(c, c.self))); return {}; });
    method(matrix, "scale", [matrix_of, store](GfxCall& c) -> GfxValue { store(c, gfx_times({c.p.number(c.arg(0)), 0, 0, c.p.number(c.arg(1)), 0, 0}, matrix_of(c, c.self))); return {}; });
    method(matrix, "rotate", [matrix_of, store](GfxCall& c) -> GfxValue { const double a = c.p.number(c.arg(0)); store(c, gfx_times({std::cos(a), std::sin(a), -std::sin(a), std::cos(a), 0, 0}, matrix_of(c, c.self))); return {}; });
    method(matrix, "concat", [matrix_of, store](GfxCall& c) -> GfxValue { store(c, gfx_times(matrix_of(c, c.arg(0)), matrix_of(c, c.self))); return {}; });
    method(matrix, "invert", [matrix_of, store](GfxCall& c) -> GfxValue { store(c, gfx_inverse(matrix_of(c, c.self)).value_or(GfxMatrix{})); return {}; });
    method(matrix, "clone", [matrix_of](GfxCall& c) -> GfxValue { const GfxMatrix m = matrix_of(c, c.self); return c.p.create(c.p.resolve("flash.geom.Matrix", nullptr), {m.a, m.b, m.c, m.d, m.tx, m.ty}); });
    method(matrix, "createGradientBox", [store](GfxCall& c) -> GfxValue { auto n = [&](size_t i) { const double v = c.p.number(c.arg(i)); return std::isnan(v) ? 0 : v; }; const double w = n(0), h = n(1), r = n(2); store(c, {std::cos(r) * w / 1638.4, std::sin(r) * h / 1638.4, -std::sin(r) * w / 1638.4, std::cos(r) * h / 1638.4, n(3) + w / 2, n(4) + h / 2}); return {}; });
    fields(geom, "Point", {{"x", 0.0}, {"y", 0.0}});
    GfxObject* rectangle = prototype_of(fields(geom, "Rectangle", {{"x", 0.0}, {"y", 0.0}, {"width", 0.0}, {"height", 0.0}}));
    method(rectangle, "contains", [](GfxCall& c) -> GfxValue { auto n = [&](const char* k) { return c.p.number(c.p.get(c.self, k)); }; const double x = c.p.number(c.arg(0)), y = c.p.number(c.arg(1)); return x >= n("x") && x < n("x") + n("width") && y >= n("y") && y < n("y") + n("height"); });
    fields(geom, "ColorTransform", {{"redMultiplier", 1.0}, {"greenMultiplier", 1.0}, {"blueMultiplier", 1.0}, {"alphaMultiplier", 1.0}, {"redOffset", 0.0}, {"greenOffset", 0.0}, {"blueOffset", 0.0}, {"alphaOffset", 0.0}});
    add_class(geom, "Transform", [](GfxCall& c) -> GfxValue { const GfxValue t = c.p.get(c.arg(0), "transform"); return is_object(t) ? t : c.self; });
    auto filter = [&](const char* name, const char* kind, std::vector<std::pair<const char*, GfxValue>> all) { define(prototype_of(fields(filters, name, std::move(all))), "_filter", kind); };
    filter("DropShadowFilter", "shadow", {{"distance", 4.0}, {"angle", 45.0}, {"color", 0.0}, {"alpha", 1.0}, {"blurX", 4.0}, {"blurY", 4.0}, {"strength", 1.0}, {"quality", 1.0}, {"inner", false}, {"knockout", false}, {"hideObject", false}});
    filter("GlowFilter", "glow", {{"color", 16711680.0}, {"alpha", 1.0}, {"blurX", 6.0}, {"blurY", 6.0}, {"strength", 2.0}, {"quality", 1.0}, {"inner", false}, {"knockout", false}});
    filter("BlurFilter", "blur", {{"blurX", 4.0}, {"blurY", 4.0}, {"quality", 1.0}});
    filter("ColorMatrixFilter", "other", {{"matrix", GfxValue()}});
    filter("BevelFilter", "other", {{"distance", 4.0}, {"angle", 45.0}});
    GfxFunction* bitmap = fields(display, "BitmapData", {{"width", 0.0}, {"height", 0.0}});
    method(bitmap, "loadBitmap", [bitmap](GfxCall& c) -> GfxValue { const GfxValue o = c.p.create(GfxValue(bitmap), {}); c.p.set(o, "_file", c.p.text(c.arg(0)));
        if (c.p.host.picture_size)
        {
            // One that is not there is the player's own small picture, and scripts look for its size
            const auto [w, h] = c.p.host.picture_size(c.p.text(c.arg(0)), c.p.root && c.p.root->movie ? c.p.root->movie->path : std::string()).value_or(std::pair{57.0, 36.0});
            c.p.set(o, "width", w);
            c.p.set(o, "height", h);
            c.p.set(o, "rectangle", c.p.create(c.p.resolve("flash.geom.Rectangle", root_object(c.p)), {0.0, 0.0, w, h}));
        }
        return o; });
    method(prototype_of(bitmap), "dispose", [](GfxCall&) -> GfxValue { return {}; });
}

} // namespace lu::assets
