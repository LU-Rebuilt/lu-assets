#include "scaleform/gfx/gfx_actions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>

namespace lu::assets {

namespace {

// ---- reading ------------------------------------------------------------------

struct Reader {
    std::span<const uint8_t> d;
    size_t at, end;

    uint8_t u8() { need(1); return d[at++]; }
    uint16_t u16() { const uint16_t lo = u8(); return static_cast<uint16_t>(lo | u8() << 8); }
    uint32_t u32() { const uint32_t lo = u16(); return lo | static_cast<uint32_t>(u16()) << 16; }
    std::string text() {
        const auto from = d.begin() + static_cast<ptrdiff_t>(at), to = d.begin() + static_cast<ptrdiff_t>(end);
        const auto nul = std::find(from, to, 0);
        if (nul == to) throw GfxError("an action has a text without an end");
        at += static_cast<size_t>(nul - from) + 1;
        return {from, nul};
    }
    void need(size_t n) const { if (end - at < n) throw GfxError("an action ends early"); }
};

const char* action_name(uint8_t code) {
    static const std::map<uint8_t, const char*> names = {
        {0x00, "end"}, {0x04, "next_frame"}, {0x05, "prev_frame"}, {0x06, "play"}, {0x07, "stop"}, {0x08, "toggle_qlty"},
        {0x09, "stop_sounds"}, {0x0A, "add"}, {0x0B, "sub"}, {0x0C, "mul"}, {0x0D, "div"}, {0x0E, "equ"}, {0x0F, "lt"},
        {0x10, "and"}, {0x11, "or"}, {0x12, "not"}, {0x13, "str_eq"}, {0x14, "str_len"}, {0x15, "substr"}, {0x17, "pop"},
        {0x18, "floor"}, {0x1C, "get_var"}, {0x1D, "set_var"}, {0x20, "set_target2"}, {0x21, "str_cat"}, {0x22, "get_prop"},
        {0x23, "set_prop"}, {0x24, "dup_sprite"}, {0x25, "rem_sprite"}, {0x26, "trace"}, {0x27, "start_drag"},
        {0x28, "stop_drag"}, {0x29, "str_lt"}, {0x2A, "throw"}, {0x2B, "cast_object"}, {0x2C, "implements"}, {0x30, "random"},
        {0x31, "mb_length"}, {0x32, "ord"}, {0x33, "chr"}, {0x34, "get_timer"}, {0x35, "substr_mb"}, {0x36, "ord_mb"},
        {0x37, "chr_mb"}, {0x3A, "delete"}, {0x3B, "delete2"}, {0x3C, "set_local"}, {0x3D, "call_func"}, {0x3E, "return"},
        {0x3F, "mod"}, {0x40, "new"}, {0x41, "decl_local"}, {0x42, "decl_array"}, {0x43, "decl_obj"}, {0x44, "type_of"},
        {0x45, "get_target"}, {0x46, "enumerate"}, {0x47, "add_t"}, {0x48, "lt_t"}, {0x49, "eq_t"}, {0x4A, "number"},
        {0x4B, "string"}, {0x4C, "dup"}, {0x4D, "swap"}, {0x4E, "get_member"}, {0x4F, "set_member"}, {0x50, "inc"},
        {0x51, "dec"}, {0x52, "call_method"}, {0x53, "new_method"}, {0x54, "is_inst_of"}, {0x55, "enum_object"},
        {0x60, "bit_and"}, {0x61, "bit_or"}, {0x62, "bit_xor"}, {0x63, "shl"}, {0x64, "asr"}, {0x65, "lsr"},
        {0x66, "eq_strict"}, {0x67, "gt_t"}, {0x68, "gt_str"}, {0x69, "extends"}, {0x81, "goto_frame"}, {0x83, "get_url"},
        {0x87, "store_register"}, {0x88, "decl_dict"}, {0x8A, "wait_for_frame"}, {0x8B, "set_target"},
        {0x8C, "goto_frame_lbl"}, {0x8D, "wait_for_fr_exp"}, {0x8E, "function2"}, {0x8F, "try"}, {0x94, "with"},
        {0x96, "push_data"}, {0x99, "goto"}, {0x9A, "get_url2"}, {0x9B, "function"}, {0x9D, "branch_if_true"},
        {0x9E, "call_frame"}, {0x9F, "goto_frame_exp"}};
    const auto at = names.find(code);
    return at == names.end() ? nullptr : at->second;
}

std::string quoted(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out + '"';
}

// The shortest text that gives the same number again
std::string number_text(double x, bool single) {
    if (std::isnan(x)) return "NaN";
    if (std::isinf(x)) return x > 0 ? "Infinity" : "-Infinity";
    char b[40];
    if (x == std::trunc(x) && std::abs(x) < 1e16) {
        std::snprintf(b, sizeof b, "%lld", static_cast<long long>(x));
        return b;
    }
    for (int digits = 1; digits <= 17; ++digits) {
        std::snprintf(b, sizeof b, "%.*g", digits, x);
        const double again = std::strtod(b, nullptr);
        if (single ? static_cast<double>(static_cast<float>(again)) == x : again == x) break;
    }
    return b;
}

using Kind = GfxPushValue::Kind;

} // namespace

std::vector<GfxAction> gfx_actions(std::span<const uint8_t> code) {
    std::vector<GfxAction> out;
    Reader r{code, 0, code.size()};
    while (r.at < code.size()) {
        GfxAction a;
        a.offset = r.at;
        a.code = r.u8();
        if (a.code >= 0x80) {
            const size_t size = r.u16();
            r.need(size);
            Reader s{code, r.at, r.at + size};
            a.end = r.at = s.end;
            switch (a.code) {
                case 0x96:
                    while (s.at < s.end) {
                        GfxPushValue v;
                        switch (const uint8_t type = s.u8()) {
                            case 0: v.kind = Kind::String; v.text = s.text(); break;
                            case 1: { v.kind = Kind::Float; const uint32_t n = s.u32(); float f; std::memcpy(&f, &n, 4); v.number = f; break; }
                            case 2: v.kind = Kind::Null; break;
                            case 3: v.kind = Kind::Undefined; break;
                            case 4: v.kind = Kind::Register; v.number = s.u8(); break;
                            case 5: v.kind = Kind::Bool; v.number = s.u8() != 0; break;
                            case 6: {  // its halves are swapped
                                v.kind = Kind::Double;
                                const uint64_t high = s.u32(), n = high << 32 | s.u32();
                                std::memcpy(&v.number, &n, 8);
                                break;
                            }
                            case 7: v.kind = Kind::Int; v.number = static_cast<int32_t>(s.u32()); break;
                            case 8: v.kind = Kind::Constant; v.number = s.u8(); break;
                            case 9: v.kind = Kind::Constant; v.number = s.u16(); break;
                            default: throw GfxError("a push has a value of unknown type " + std::to_string(type));
                        }
                        a.values.push_back(std::move(v));
                    }
                    break;
                case 0x88:
                    for (int n = s.u16(); n > 0; --n) a.strings.push_back(s.text());
                    break;
                case 0x99: case 0x9D: {
                    const auto to = static_cast<int64_t>(a.end) + static_cast<int16_t>(s.u16());
                    if (to < 0) throw GfxError("a jump goes before the start of the code");
                    a.target = static_cast<size_t>(to);
                    break;
                }
                case 0x9B: case 0x8E: {
                    GfxAction::Function f;
                    f.name = s.text();
                    const int n = s.u16();
                    if (a.code == 0x8E) {
                        f.registers = s.u8();
                        f.flags = s.u16();
                    }
                    for (int i = 0; i < n; ++i) {
                        const uint8_t in = a.code == 0x8E ? s.u8() : 0;
                        f.parameters.emplace_back(in, s.text());
                    }
                    f.size = s.u16();
                    a.function = std::move(f);
                    break;
                }
                case 0x8F: {
                    const uint8_t flags = s.u8();
                    a.numbers = {flags};
                    for (int i = 0; i < 3; ++i) a.numbers.push_back(s.u16());
                    if (flags & 4) a.numbers.push_back(s.u8());
                    else a.strings.push_back(s.text());
                    break;
                }
                case 0x83: a.strings.push_back(s.text()); a.strings.push_back(s.text()); break;
                case 0x8B: case 0x8C: a.strings.push_back(s.text()); break;
                case 0x81: case 0x94: a.numbers.push_back(s.u16()); break;
                case 0x87: case 0x8D: case 0x9A: a.numbers.push_back(s.u8()); break;
                case 0x8A: a.numbers.push_back(s.u16()); a.numbers.push_back(s.u8()); break;
                case 0x9F: {
                    const uint8_t flags = s.u8();
                    a.numbers = {flags, flags & 2 ? s.u16() : 0u};
                    break;
                }
                default: while (s.at < s.end) a.numbers.push_back(s.u8());
            }
        } else {
            a.end = r.at;
        }
        out.push_back(std::move(a));
        if (out.back().code == 0) break;
    }
    return out;
}

// ---- the listing --------------------------------------------------------------

std::vector<std::string> gfx_disassemble(std::span<const uint8_t> code) {
    const auto actions = gfx_actions(code);
    // Labels are numbered within their function: an edit elsewhere does not change them.
    std::set<size_t> targets;
    std::vector<std::pair<size_t, size_t>> functions;
    for (const auto& a : actions) {
        if (a.code == 0x99 || a.code == 0x9D) targets.insert(a.target);
        if (a.function) functions.emplace_back(a.end, a.end + a.function->size);
    }
    std::map<size_t, std::string> labels;
    std::map<size_t, int> used;
    for (size_t t : targets) {
        size_t inner = 0;
        for (const auto& [from, to] : functions) if (from <= t && t < to) inner = std::max(inner, from);
        labels[t] = "L" + std::to_string(++used[inner]);
    }

    std::vector<std::string> out;
    std::vector<size_t> ends;  // of the bodies that are open
    const std::vector<std::string>* pool = nullptr;
    auto close = [&] {
        ends.pop_back();
        out.push_back(std::string(2 * ends.size(), ' ') + "}");
    };
    for (const auto& a : actions) {
        while (!ends.empty() && a.offset >= ends.back()) close();
        const std::string indent(2 * ends.size(), ' ');
        if (const auto l = labels.find(a.offset); l != labels.end()) out.push_back(l->second + ":");
        const char* known = action_name(a.code);
        char unknown[24];
        std::snprintf(unknown, sizeof unknown, "<unknown 0x%02X>", a.code);
        std::string line = known ? known : unknown;
        size_t body = 0;
        switch (a.code) {
            case 0x96: {
                const char* gap = " ";
                for (const auto& v : a.values) {
                    line += gap;
                    gap = ", ";
                    const auto n = static_cast<size_t>(std::max(0.0, v.number));
                    switch (v.kind) {
                        case Kind::String: line += quoted(v.text); break;
                        case Kind::Null: line += "null"; break;
                        case Kind::Undefined: line += "undefined"; break;
                        case Kind::Register: line += "r" + std::to_string(n); break;
                        case Kind::Bool: line += n ? "true" : "false"; break;
                        case Kind::Constant: line += pool && n < pool->size() ? quoted((*pool)[n]) : "c[" + std::to_string(n) + "]"; break;
                        default: line += number_text(v.number, v.kind == Kind::Float);
                    }
                }
                break;
            }
            case 0x88:
                pool = &a.strings;
                line += " [" + std::to_string(a.strings.size()) + " strings]";
                break;
            case 0x99: case 0x9D: line += " " + labels[a.target]; break;
            case 0x9B: case 0x8E: {
                const auto& f = *a.function;
                line += " " + (f.name.empty() ? std::string("(anonymous)") : f.name) + "(";
                for (size_t i = 0; i < f.parameters.size(); ++i) {
                    line += (i ? ", " : "") + f.parameters[i].second;
                    if (f.parameters[i].first) line += "=r" + std::to_string(f.parameters[i].first);
                }
                line += ")";
                if (a.code == 0x8E) {
                    static const char* names[] = {"preload this", "suppress this", "preload arguments", "suppress arguments", "preload super",
                                                  "suppress super", "preload _root", "preload _parent", "preload _global"};
                    line += " registers " + std::to_string(f.registers);
                    std::string flags;
                    for (int i = 0; i < 9; ++i) if (f.flags >> i & 1) flags += (flags.empty() ? "" : ", ") + std::string(names[i]);
                    if (!flags.empty()) line += " [" + flags + "]";
                }
                body = a.end + f.size;
                break;
            }
            case 0x94: body = a.end + a.numbers[0]; break;
            case 0x8F: {
                const auto& n = a.numbers;
                line += " (catch " + (n[0] & 4 ? "r" + std::to_string(n[4]) : a.strings[0]) + ", try " + std::to_string(n[1]) + " bytes, catch " +
                        (n[0] & 1 ? std::to_string(n[2]) : "-") + ", finally " + (n[0] & 2 ? std::to_string(n[3]) : "-") + ")";
                body = a.end + n[1] + (n[0] & 1 ? n[2] : 0) + (n[0] & 2 ? n[3] : 0);
                break;
            }
            case 0x83: line += " " + quoted(a.strings[0]) + ", " + quoted(a.strings[1]); break;
            case 0x8B: case 0x8C: line += " " + quoted(a.strings[0]); break;
            case 0x87: line += " r" + std::to_string(a.numbers[0]); break;
            case 0x9A: {
                static const char* methods[] = {"", " GET", " POST", " method 3"};
                line += methods[a.numbers[0] & 3];
                if (a.numbers[0] & 0x40) line += " load target";
                if (a.numbers[0] & 0x80) line += " load variables";
                break;
            }
            case 0x9F:
                line += a.numbers[0] & 1 ? " play" : " stop";
                if (a.numbers[0] & 2) line += ", scene bias " + std::to_string(a.numbers[1]);
                break;
            default:
                for (uint32_t n : a.numbers) line += " " + std::to_string(n);
        }
        if (body) line += " {";
        out.push_back(indent + line);
        if (body) ends.push_back(body);
    }
    while (!ends.empty()) close();
    if (!actions.empty())
        if (const auto l = labels.find(actions.back().end); l != labels.end()) out.push_back(l->second + ":");
    return out;
}

// ---- source -------------------------------------------------------------------
//
// The actions are run on a stack of expressions. A statement comes out where an action has an effect,
// and the jumps the Flash compilers make for each construct are recognized and turned back into it.
// Ported from the decompiler of lu-client-history.

namespace {

struct Unstructured : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Expression;
using Expr = std::shared_ptr<const Expression>;
struct Expression {
    enum class Is { Other, String, Number, Bool, Null, Undefined, Register, Variable, Call, New, Assign, Binary, Not, Increment, Decrement, List };
    std::string text;
    int binds = 20;          // how tightly; higher is tighter
    Is is = Is::Other;
    std::string name;        // a string's text, an operator, or the register an assignment stores in
    double number = 0;       // also of a bool
    int reg = -1;            // Assign: the register, -1 when it is not one
    Expr a, b;               // operands; Assign: the value in a
};
using Is = Expression::Is;
using Stack = std::vector<Expr>;

Expr make(std::string text, int binds = 20, Is is = Is::Other) {
    auto e = std::make_shared<Expression>();
    e->text = std::move(text);
    e->binds = binds;
    e->is = is;
    return e;
}

struct Statement;
using Body = std::vector<Statement>;
struct Statement {
    enum class Is { Line, Block, If, Switch, Case, Do, Sequence } is = Is::Line;
    std::string text;                // the line; Block: before the {; If and Do: the condition; Switch: the subject
    Body body;                       // Switch: the cases; Sequence: blocks printed as try { } catch { }
    std::optional<Body> otherwise;   // If
    std::vector<std::string> heads;  // Case
};
using St = Statement::Is;

Statement line(std::string text) { return {St::Line, std::move(text), {}, {}, {}}; }
Statement block_of(std::string head, Body body) { return {St::Block, std::move(head), std::move(body), {}, {}}; }

std::string in_brackets(const Expr& e, int binds, bool right = false) {
    return e->binds < binds || (right && e->binds == binds) ? "(" + e->text + ")" : e->text;
}

Expr string_of(const std::string& s) {
    auto e = std::make_shared<Expression>();
    e->text = quoted(s);
    e->is = Is::String;
    e->name = s;
    return e;
}
Expr number_of(double n, bool single = false) {
    auto e = std::make_shared<Expression>();
    e->text = number_text(n, single);
    e->binds = e->text.starts_with("-") ? 15 : 20;
    e->is = Is::Number;
    e->number = n;
    return e;
}
Expr bool_of(bool b) {
    auto e = std::make_shared<Expression>();
    e->text = b ? "true" : "false";
    e->is = Is::Bool;
    e->number = b;
    return e;
}
Expr undefined() {
    static const Expr e = make("undefined", 20, Is::Undefined);
    return e;
}
Expr binary(const Expr& a, const Expr& b, const std::string& op, int binds) {
    auto e = std::make_shared<Expression>();
    e->text = in_brackets(a, binds) + " " + op + " " + in_brackets(b, binds, true);
    e->binds = binds;
    e->is = Is::Binary;
    e->name = op;
    e->a = a;
    e->b = b;
    return e;
}
Expr negated(const Expr& c) {
    if (c->is == Is::Not) return c->a;
    if (c->is == Is::Binary) {
        // Not < and >: with NaN their opposites are something else
        static const std::map<std::string, std::string> opposite = {{"==", "!="}, {"!=", "=="}, {"===", "!=="}, {"!==", "==="}};
        if (const auto o = opposite.find(c->name); o != opposite.end()) return binary(c->a, c->b, o->second, 10);
    }
    if (c->is == Is::Bool) return bool_of(c->number == 0);
    auto e = std::make_shared<Expression>();
    e->text = "!" + in_brackets(c, 15);
    e->binds = 15;
    e->is = Is::Not;
    e->a = c;
    return e;
}

bool in_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }

// Takes texts apart that were put together here.
struct Scan {
    std::string_view s;
    bool take(std::string_view t) {
        if (!s.starts_with(t)) return false;
        s.remove_prefix(t.size());
        return true;
    }
    std::string word(bool dots = false) {
        size_t n = 0;
        while (n < s.size() && (in_word(s[n]) || (dots && s[n] == '.'))) ++n;
        std::string w(s.substr(0, n));
        s.remove_prefix(n);
        return w;
    }
    std::string path() { return word(true); }
    bool done() const { return s.empty(); }
};

bool is_identifier(std::string_view s) {
    return !s.empty() && !std::isdigit(static_cast<unsigned char>(s[0])) && std::all_of(s.begin(), s.end(), in_word);
}
bool is_path(std::string_view s) {
    for (;;) {
        const size_t dot = s.find('.');
        if (!is_identifier(s.substr(0, dot))) return false;
        if (dot == s.npos) return true;
        s.remove_prefix(dot + 1);
    }
}

Expr member(const Expr& object, const Expr& name) {
    if (name->is == Is::String && is_identifier(name->name)) return make(in_brackets(object, 18) + "." + name->name, 18);
    return make(in_brackets(object, 18) + "[" + name->text + "]", 18);
}
Expr variable(const Expr& name) {
    if (name->is == Is::String && is_path(name->name)) return make(name->name, 20, Is::Variable);
    return make("eval(" + name->text + ")", 18, Is::Call);
}
std::string joined(const std::vector<Expr>& list) {
    std::string out;
    for (const auto& e : list) out += (out.empty() ? "" : ", ") + in_brackets(e, 4);
    return out;
}

std::string assignment(const std::string& target, const Expr& v) {
    if ((v->is == Is::Increment || v->is == Is::Decrement) && v->a->text == target) return target + (v->is == Is::Increment ? "++;" : "--;");
    static const std::set<std::string> with = {"+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>"};
    if (v->is == Is::Binary && v->a->text == target && with.count(v->name)) return target + " " + v->name + "= " + in_brackets(v->b, 3) + ";";
    return target + " = " + in_brackets(v, 3) + ";";
}

// "x = 1;" or "var x = 1;": the variable it sets
std::optional<std::string> simple_assignment(const Statement& s) {
    if (s.is != St::Line || !s.text.ends_with(";")) return {};
    Scan t{std::string_view(s.text).substr(0, s.text.size() - 1)};
    t.take("var ");
    const std::string name = t.path();
    if (name.empty() || !t.take(" = ") || t.s.find(';') != t.s.npos) return {};
    return name;
}

// Lines that can go into the last part of a for ( )
bool plain_lines(const Body& body) {
    return std::all_of(body.begin(), body.end(), [](const Statement& s) {
        return s.is == St::Line && s.text.ends_with(";") && s.text.find('\1') == std::string::npos;
    });
}

void replace_in(Body& body, const std::string& from, const std::string& to) {
    auto one = [&](std::string& s) {
        for (size_t at = 0; (at = s.find(from, at)) != s.npos; at += to.size()) s.replace(at, from.size(), to);
    };
    for (auto& s : body) {
        one(s.text);
        for (auto& h : s.heads) one(h);
        replace_in(s.body, from, to);
        if (s.otherwise) replace_in(*s.otherwise, from, to);
    }
}

class Decompiler {
public:
    explicit Decompiler(std::vector<GfxAction> actions) : in_(std::move(actions)) {
        for (size_t i = 0; i < in_.size(); ++i) {
            index_[in_[i].offset] = static_cast<int>(i);
            if ((in_[i].code == 0x99 || in_[i].code == 0x9D) && in_[i].target <= in_[i].offset) back_[in_[i].target].push_back(static_cast<int>(i));
        }
        end_ = in_.empty() ? 0 : in_.back().end;
        index_[end_] = size();
    }

    GfxSource source() {
        Scope scope;
        Body body = whole(0, size(), scope);
        body = classes(std::move(body));
        GfxSource out;
        print(body, 0, out.lines);
        out.complete = complete_;
        return out;
    }

private:
    // What a function's body knows: the names of its registers and the constant pool
    struct Scope {
        std::map<int, std::string> registers;
        bool numbered = false;  // function2, whose registers are its own
        std::set<int> declared;
        std::shared_ptr<const std::vector<std::string>> pool = std::make_shared<std::vector<std::string>>();

        std::string name(int r) const {
            if (const auto n = registers.find(r); n != registers.end()) return n->second;
            return numbered ? "_loc" + std::to_string(r) + "_" : "register" + std::to_string(r);
        }
    };
    struct Loop {
        std::set<size_t> breaks;
        std::optional<size_t> next;  // where continue goes
        bool leaves(size_t t) const { return breaks.count(t) || next == t; }
    };
    // Printed where the mark \1n\1 stands
    struct Function { std::string head; Body body; };

    std::vector<GfxAction> in_;
    std::map<size_t, int> index_;
    std::map<size_t, std::vector<int>> back_;  // the targets of jumps back: where loops start
    size_t end_ = 0;
    std::vector<Function> functions_;
    bool complete_ = true;

    int size() const { return static_cast<int>(in_.size()); }
    const GfxAction& at(int i) const {
        if (i < 0 || i >= size()) throw Unstructured("the actions end early");
        return in_[static_cast<size_t>(i)];
    }
    bool is(int i, uint8_t code) const { return i >= 0 && i < size() && in_[static_cast<size_t>(i)].code == code; }
    bool jumps_to(int i, uint8_t code, size_t target) const { return is(i, code) && in_[static_cast<size_t>(i)].target == target; }
    bool pushes(int i, Kind kind, std::optional<int> number = {}) const {
        if (!is(i, 0x96)) return false;
        const auto& v = in_[static_cast<size_t>(i)].values;
        return v.size() == 1 && v[0].kind == kind && (!number || v[0].number == *number);
    }
    int index(size_t offset) const {
        const auto i = index_.find(offset);
        if (i == index_.end()) throw Unstructured("a jump goes into the middle of an action, at " + std::to_string(offset));
        return i->second;
    }
    int index_or(size_t offset, int otherwise) const {
        const auto i = index_.find(offset);
        return i == index_.end() ? otherwise : i->second;
    }

    static Expr pop(Stack& st) {
        if (st.empty()) return undefined();
        Expr e = std::move(st.back());
        st.pop_back();
        return e;
    }

    // A block or a function's body from beginning to end; as its actions where that fails
    Body whole(int from, int to, Scope& scope) {
        try {
            Stack st;
            Body body = run(from, to, scope, nullptr, st);
            for (const auto& v : st)  // unusual; nothing is lost
                if (v->is != Is::Undefined && v->is != Is::List) body.push_back(line(v->text + "; // left on the stack"));
            return body;
        } catch (const Unstructured& e) {
            complete_ = false;
            Body body{line(std::string("// could not turn this into ActionScript (") + e.what() + "); its actions:")};
            for (int i = from; i < to; ++i) {
                const auto& a = at(i);
                std::string text = "//   " + std::to_string(a.offset) + ": " + (action_name(a.code) ? action_name(a.code) : "unknown");
                for (const auto& v : a.values) {
                    const auto n = static_cast<size_t>(std::max(0.0, v.number));
                    text += " " + (v.kind == Kind::String ? quoted(v.text)
                                   : v.kind == Kind::Constant ? (n < scope.pool->size() ? quoted((*scope.pool)[n]) : "c[" + std::to_string(n) + "]")
                                   : v.kind == Kind::Register ? scope.name(static_cast<int>(n))
                                   : v.kind == Kind::Null ? "null" : v.kind == Kind::Undefined ? "undefined"
                                   : v.kind == Kind::Bool ? (n ? "true" : "false") : number_text(v.number, v.kind == Kind::Float));
                }
                if (a.code == 0x99 || a.code == 0x9D) text += " " + std::to_string(a.target);
                if (a.code != 0x88) for (const auto& s : a.strings) text += " " + quoted(s);
                for (uint32_t n : a.numbers) text += " " + std::to_string(n);
                body.push_back(line(text));
            }
            return body;
        }
    }

    Body run(int i, int to, Scope& scope, const Loop* loop, Stack& st, int not_a_loop = -1) {
        Body out;
        std::optional<std::pair<size_t, std::string>> tell;  // tellTarget: from which statement, whom
        auto end_tell = [&] {
            if (!tell) return;
            const auto from = out.begin() + static_cast<ptrdiff_t>(std::min(tell->first, out.size()));
            Body body(std::make_move_iterator(from), std::make_move_iterator(out.end()));
            out.erase(from, out.end());
            out.push_back(block_of("tellTarget(" + tell->second + ")", std::move(body)));
            tell.reset();
        };
        while (i < to) {
            const GfxAction& x = at(i);
            if (const auto b = back_.find(x.offset); b != back_.end() && i != not_a_loop) {
                int last = -1;
                for (int j : b->second) if (i <= j && j < to) last = std::max(last, j);
                if (last >= 0) {
                    i = a_loop(i, last, scope, st, out);
                    continue;
                }
            }
            switch (x.code) {
                case 0x00: ++i; break;
                case 0x96:
                    for (const auto& v : x.values) st.push_back(pushed(v, scope));
                    ++i;
                    break;
                case 0x88: scope.pool = std::make_shared<std::vector<std::string>>(x.strings); ++i; break;
                case 0x9D: i = branch(i, to, scope, loop, st, out); break;
                case 0x99: {
                    const size_t t = x.target;
                    std::optional<int> r;
                    if (t > x.end) r = for_loop(i, to, scope, st, out);
                    if (!r && t > x.end) r = entered_loop(i, to, scope, st, out);
                    if (r) { i = *r; break; }
                    if (loop && loop->breaks.count(t)) out.push_back(line("break;"));
                    else if (loop && loop->next == t) out.push_back(line("continue;"));
                    else if (t != x.end) throw Unstructured("a jump to " + std::to_string(t));
                    ++i;
                    break;
                }
                case 0x9B: case 0x8E: {
                    const int from = index(x.end), after = index(x.end + x.function->size);
                    const Expr f = function(x, from, after, scope);
                    if (!x.function->name.empty()) out.push_back(line(f->text));
                    else st.push_back(f);
                    i = after;
                    break;
                }
                case 0x94: {
                    const Expr o = pop(st);
                    const int after = index(x.end + x.numbers[0]);
                    Stack inner;
                    out.push_back(block_of("with (" + o->text + ")", run(i + 1, after, scope, loop, inner)));
                    i = after;
                    break;
                }
                case 0x8F: i = a_try(i, scope, loop, out); break;
                case 0x8B:
                    if (!x.strings[0].empty()) tell.emplace(out.size(), quoted(x.strings[0]));
                    else end_tell();
                    ++i;
                    break;
                case 0x20: {
                    const Expr t = pop(st);
                    if (t->is == Is::String && t->name.empty() && tell) end_tell();
                    else tell.emplace(out.size(), t->text);
                    ++i;
                    break;
                }
                default: i += simple(x, i, scope, st, out);
            }
        }
        end_tell();
        return out;
    }

    static Expr pushed(const GfxPushValue& v, const Scope& scope) {
        const auto n = static_cast<size_t>(std::max(0.0, v.number));
        switch (v.kind) {
            case Kind::String: return string_of(v.text);
            case Kind::Null: return make("null", 20, Is::Null);
            case Kind::Undefined: return undefined();
            case Kind::Bool: return bool_of(v.number != 0);
            case Kind::Register: return make(scope.name(static_cast<int>(n)), 20, Is::Register);
            case Kind::Constant: return n < scope.pool->size() ? string_of((*scope.pool)[n]) : make("constant" + std::to_string(n));
            default: return number_of(v.number, v.kind == Kind::Float);
        }
    }

    // What is left above `depth` becomes statements, if it is calls and the like
    static bool settle(Body& body, Stack& st, size_t depth) {
        for (size_t i = depth; i < st.size(); ++i)
            if (st[i]->is != Is::Call && st[i]->is != Is::New && st[i]->is != Is::Assign) return false;
        for (size_t i = depth; i < st.size(); ++i) body.push_back(line(st[i]->text + ";"));
        st.resize(depth);
        return true;
    }

    static Statement if_of(std::string condition, Body then, std::optional<Body> otherwise = {}) {
        return {St::If, std::move(condition), std::move(then), std::move(otherwise), {}};
    }

    int branch(int i, int to, Scope& scope, const Loop* loop, Stack& st, Body& out) {
        const GfxAction& x = at(i);
        const size_t t = x.target;
        const Expr c = pop(st);
        if (t <= x.offset) throw Unstructured("a branch goes back outside a loop");
        if (loop && loop->leaves(t)) {
            out.push_back(block_of("if (" + c->text + ")", {line(loop->breaks.count(t) ? "break;" : "continue;")}));
            return i + 1;
        }
        const int T = index(t);
        if (T > to) throw Unstructured("a branch leaves its block");
        if (c->is == Is::Binary && c->name == "===" && c->a->is == Is::Assign && c->a->reg >= 0 &&
            (c->a->name.starts_with("_loc") || c->a->name.starts_with("register")))
            if (const auto r = a_switch(i, to, scope, loop, c, out)) return *r;

        // a && b, a || b: <a>, dup, [not], branch L, pop, <b>, L:
        if (is(i + 1, 0x17) && !st.empty()) {
            const char* op = is(i - 1, 0x4C) ? "||" : is(i - 1, 0x12) && is(i - 2, 0x4C) ? "&&" : nullptr;
            if (op) {
                const Expr a = pop(st);
                Stack second;
                if (!run(i + 2, T, scope, loop, second).empty() || second.size() != 1) throw Unstructured("statements within && or ||");
                st.push_back(binary(a, second[0], op, *op == '&' ? 6 : 5));
                return T;
            }
        }
        const size_t depth = st.size();
        // if and else, or a ? b : c
        if (T - 1 > i && is(T - 1, 0x99) && at(T - 1).target > t && !(loop && loop->leaves(at(T - 1).target))) {
            const size_t end = at(T - 1).target;
            int E = index(end);
            // The first part of an inner if can jump to where the outer one ends: the outer first part ends here,
            // with a jump of its own to there.
            if (E > to && jumps_to(to, 0x99, end)) E = to;
            if (E > to) throw Unstructured("an else leaves its block");
            Stack first = st, second = st;
            Body then = run(i + 1, T - 1, scope, loop, first), otherwise = run(T, E, scope, loop, second);
            if (then.empty() && otherwise.empty() && first.size() == depth + 1 && second.size() == depth + 1) {
                st.push_back(make(in_brackets(negated(c), 5) + " ? " + in_brackets(first.back(), 4) + " : " + in_brackets(second.back(), 4), 4));
                return E;
            }
            if (first.size() > depth) settle(then, first, depth);
            if (second.size() > depth) settle(otherwise, second, depth);
            if (first.size() != depth || second.size() != depth) throw Unstructured("an if and its else leave values on the stack");
            out.push_back(if_of(negated(c)->text, std::move(then), std::move(otherwise)));
            return E;
        }
        Stack inner = st;
        Body then = run(i + 1, T, scope, loop, inner);
        if (inner.size() > depth && settle(then, inner, depth)) {
            // The Flash compiler sometimes leaves a call's result in the block and drops it after the place where
            // both ways meet, where the other way drops nothing.
            out.push_back(if_of(negated(c)->text, std::move(then)));
            return T < to && is(T, 0x17) ? T + 1 : T;
        }
        if (inner.size() != depth) throw Unstructured("an if leaves values on the stack, at " + std::to_string(x.offset));
        out.push_back(if_of(negated(c)->text, std::move(then)));
        return T;
    }

    // "i = 0;" before a loop whose condition has i goes into its for ( )
    static std::string take_start(Body& out, const std::string& condition) {
        if (out.empty()) return {};
        const auto name = simple_assignment(out.back());
        if (!name || condition.find(*name) == condition.npos) return {};
        std::string s = out.back().text;
        s.pop_back();
        out.pop_back();
        return s;
    }
    static std::string steps(const Body& body) {
        std::string s;
        for (const auto& l : body) s += (s.empty() ? "" : ", ") + l.text.substr(0, l.text.size() - 1);
        return s;
    }

    // for (a; b; c) by the Flash editor: a; jump TEST; NEXT: c; TEST: b; not; branch END; body; jump NEXT; END:
    std::optional<int> for_loop(int i, int to, Scope& scope, const Stack& st, Body& out) {
        const int h = i + 1;
        if (h >= to) return {};
        const auto b = back_.find(at(h).offset);
        if (b == back_.end()) return {};
        int j = -1;
        for (int n : b->second) if (h < n && n < to) j = std::max(j, n);
        if (j < 0 || !is(j, 0x99)) return {};
        const int test = index_or(at(i).target, -1);
        if (test <= h || test >= j) return {};
        const size_t end = at(j).end;
        int k = test;
        while (k < j && !jumps_to(k, 0x9D, end)) ++k;
        if (k == j) return {};
        Body next, before;
        Stack next_st = st, test_st = st;
        try {
            next = run(h, test, scope, nullptr, next_st, h);
            before = run(test, k, scope, nullptr, test_st);
        } catch (const Unstructured&) {
            return {};
        }
        if (!before.empty() || test_st.size() != st.size() + 1 || next_st.size() != st.size() || !plain_lines(next)) return {};
        const std::string condition = negated(test_st.back())->text;
        const Loop loop{{end}, at(h).offset};
        Stack inner = st;
        Body body = run(k + 1, j, scope, &loop, inner);
        const std::string start = take_start(out, condition);
        out.push_back(block_of("for (" + start + "; " + condition + "; " + steps(next) + ")", std::move(body)));
        return j + 1;
    }

    // A loop entered behind its test, which the first round therefore does not make:
    // jump BODY; TEST: b; branch END; BODY: ...; jump TEST; END:
    std::optional<int> entered_loop(int i, int to, Scope& scope, const Stack& st, Body& out) {
        const int h = i + 1;
        if (h >= to) return {};
        const auto u = back_.find(at(h).offset);
        if (u == back_.end()) return {};
        int j = -1;
        for (int n : u->second) if (h <= n && n < to) j = std::max(j, n);
        if (j < 0 || !is(j, 0x99)) return {};
        const int b = index_or(at(i).target, -1);
        const size_t end = at(j).end;
        if (b <= h || b > j || !jumps_to(b - 1, 0x9D, end)) return {};
        Stack test = st;
        try {
            if (!run(h, b - 1, scope, nullptr, test, h).empty()) return {};
        } catch (const Unstructured&) {
            return {};
        }
        if (test.size() != st.size() + 1) return {};
        const Loop loop{{end}, at(h).offset};
        Stack inner = st;
        Body body = run(b, j, scope, &loop, inner);
        out.push_back({St::Do, negated(test.back())->text, std::move(body), {}, {}});
        return j + 1;
    }

    static bool acts(uint8_t code) {
        static const std::set<uint8_t> codes = {0x1D, 0x4F, 0x3C, 0x41, 0x3E, 0x2A, 0x26, 0x17, 0x23, 0x24, 0x25, 0x27, 0x28, 0x04,
                                                0x05, 0x06, 0x07, 0x81, 0x8C, 0x9F, 0x83, 0x9A, 0x8B, 0x20};
        return codes.count(code) > 0;
    }
    static bool moves(uint8_t code) { return code == 0x99 || code == 0x9D || code == 0x9B || code == 0x8E || code == 0x94 || code == 0x8F; }
    bool equals(int i) const { return is(i, 0x0E) || is(i, 0x49); }

    int a_loop(int i, int j, Scope& scope, Stack& st, Body& out) {
        const size_t head = at(i).offset, end = at(j).end;
        const Loop loop{{end}, head};
        if (is(j, 0x9D)) {
            Stack inner = st;
            Body body = run(i, j, scope, &loop, inner, i);
            if (inner.size() != st.size() + 1) throw Unstructured("a do has no condition");
            out.push_back({St::Do, inner.back()->text, std::move(body), {}, {}});
            return j + 1;
        }
        // for (x in o): the names are on the stack, with a null below them. A break leaves the rest of them there,
        // and a loop behind this one drops them.
        const int k = index(end);
        const int cleaned = pushes(k, Kind::Null) && equals(k + 1) && is(k + 2, 0x12) && k + 3 < size() && jumps_to(k + 3, 0x9D, at(k).offset) ? k + 4 : -1;
        if (!st.empty() && st.back()->is == Is::List && is(i, 0x87) && i + 3 < j && pushes(i + 1, Kind::Null) && equals(i + 2) && is(i + 3, 0x9D) &&
            (at(i + 3).target == end || (cleaned > 0 && at(i + 3).target == at(k + 3).end))) {
            const Expr object = pop(st);
            const int r = static_cast<int>(at(i).numbers[0]);
            const std::string item("\0item", 5);
            const auto saved = scope.registers;
            scope.registers[r] = item;
            Loop each = loop;
            if (cleaned > 0) each.breaks.insert(at(cleaned - 1).end);
            Stack inner;
            Body body = run(i + 4, j, scope, &each, inner);
            scope.registers = saved;
            std::string name = "item", declared;
            if (!body.empty() && body[0].is == St::Line) {
                Scan s{body[0].text};
                const bool var = s.take("var ");
                const std::string n = s.path();
                if (!n.empty() && s.s == " = " + item + ";") {
                    name = n;
                    if (var) declared = "var ";
                    body.erase(body.begin());
                }
            }
            replace_in(body, item, name);
            out.push_back(block_of("for (" + declared + name + " in " + object->text + ")", std::move(body)));
            return cleaned > 0 ? cleaned : k;
        }
        // while (c): the condition first, then a branch out
        for (int b = i; b < j; ++b) {
            if (jumps_to(b, 0x9D, end)) {
                Stack test = st;
                if (run(i, b, scope, nullptr, test, i).empty() && test.size() == st.size() + 1) {
                    const std::string condition = negated(test.back())->text;
                    const auto declared = scope.declared;
                    const size_t functions = functions_.size();
                    try {
                        Stack inner = st;
                        Body body = run(b + 1, j, scope, &loop, inner);
                        out.push_back(block_of("while (" + condition + ")", std::move(body)));
                        return j + 1;
                    } catch (const Unstructured&) {
                        scope.declared = declared;
                        functions_.resize(functions);
                    }
                    // A for: continue jumps to the steps at the end of the body, which have no jumps of their own.
                    int from = j;
                    while (from > b + 1 && !moves(at(from - 1).code)) --from;
                    int next = -1;
                    for (int n = b + 1; n < from; ++n)
                        if (is(n, 0x99) && at(n).target > at(n).offset)
                            if (const int t = index_or(at(n).target, -1); from <= t && t < j) next = next < 0 ? t : std::min(next, t);
                    if (next >= 0) {
                        const Loop with_steps{{end}, at(next).offset};
                        Stack inner = st, after = st;
                        Body body = run(b + 1, next, scope, &with_steps, inner);
                        const Body last = run(next, j, scope, nullptr, after);
                        if (plain_lines(last) && after.size() == st.size()) {
                            const std::string start = take_start(out, condition);
                            out.push_back(block_of("for (" + start + "; " + condition + "; " + steps(last) + ")", std::move(body)));
                            return j + 1;
                        }
                    }
                    Stack inner = st;
                    Body body = run(b + 1, j, scope, &loop, inner);
                    out.push_back(block_of("while (" + condition + ")", std::move(body)));
                    return j + 1;
                }
                break;
            }
            if (moves(at(b).code) || acts(at(b).code)) break;
        }
        Stack inner = st;
        out.push_back(block_of("while (true)", run(i, j, scope, &loop, inner, i)));
        return j + 1;
    }

    // switch (x): <x>, store in R; <v1> ===; branch L1; R, <v2> ===; branch L2; ...; jump REST; L1: ...
    std::optional<int> a_switch(int i, int to, Scope& scope, const Loop* loop, const Expr& c, Body& out) {
        const std::string reg = c->a->name;
        std::vector<std::pair<Expr, size_t>> cases{{c->b, at(i).target}};
        size_t rest = 0;
        int k = i + 1;
        for (;;) {
            if (k >= to) return {};
            if (is(k, 0x99)) {
                rest = at(k).target;
                break;
            }
            int n = k;
            while (n < to && !is(n, 0x9D) && !is(n, 0x99) && !acts(at(n).code)) ++n;
            if (n >= to || !is(n, 0x9D)) return {};
            Stack test;
            try {
                if (!run(k, n, scope, nullptr, test).empty()) return {};
            } catch (const Unstructured&) {
                return {};
            }
            if (test.size() != 1 || test[0]->is != Is::Binary || test[0]->name != "===" || test[0]->a->text != reg) return {};
            cases.emplace_back(test[0]->b, at(n).target);
            k = n + 1;
        }
        std::set<size_t> all{rest};
        for (const auto& [v, t] : cases) all.insert(t);
        const std::vector<size_t> starts(all.begin(), all.end());
        if (starts[0] != at(k).end) return {};
        const size_t limit = to < size() ? at(to).offset : end_;
        // It ends where the breaks go: the jumps before the cases that are not the outer loop's. Without any it
        // ends where the jump behind the comparisons goes.
        std::vector<std::pair<size_t, int>> ends;  // and how often
        for (size_t n = 1; n < starts.size(); ++n) {
            const int before = index(starts[n]) - 1;
            if (!is(before, 0x99)) continue;
            const size_t t = at(before).target;
            if (t <= starts.back() || t > limit || (loop && loop->leaves(t))) continue;
            const auto known = std::find_if(ends.begin(), ends.end(), [&](const auto& e) { return e.first == t; });
            if (known == ends.end()) ends.emplace_back(t, 1);
            else ++known->second;
        }
        size_t end = rest;
        int most = 0;
        for (const auto& [t, n] : ends)
            if (n > most) {
                end = t;
                most = n;
            }
        if (index_or(end, to + 1) > to) return {};
        std::vector<size_t> labels;
        for (size_t t : starts) if (t < end) labels.push_back(t);
        const Loop inside{{end}, loop ? loop->next : std::nullopt};
        Body body;
        for (size_t n = 0; n < labels.size(); ++n) {
            Statement s{St::Case, {}, {}, {}, {}};
            for (const auto& [v, t] : cases) if (t == labels[n]) s.heads.push_back("case " + v->text + ":");
            if (labels[n] == rest && rest != end) s.heads.push_back("default:");
            Stack st;
            s.body = run(index(labels[n]), index(n + 1 < labels.size() ? labels[n + 1] : end), scope, &inside, st);
            body.push_back(std::move(s));
        }
        out.push_back({St::Switch, c->a->a->text, std::move(body), {}, {}});
        return index(end);
    }

    int a_try(int i, Scope& scope, const Loop* loop, Body& out) {
        const GfxAction& x = at(i);
        const bool has_catch = x.numbers[0] & 1, has_finally = x.numbers[0] & 2;
        const size_t p1 = x.end + x.numbers[1], p2 = p1 + (has_catch ? x.numbers[2] : 0), p3 = p2 + (has_finally ? x.numbers[3] : 0);
        size_t after = p3;
        int e = index(p1);
        if (e - 1 > i && is(e - 1, 0x99) && at(e - 1).target >= p2) {  // over the catch
            after = std::max(after, at(e - 1).target);
            --e;
        }
        Statement all{St::Sequence, {}, {}, {}, {}};
        auto part = [&](const std::string& head, int from, int to) {
            Stack st;
            all.body.push_back(block_of(head, run(from, to, scope, loop, st)));
        };
        part("try", i + 1, e);
        if (has_catch) {
            if (auto typed = typed_catches(index(p1), index(p2), x, scope, loop)) {
                for (auto& c : *typed) all.body.push_back(std::move(c));
            } else {
                int c1 = index(p2);
                if (c1 - 1 > index(p1) && is(c1 - 1, 0x99) && at(c1 - 1).target >= p2) --c1;
                part("catch (" + (x.numbers[0] & 4 ? scope.name(static_cast<int>(x.numbers[4])) : x.strings[0]) + ")", index(p1), c1);
            }
        }
        if (has_finally) part("finally", index(p2), index(p3));
        out.push_back(std::move(all));
        return index(after);
    }

    // catch (e:Type): <Type>, <caught>, cast; dup; null ==; branch NEXT; <e>, swap; var e = ...; body; jump END;
    // NEXT: another one, or pop; <caught>; throw
    std::optional<Body> typed_catches(int k, int to, const GfxAction& x, Scope& scope, const Loop* loop) {
        if (!(x.numbers[0] & 4)) return {};
        const int r = static_cast<int>(x.numbers[4]);
        Body out;
        for (;;) {
            if (k + 10 >= to) return {};
            if (!(is(k, 0x96) && at(k).values.size() == 1 && is(k + 1, 0x1C) && pushes(k + 2, Kind::Register, r) && is(k + 3, 0x2B) && is(k + 4, 0x4C) &&
                  pushes(k + 5, Kind::Null) && equals(k + 6) && is(k + 7, 0x9D) && is(k + 8, 0x96) && at(k + 8).values.size() == 1 && is(k + 9, 0x4D) &&
                  is(k + 10, 0x3C)))
                return {};
            auto name = [&](int i) {
                const Expr e = pushed(at(i).values[0], scope);
                return e->is == Is::String ? e->name : e->text;
            };
            const int next = index(at(k + 7).target);
            const int end = is(next - 1, 0x99) ? next - 1 : next;
            Stack st;
            const std::string head = "catch (" + name(k + 8) + ":" + name(k) + ")";
            out.push_back(block_of(head, run(k + 11, end, scope, loop, st)));
            if (next + 2 <= to && is(next, 0x17) && pushes(next + 1, Kind::Register, r) && is(next + 2, 0x2A)) return out;
            k = next;
        }
    }

    Expr function(const GfxAction& x, int from, int to, const Scope& outer) {
        const auto& f = *x.function;
        Scope scope;
        scope.pool = outer.pool;
        scope.numbered = x.code == 0x8E;
        if (scope.numbered) {
            int n = 1;
            for (const auto& [bit, name] : {std::pair{0x01, "this"}, {0x04, "arguments"}, {0x10, "super"}, {0x40, "_root"}, {0x80, "_parent"}, {0x100, "_global"}})
                if (f.flags & bit) scope.registers[n++] = name;
            for (const auto& [r, name] : f.parameters) if (r) scope.registers[r] = name;
        }
        Body body = whole(from, to, scope);
        std::string head = "function" + (f.name.empty() ? "" : " " + f.name) + "(";
        for (size_t i = 0; i < f.parameters.size(); ++i) head += (i ? ", " : "") + f.parameters[i].second;
        functions_.push_back({head + ")", std::move(body)});
        return make("\1" + std::to_string(functions_.size() - 1) + "\1");
    }

    static std::vector<Expr> pop_list(Stack& st, const Expr& count) {
        const double n = count->number;
        if (count->is != Is::Number || n != std::trunc(n) || n < 0 || n > static_cast<double>(st.size())) throw Unstructured("the number of arguments is not known");
        std::vector<Expr> out;
        for (int i = static_cast<int>(n); i > 0; --i) out.push_back(pop(st));
        return out;
    }

    // An assignment whose value is pushed from its register right after: one within an expression
    bool goes_on(const Expr& v, int i) const { return v->is == Is::Assign && v->reg >= 0 && pushes(i + 1, Kind::Register, v->reg); }

    static std::string property(const Expr& p) {
        static const char* names[] = {"_x", "_y", "_xscale", "_yscale", "_currentframe", "_totalframes", "_alpha", "_visible", "_width", "_height", "_rotation",
                                      "_target", "_framesloaded", "_name", "_droptarget", "_url", "_highquality", "_focusrect", "_soundbuftime", "_quality",
                                      "_xmouse", "_ymouse"};
        return p->is == Is::Number && p->number >= 0 && p->number < 22 && p->number == std::trunc(p->number) ? names[static_cast<int>(p->number)] : p->text;
    }

    // Actions without jumps. Returns how many were taken.
    int simple(const GfxAction& x, int i, Scope& scope, Stack& st, Body& out) {
        auto pop1 = [&] { return pop(st); };
        auto say = [&](std::string s) { out.push_back(line(std::move(s))); };
        auto call = [&](std::string s) { st.push_back(make(std::move(s), 18, Is::Call)); };
        static const std::map<uint8_t, std::pair<const char*, int>> operators = {
            {0x0A, {"+", 13}}, {0x0B, {"-", 13}}, {0x0C, {"*", 14}}, {0x0D, {"/", 14}}, {0x0E, {"==", 10}}, {0x0F, {"<", 11}}, {0x10, {"and", 6}},
            {0x11, {"or", 5}}, {0x13, {"eq", 10}}, {0x21, {"add", 13}}, {0x29, {"lt", 11}}, {0x3F, {"%", 14}}, {0x47, {"+", 13}}, {0x48, {"<", 11}},
            {0x49, {"==", 10}}, {0x60, {"&", 9}}, {0x61, {"|", 7}}, {0x62, {"^", 8}}, {0x63, {"<<", 12}}, {0x64, {">>", 12}}, {0x65, {">>>", 12}},
            {0x66, {"===", 10}}, {0x67, {">", 11}}, {0x68, {"gt", 11}}, {0x54, {"instanceof", 11}}};
        if (const auto o = operators.find(x.code); o != operators.end()) {
            const Expr b = pop1(), a = pop1();
            st.push_back(binary(a, b, o->second.first, o->second.second));
            return 1;
        }
        static const std::map<uint8_t, const char*> calls = {{0x4A, "Number"}, {0x4B, "String"}, {0x18, "int"}, {0x14, "length"}, {0x31, "mblength"}, {0x32, "ord"},
                                                             {0x33, "chr"}, {0x36, "mbord"}, {0x37, "mbchr"}, {0x30, "random"}, {0x45, "targetPath"}};
        if (const auto c = calls.find(x.code); c != calls.end()) {
            call(std::string(c->second) + "(" + pop1()->text + ")");
            return 1;
        }
        switch (x.code) {
            case 0x12: st.push_back(negated(pop1())); break;
            case 0x17: {
                const Expr v = pop1();
                switch (v->is) {
                    case Is::String: case Is::Number: case Is::Null: case Is::Undefined: case Is::Bool: case Is::Register: case Is::Variable: case Is::List: break;
                    default: say(v->text + ";");
                }
                break;
            }
            case 0x4C: { const Expr v = pop1(); st.push_back(v); st.push_back(v); break; }
            case 0x4D: { const Expr b = pop1(), a = pop1(); st.push_back(b); st.push_back(a); break; }
            case 0x1C: st.push_back(variable(pop1())); break;
            case 0x1D: case 0x4F: {
                const Expr v = pop1(), n = pop1();
                const std::string target = x.code == 0x1D ? variable(n)->text : member(pop1(), n)->text;
                if (goes_on(v, i)) {
                    st.push_back(make(target + " = " + in_brackets(v->a, 3), 3, Is::Assign));
                    return 2;
                }
                say(assignment(target, v));
                break;
            }
            case 0x3C: { const Expr v = pop1(), n = pop1(); say("var " + variable(n)->text + " = " + in_brackets(v, 3) + ";"); break; }
            case 0x41: say("var " + variable(pop1())->text + ";"); break;
            case 0x4E: { const Expr n = pop1(), o = pop1(); st.push_back(member(o, n)); break; }
            case 0x87: {
                const Expr v = pop1();
                const int r = static_cast<int>(x.numbers[0]);
                const std::string name = scope.name(r);
                const bool own = scope.numbered && !scope.registers.count(r);
                if (is(i + 1, 0x17)) {  // stored and dropped: a statement
                    say(own && scope.declared.insert(r).second ? "var " + name + " = " + in_brackets(v, 3) + ";" : assignment(name, v));
                    st.push_back(make(name, 20, Is::Register));
                } else {
                    if (own) scope.declared.insert(r);
                    auto e = std::make_shared<Expression>();
                    e->text = name + " = " + in_brackets(v, 3);
                    e->binds = 3;
                    e->is = Is::Assign;
                    e->name = name;
                    e->reg = r;
                    e->a = v;
                    st.push_back(e);
                }
                break;
            }
            case 0x3D: case 0x40: {  // call or new, by name
                const Expr n = pop1(), count = pop1();
                const std::string list = joined(pop_list(st, count));
                const std::string name = n->is == Is::String && is_path(n->name) ? n->name : "eval(" + n->text + ")";
                if (x.code == 0x3D) call(name + "(" + list + ")");
                else st.push_back(make("new " + name + "(" + list + ")", 17, Is::New));
                break;
            }
            case 0x52: case 0x53: {  // of an object
                const Expr n = pop1(), o = pop1(), count = pop1();
                const std::string list = joined(pop_list(st, count));
                const bool itself = n->is == Is::Undefined || (n->is == Is::String && n->name.empty());
                const std::string what = (itself ? in_brackets(o, 18) : member(o, n)->text) + "(" + list + ")";
                if (x.code == 0x52) call(what);
                else st.push_back(make("new " + what, 17, Is::New));
                break;
            }
            case 0x42: { const Expr count = pop1(); st.push_back(make("[" + joined(pop_list(st, count)) + "]")); break; }
            case 0x43: {
                const Expr n = pop1();
                if (n->is != Is::Number) throw Unstructured("the size of an object is not known");
                std::string items;
                for (int k = 0; k < static_cast<int>(n->number); ++k) {
                    if (st.empty()) throw Unstructured("an object has fewer members than it says");
                    const Expr v = pop1(), name = pop1();
                    items += (k ? ", " : "") + (name->is == Is::String && is_identifier(name->name) ? name->name : name->text) + ": " + in_brackets(v, 4);
                }
                st.push_back(make("{" + items + "}"));
                break;
            }
            case 0x3E: { const Expr v = pop1(); say(v->is == Is::Undefined ? "return;" : "return " + v->text + ";"); break; }
            case 0x2A: say("throw " + pop1()->text + ";"); break;
            case 0x26: say("trace(" + pop1()->text + ");"); break;
            case 0x44: st.push_back(make("typeof " + in_brackets(pop1(), 15), 15)); break;
            case 0x3A: { const Expr n = pop1(), o = pop1(); st.push_back(make("delete " + member(o, n)->text, 15, Is::Call)); break; }
            case 0x3B: st.push_back(make("delete " + variable(pop1())->text, 15, Is::Call)); break;
            case 0x50: case 0x51: {
                auto e = std::make_shared<Expression>();
                e->a = pop1();
                e->text = in_brackets(e->a, 13) + (x.code == 0x50 ? " + 1" : " - 1");
                e->binds = 13;
                e->is = x.code == 0x50 ? Is::Increment : Is::Decrement;
                st.push_back(e);
                break;
            }
            case 0x15: case 0x35: {
                const Expr n = pop1(), from = pop1(), s = pop1();
                call(std::string(x.code == 0x15 ? "substring" : "mbsubstring") + "(" + s->text + ", " + from->text + ", " + n->text + ")");
                break;
            }
            case 0x34: call("getTimer()"); break;
            case 0x22: { const Expr p = pop1(), t = pop1(); call("getProperty(" + t->text + ", " + property(p) + ")"); break; }
            case 0x23: { const Expr v = pop1(), p = pop1(), t = pop1(); say("setProperty(" + t->text + ", " + property(p) + ", " + v->text + ");"); break; }
            case 0x24: { const Expr d = pop1(), n = pop1(), t = pop1(); say("duplicateMovieClip(" + t->text + ", " + n->text + ", " + d->text + ");"); break; }
            case 0x25: say("removeMovieClip(" + pop1()->text + ");"); break;
            case 0x27: {
                const Expr t = pop1(), lock = pop1(), limits = pop1();
                std::string s = "startDrag(" + t->text + ", " + lock->text;
                if ((limits->is == Is::Number || limits->is == Is::Bool) && limits->number != 0) {
                    const Expr y2 = pop1(), x2 = pop1(), y1 = pop1(), x1 = pop1();
                    s += ", " + x1->text + ", " + y1->text + ", " + x2->text + ", " + y2->text;
                }
                say(s + ");");
                break;
            }
            case 0x28: say("stopDrag();"); break;
            case 0x2B: { const Expr o = pop1(), c = pop1(); call(in_brackets(c, 18) + "(" + o->text + ")"); break; }
            case 0x2C: { const Expr c = pop1(), count = pop1(); say(c->text + " implements " + joined(pop_list(st, count)) + ";"); break; }
            case 0x69: { const Expr super = pop1(), sub = pop1(); say(sub->text + " extends " + super->text + ";"); break; }
            case 0x46: case 0x55: { const Expr o = pop1(); st.push_back(make(x.code == 0x55 ? o->text : variable(o)->text, 20, Is::List)); break; }
            case 0x04: say("nextFrame();"); break;
            case 0x05: say("prevFrame();"); break;
            case 0x06:
                if (!out.empty() && out.back().is == St::Line && out.back().text.starts_with("gotoAndStop(")) out.back().text.replace(0, 12, "gotoAndPlay(");
                else say("play();");
                break;
            case 0x07: say("stop();"); break;
            case 0x08: say("toggleHighQuality();"); break;
            case 0x09: say("stopAllSounds();"); break;
            case 0x81: say("gotoAndStop(" + std::to_string(x.numbers[0] + 1) + ");"); break;
            case 0x8C: say("gotoAndStop(" + quoted(x.strings[0]) + ");"); break;
            case 0x9F: {
                Expr f = pop1();
                if (x.numbers[1]) f = binary(f, number_of(x.numbers[1]), "+", 13);
                say(std::string(x.numbers[0] & 1 ? "gotoAndPlay(" : "gotoAndStop(") + f->text + ");");
                break;
            }
            case 0x83: say("getURL(" + quoted(x.strings[0]) + (x.strings[1].empty() ? "" : ", " + quoted(x.strings[1])) + ");"); break;
            case 0x9A: {
                const Expr t = pop1(), u = pop1();
                static const char* methods[] = {"", ", \"GET\"", ", \"POST\"", ""};
                const uint32_t f = x.numbers[0];
                say(std::string(f & 0x80 ? "loadVariables(" : f & 0x40 ? "loadMovie(" : "getURL(") + u->text + ", " + t->text + methods[f & 3] + ");");
                break;
            }
            case 0x9E: say("call(" + pop1()->text + ");"); break;
            default: throw Unstructured(std::string("the action ") + (action_name(x.code) ? action_name(x.code) : "0x" + std::to_string(x.code)) + " is not known here");
        }
        return 1;
    }

    // Classes, which Flash makes in DoInitAction, back into their form when they have the usual one:
    //   if (!_global.a) { _global.a = new Object(); }   for each package, left out
    //   if (!_global.a.C) { a.C = R = function (...) {...}; a.C extends S; P = R.prototype; P.m = function...;
    //       R.s = function...; R.v = value; P.addProperty("x", P.__get__x, P.__set__x); ASSetPropFlags(...); }
    Body classes(Body body) {
        Body out;
        for (auto& s : body) {
            if (s.is == St::If && !s.otherwise) {
                Scan c{s.text};
                if (c.take("!_global.")) {
                    const std::string name = c.path();
                    if (!name.empty() && c.done()) {
                        if (s.body.size() == 1 && s.body[0].is == St::Line) {
                            Scan p{s.body[0].text};
                            if (p.take("_global.") && !p.path().empty() && p.s == " = new Object();") continue;
                        }
                        if (auto k = one_class(name, s.body)) {
                            out.push_back(std::move(*k));
                            continue;
                        }
                    }
                }
            }
            out.push_back(std::move(s));
        }
        return out;
    }

    static std::optional<size_t> mark(std::string_view s) {
        if (s.size() < 3 || s.front() != '\1' || s.back() != '\1' || s.find('\1', 1) != s.size() - 1) return {};
        return std::stoul(std::string(s.substr(1, s.size() - 2)));
    }

    std::optional<Statement> one_class(const std::string& name, const Body& in) {
        if (in.empty() || in[0].is != St::Line) return {};
        Scan first{in[0].text};
        first.take("_global.");
        if (first.path() != name || !first.take(" = ")) return {};
        const std::string constructor_name = first.word();
        if (constructor_name.empty() || !first.take(" = ") || !first.s.ends_with(";")) return {};
        const auto constructor = mark(first.s.substr(0, first.s.size() - 1));
        if (!constructor) return {};

        std::string extends, implements;
        std::optional<std::string> prototype;
        std::vector<Statement> variables, methods;
        std::vector<std::pair<size_t, std::string>> heads;  // changed only when everything fits
        for (size_t i = 1; i < in.size(); ++i) {
            const std::string& t = in[i].text;
            if (in[i].is != St::Line) return {};
            Scan s{t};
            s.take("_global.");
            if (!s.path().empty()) {
                if (s.take(" extends ")) {
                    const std::string from = s.path();
                    if (!from.empty() && s.s == ";") {
                        extends = from;
                        continue;
                    }
                } else if (s.take(" implements ") && s.s.size() > 1 && s.s.ends_with(";")) {
                    implements += (implements.empty() ? "" : ", ") + std::string(s.s.substr(0, s.s.size() - 1));
                    continue;
                }
            }
            s = {t};
            s.take("var ");
            if (const std::string p = s.word(); !p.empty() && s.s == " = " + constructor_name + ".prototype;") {
                prototype = p;
                continue;
            }
            if (t.starts_with("ASSetPropFlags(")) continue;
            if (prototype && t.starts_with(*prototype + ".addProperty(\"") && t.ends_with(");")) continue;
            s = {t};
            const std::string owner = s.word();
            if (!s.take(".")) return {};
            const std::string member_name = s.word();
            if (member_name.empty() || !s.take(" = ") || !s.s.ends_with(";") || (owner != constructor_name && owner != prototype)) return {};
            const std::string before = owner == constructor_name ? "static " : "";
            const std::string value(s.s.substr(0, s.s.size() - 1));
            if (const auto f = mark(value)) {
                const std::string& head = functions_[*f].head;
                std::string called = member_name;
                if ((called.starts_with("__get__") || called.starts_with("__set__")) && called.size() > 7) called = called.substr(2, 3) + " " + called.substr(7);
                heads.emplace_back(*f, before + "function " + called + head.substr(head.find('(')));
                methods.push_back(line(value));
            } else {
                variables.push_back(line(before + "var " + member_name + " = " + value + ";"));
            }
        }
        for (auto& [f, head] : heads) functions_[f].head = std::move(head);
        std::string& head = functions_[*constructor].head;
        head = "function " + name.substr(name.rfind('.') + 1) + head.substr(head.find('('));
        Statement out = block_of("class " + name + (extends.empty() ? "" : " extends " + extends) + (implements.empty() ? "" : " implements " + implements),
                                 std::move(variables));
        out.body.push_back(line("\1" + std::to_string(*constructor) + "\1"));
        for (auto& m : methods) out.body.push_back(std::move(m));
        return out;
    }

    void print(const Body& body, int depth, std::vector<std::string>& out) const {
        const std::string pad(static_cast<size_t>(3 * depth), ' ');
        auto text = [&](const std::string& s) {
            std::string now = pad;
            size_t from = 0;
            for (size_t a; (a = s.find('\1', from)) != s.npos;) {
                const size_t b = s.find('\1', a + 1);
                const Function& f = functions_.at(std::stoul(s.substr(a + 1, b - a - 1)));
                out.push_back(now + s.substr(from, a - from) + f.head + " {");
                print(f.body, depth + 1, out);
                now = pad + "}";
                from = b + 1;
            }
            out.push_back(now + s.substr(from));
        };
        for (const auto& s : body) switch (s.is) {
            case St::Line: text(s.text); break;
            case St::Block:
                text(s.text + " {");
                print(s.body, depth + 1, out);
                out.push_back(pad + "}");
                break;
            case St::If: {
                text("if (" + s.text + ") {");
                print(s.body, depth + 1, out);
                const Statement* now = &s;
                while (now->otherwise && now->otherwise->size() == 1 && now->otherwise->front().is == St::If) {
                    now = &now->otherwise->front();
                    text("} else if (" + now->text + ") {");
                    print(now->body, depth + 1, out);
                }
                if (now->otherwise && !now->otherwise->empty()) {
                    out.push_back(pad + "} else {");
                    print(*now->otherwise, depth + 1, out);
                }
                out.push_back(pad + "}");
                break;
            }
            case St::Switch:
                text("switch (" + s.text + ") {");
                for (const auto& c : s.body) {
                    for (const auto& h : c.heads) out.push_back(pad + "   " + h);
                    print(c.body, depth + 2, out);
                }
                out.push_back(pad + "}");
                break;
            case St::Do:
                out.push_back(pad + "do {");
                print(s.body, depth + 1, out);
                text("} while (" + s.text + ");");
                break;
            case St::Sequence:
                for (size_t i = 0; i < s.body.size(); ++i) {
                    if (i) out.back() += " " + s.body[i].text + " {";
                    else out.push_back(pad + s.body[i].text + " {");
                    print(s.body[i].body, depth + 1, out);
                    out.push_back(pad + "}");
                }
                break;
            case St::Case: break;
        }
    }
};

} // namespace

GfxSource gfx_decompile(std::span<const uint8_t> code) {
    try {
        return Decompiler(gfx_actions(code)).source();
    } catch (const std::exception& e) {
        return {{std::string("// could not read the actions: ") + e.what()}, false};
    }
}

} // namespace lu::assets
