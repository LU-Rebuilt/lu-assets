// gfx_player.cpp — the stage: movies, what they place, their frames, texts, bounds and the mouse.

#include "scaleform/gfx/gfx_player_internal.h"
#include "scaleform/gfx/gfx_reader.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace lu::assets {

namespace {
constexpr int kTimeline = -16384;  // depth 0 of a timeline, as scripts count
constexpr double kPi = 3.14159265358979323846;

void add_to(std::optional<GfxBox>& all, const GfxBox& b) {
    if (b.x1 <= b.x0 && b.y1 <= b.y0) return;
    if (!all) all = b;
    else all = GfxBox{std::min(all->x0, b.x0), std::min(all->y0, b.y0), std::max(all->x1, b.x1), std::max(all->y1, b.y1)};
}
GfxBox moved(const GfxMatrix& m, const GfxBox& b) {
    std::optional<GfxBox> out;
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    for (auto [x, y] : {std::pair{b.x0, b.y0}, {b.x1, b.y0}, {b.x0, b.y1}, {b.x1, b.y1}}) {
        const double p = m.a * x + m.c * y + m.tx, q = m.b * x + m.d * y + m.ty;
        x0 = std::min(x0, p); y0 = std::min(y0, q); x1 = std::max(x1, p); y1 = std::max(y1, q);
    }
    return {x0, y0, x1, y1};
}
} // namespace

GfxMatrix gfx_times(const GfxMatrix& o, const GfxMatrix& i) {
    return {o.a * i.a + o.c * i.b, o.b * i.a + o.d * i.b, o.a * i.c + o.c * i.d, o.b * i.c + o.d * i.d, o.a * i.tx + o.c * i.ty + o.tx, o.b * i.tx + o.d * i.ty + o.ty};
}
std::optional<GfxMatrix> gfx_inverse(const GfxMatrix& m) {
    const double det = m.a * m.d - m.b * m.c;
    if (std::abs(det) < 1e-12) return std::nullopt;
    GfxMatrix r{m.d / det, -m.b / det, -m.c / det, m.a / det, 0, 0};
    r.tx = -(r.a * m.tx + r.c * m.ty);
    r.ty = -(r.b * m.tx + r.d * m.ty);
    return r;
}

std::string gfx_plain_text(const std::string& html) {
    std::string out;
    for (size_t i = 0; i < html.size(); ++i) {
        if (html[i] == '<') {
            const size_t end = html.find('>', i);
            if (end == std::string::npos) break;
            std::string tag = html.substr(i + 1, end - i - 1);
            std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (tag.starts_with("br") || tag.starts_with("/p") || tag.starts_with("/li")) out += '\n';
            i = end;
        } else if (html[i] == '&') {
            static const std::pair<const char*, const char*> kNames[] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&nbsp;", " "}};
            bool found = false;
            for (const auto& [name, text] : kNames)
                if (html.compare(i, std::char_traits<char>::length(name), name) == 0) {
                    out += text;
                    i += std::char_traits<char>::length(name) - 1;
                    found = true;
                    break;
                }
            if (!found) out += '&';
        } else out += html[i];
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

GfxMatrix GfxNode::matrix() const {
    return {std::cos(rotation) * x_scale, std::sin(rotation) * x_scale, -std::sin(rotation + skew) * y_scale, std::cos(rotation + skew) * y_scale, x, y};
}
const GfxTimeline* GfxNode::timeline() const {
    if (whole && movie) return &movie->scene.root;
    return character ? std::get_if<GfxTimeline>(&character->what) : nullptr;
}
const GfxEditText* GfxNode::field() const {
    if (made_field) return &*made_field;
    return character ? std::get_if<GfxEditText>(&character->what) : nullptr;
}

// ── Movies ──────────────────────────────────────────────────────────────────────────────────

GfxMovie* GfxPlayer::Impl::add_movie(const std::string& path, const GfxFile& file) {
    auto m = std::make_unique<GfxMovie>();
    m->path = path;
    m->version = file.swf_version;
    m->scene = gfx_scene(file);
    m->code = gfx_code(file);
    GfxMovie* out = m.get();
    movies[path] = std::move(m);
    return out;
}

GfxMovie* GfxPlayer::Impl::movie(const std::string& name, const std::string& from) {
    if (!host.load) return nullptr;
    const auto file = host.load(name, from);
    if (!file) {
        say("There is no movie " + name);
        return nullptr;
    }
    if (const auto it = movies.find(file->path); it != movies.end()) return it->second.get();
    try {
        GfxMovie* m = add_movie(file->path, gfx_parse(file->bytes));
        run_classes(*m);
        return m;
    } catch (const std::exception& e) {
        say(name + " cannot be read: " + e.what());
        movies[file->path] = nullptr;
        return nullptr;
    }
}

// The code that makes classes runs before anything is shown.
void GfxPlayer::Impl::run_classes(GfxMovie& m) {
    // Those it imports from come first
    std::set<std::string> from;
    for (const auto& [id, i] : m.scene.imports)
        if (from.insert(i.first).second) movie(i.first, m.path);
    auto* clip = root && root->object ? static_cast<GfxClipObject*>(root->object) : nullptr;
    for (const GfxCode& c : m.code.code)
        if (c.where == GfxCode::Where::Class) {
            const auto run_it = [this, &c, clip, &m] {
                struct Back { const GfxMovie*& r; const GfxMovie* was; ~Back() { r = was; } } back{running, std::exchange(running, &m)};
                run_code(c.code, clip);
            };
            if (depth > 0) run_it();
            else {
                steps = 0;
                try { run_it(); } catch (const GfxThrown&) { say("A class of " + m.path + " throws an error"); } catch (const GfxStop& e) { say("A class of " + m.path + ": " + e.why); }
                depth = 0;
            }
        }
}

// ── Nodes ───────────────────────────────────────────────────────────────────────────────────

const std::vector<std::map<uint16_t, std::pair<GfxPlacement, size_t>>>& GfxPlayer::Impl::frames_of(const GfxTimeline& t) {
    auto& out = states[&t];
    if (!out.empty() || t.frames.empty()) return out;
    std::map<uint16_t, std::pair<GfxPlacement, size_t>> now;
    for (size_t f = 0; f < t.frames.size(); ++f) {
        for (const GfxPlacement& p : t.frames[f]) {
            if (p.remove) {
                now.erase(p.depth);
                continue;
            }
            const auto it = now.find(p.depth);
            if (p.move && it != now.end()) {
                GfxPlacement& is = it->second.first;
                if (p.character && p.character != is.character) {  // another thing in its place
                    is.character = p.character;
                    it->second.second = f;
                }
                if (p.matrix) is.matrix = p.matrix;
                if (p.color) is.color = p.color;
                if (p.ratio) is.ratio = p.ratio;
                if (p.clip) is.clip = p.clip;
                if (!p.name.empty()) is.name = p.name;
                if (p.filters) is.filters = p.filters;
                if (p.blend) is.blend = p.blend;
            } else if (p.character) now[p.depth] = {p, f};
        }
        out.push_back(now);
    }
    return out;
}

void GfxPlayer::Impl::place(GfxNode& n, const GfxPlacement& p, bool first) {
    n.placement = p;
    if (n.scripted && !first) return;
    const GfxMatrix m = p.matrix.value_or(GfxMatrix{});
    n.x = m.tx;
    n.y = m.ty;
    n.x_scale = std::hypot(m.a, m.b);
    n.y_scale = std::hypot(m.c, m.d);
    n.rotation = std::atan2(m.b, m.a);
    n.skew = std::atan2(-m.c, m.d) - n.rotation;
    if (n.x_scale == 0) { n.rotation = std::atan2(-m.c, m.d); n.skew = 0; }
    if (n.y_scale == 0) n.skew = 0;
    n.color = p.color.value_or(GfxColorTransform{});
}

void GfxPlayer::Impl::give_object(GfxNode& n) {
    auto* o = make<GfxClipObject>(n.field() ? text_proto : n.character && std::holds_alternative<GfxButton>(n.character->what) ? button_proto : clip_proto);
    o->node = &n;
    n.object = o;
}

GfxNode* GfxPlayer::Impl::add_node(GfxNode& parent, const GfxMovie* m, uint16_t id, int at, const std::string& name, const GfxPlacement* placement, size_t born, GfxObject* init) {
    // The character is here, or in the movie it is imported from
    std::vector<std::pair<const GfxMovie*, std::string>> links;
    auto linked = [&] {
        for (const auto& [n, i] : m->scene.exports)
            if (i == id) links.emplace_back(m, n);
    };
    linked();
    for (int hop = 0; hop < 8 && !m->scene.characters.contains(id); ++hop) {
        const auto it = m->scene.imports.find(id);
        if (it == m->scene.imports.end()) return nullptr;
        links.emplace_back(m, it->second.second);
        const GfxMovie* other = movie(it->second.first, m->path);
        if (!other) return nullptr;
        const auto there = other->scene.exports.find(it->second.second);
        if (there == other->scene.exports.end()) return nullptr;
        m = other;
        id = there->second;
        linked();
    }
    const auto c = m->scene.characters.find(id);
    if (c == m->scene.characters.end()) return nullptr;

    if (const auto old = parent.children.find(at); old != parent.children.end()) remove(*old->second);
    auto fresh = std::make_unique<GfxNode>();
    GfxNode& n = *fresh;
    n.movie = m;
    n.character = &c->second;
    n.id = id;
    n.parent = &parent;
    n.depth = at;
    n.born = born;
    parent.children[at] = std::move(fresh);
    if (placement) place(n, *placement, true);
    const bool seen = n.timeline() || n.field() || std::holds_alternative<GfxButton>(c->second.what);
    n.name = name;
    if (!seen) return &n;
    if (name.empty()) n.name = "instance" + std::to_string(++names);
    give_object(n);
    if (init) for (const auto& key : init->order) set(GfxValue(n.object), key, init->props[key].value);
    if (!n.timeline()) return &n;

    GfxObject* constructor = nullptr;
    for (const auto& link : links)
        if (const auto it = registered.find(link); it != registered.end()) constructor = it->second;
    if (constructor) n.object->proto = prototype_of(constructor);
    enter(n);
    auto* o = static_cast<GfxClipObject*>(n.object);
    if (constructor) {
        const int was = depth;
        try {
            call(GfxValue(constructor), GfxValue(o), {}, n.object->proto, true);
        } catch (const GfxThrown&) { say(path_of(n) + ": its constructor throws an error"); }
        depth = was;
    }
    if (o->node) queue.push_back({o, [this, o] { event(*o->node, "onLoad", "onClipEvent(load)"); }});
    return o->node;
}

GfxNode* GfxPlayer::Impl::add_empty(GfxNode& parent, const std::string& name, int at) {
    if (const auto old = parent.children.find(at); old != parent.children.end()) remove(*old->second);
    auto fresh = std::make_unique<GfxNode>();
    fresh->movie = parent.movie;
    fresh->parent = &parent;
    fresh->depth = at;
    fresh->name = name;
    GfxNode* out = fresh.get();
    parent.children[at] = std::move(fresh);
    give_object(*out);
    return out;
}

void GfxPlayer::Impl::bury(std::unique_ptr<GfxNode> n) {
    std::vector<GfxNode*> all{n.get()};
    for (size_t i = 0; i < all.size(); ++i)
        for (auto& [d, c] : all[i]->children) all.push_back(c.get());
    for (GfxNode* g : all)
        if (auto* o = static_cast<GfxClipObject*>(g->object)) {
            o->path = path_of(*g);
            o->node = nullptr;
            if (over == o) over = nullptr;
            if (pressed == o) pressed = nullptr;
        }
    // Masks of what is still there
    if (root)
        for (GfxNode* other : all_nodes())
            if (std::find(all.begin(), all.end(), other->mask) != all.end()) other->mask = nullptr;
    gone.push_back(std::move(n));
}

void GfxPlayer::Impl::remove(GfxNode& n) {
    if (!n.parent) return;
    if (n.object)
        if (const GfxValue f = get(GfxValue(n.object), "onUnload"); f.kind == GfxValue::Kind::Object) call(f, GfxValue(n.object), {});
    const auto it = n.parent->children.find(n.depth);
    if (it == n.parent->children.end() || it->second.get() != &n) return;
    auto taken = std::move(it->second);
    n.parent->children.erase(it);
    bury(std::move(taken));
}

// Shows its frame: what stays there stays, the rest goes, new things come. Scripts wait.
void GfxPlayer::Impl::enter(GfxNode& n) {
    const GfxTimeline* t = n.timeline();
    auto* o = static_cast<GfxClipObject*>(n.object);
    if (!t || t->frames.empty()) return;
    const auto& state = frames_of(*t)[std::min(n.frame, t->frames.size() - 1)];
    const std::optional<uint16_t> sprite = n.whole ? std::nullopt : std::optional(n.id);
    for (const GfxCode& c : n.movie->code.code)
        if (c.where == GfxCode::Where::Frame && c.sprite == sprite && c.frame == n.frame)
            queue.push_back({o, [this, o, &c] { run_code(c.code, o); }});

    std::vector<GfxNode*> out;
    for (const auto& [at, c] : n.children) {
        if (at >= 0) continue;  // a script's
        const auto it = state.find(static_cast<uint16_t>(at - kTimeline));
        if (it == state.end() || it->second.second != c->born) out.push_back(c.get());
    }
    for (GfxNode* c : out) remove(*c);
    for (const auto& [at, placed] : state) {
        if (!o->node) return;  // a script took it away
        const auto& [p, born] = placed;
        if (const auto it = n.children.find(at + kTimeline); it != n.children.end()) place(*it->second, p, false);
        else if (p.character) add_node(n, n.movie, *p.character, at + kTimeline, p.name, &p, born);
    }
}

void GfxPlayer::Impl::go_to(GfxNode& n, size_t frame, bool play) {
    const GfxTimeline* t = n.timeline();
    n.playing = play;
    if (!t || t->frames.empty()) return;
    frame = std::min(frame, t->frames.size() - 1);
    if (frame == n.frame) return;
    n.frame = frame;
    enter(n);
}

void GfxPlayer::Impl::go_to(GfxNode& n, const GfxValue& frame, bool play) {
    const GfxTimeline* t = n.timeline();
    if (!t) return;
    if (frame.kind == GfxValue::Kind::String) {
        if (const auto it = t->labels.find(frame.text); it != t->labels.end()) return go_to(n, it->second, play);
        // As the game does, whatever the case
        for (const auto& [label, at] : t->labels)
            if (label.size() == frame.text.size() && std::equal(label.begin(), label.end(), frame.text.begin(), [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }))
                return go_to(n, at, play);
    }
    const double v = number(frame);
    if (!std::isnan(v) && v >= 1) return go_to(n, static_cast<size_t>(v) - 1, play);
    n.playing = play;
}

void GfxPlayer::Impl::show_movie(GfxNode& n, GfxMovie& m) {
    std::vector<GfxNode*> all;
    for (const auto& [d, c] : n.children) all.push_back(c.get());
    for (GfxNode* c : all) remove(*c);
    n.movie = &m;
    n.whole = true;
    n.character = nullptr;
    n.frame = 0;
    n.playing = true;
    n.picture.clear();
    enter(n);
}

bool GfxPlayer::Impl::load_into(GfxNode& n, const std::string& name) {
    std::string low = name;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (low.ends_with(".swf") || low.ends_with(".gfx")) {
        GfxMovie* m = movie(name, n.movie ? n.movie->path : std::string());
        if (m) show_movie(n, *m);
        return m;
    }
    const auto size = host.picture_size ? host.picture_size(name, n.movie ? n.movie->path : std::string()) : std::nullopt;
    if (host.picture_size && !size) {
        say("There is no picture " + name);
        n.picture.clear();
        return false;
    }
    n.picture = name;
    if (size) std::tie(n.picture_width, n.picture_height) = *size;
    return !name.empty();
}

GfxNode* GfxPlayer::Impl::child(GfxNode& n, const std::string& name) {
    for (const auto& [d, c] : n.children)
        if (c->object && c->name == name) return c.get();
    return nullptr;
}
GfxNode* GfxPlayer::Impl::root_of(GfxNode* n) const {
    for (; n; n = n->parent)
        if (n->own_root) return n;
    return root.get();
}
GfxNode* GfxPlayer::Impl::node_of(const GfxValue& v) {
    auto* o = v.kind == GfxValue::Kind::Object ? dynamic_cast<GfxClipObject*>(v.object) : nullptr;
    return o ? o->node : nullptr;
}
std::string GfxPlayer::Impl::path_of(const GfxNode& n) { return n.parent ? path_of(*n.parent) + "." + n.name : "_level0"; }
int GfxPlayer::Impl::next_depth(const GfxNode& n) const { return n.children.empty() ? 0 : std::max(0, n.children.rbegin()->first + 1); }

std::vector<GfxNode*> GfxPlayer::Impl::all_nodes() {
    std::vector<GfxNode*> all;
    if (!root) return all;
    const auto add = [&](const auto& self, GfxNode& n) -> void {
        all.push_back(&n);
        for (const auto& [d, c] : n.children) self(self, *c);
    };
    add(add, *root);
    return all;
}

// ── Bounds and texts ────────────────────────────────────────────────────────────────────────

// A text field that sizes itself is as large as its text, with 2 pixels around it.
GfxBox GfxPlayer::Impl::field_box(const GfxNode& n) const {
    const GfxEditText& f = *n.field();
    GfxBox b{f.bounds.x_min / 20.0, f.bounds.y_min / 20.0, f.bounds.x_max / 20.0, f.bounds.y_max / 20.0};
    const std::string how = n.text ? n.text->auto_size : f.flags & GfxEditText::AutoSize ? "left" : "none";
    if (how == "none") return b;
    const auto [w, h] = text_size(n);
    b.y1 = b.y0 + h + 4;
    if (n.text && n.text->word_wrap ? *n.text->word_wrap : (f.flags & GfxEditText::WordWrap) != 0) return b;
    if (how == "right") b.x0 = b.x1 - w - 4;
    else if (how == "center") { const double middle = (b.x0 + b.x1) / 2; b.x0 = middle - w / 2 - 2; b.x1 = middle + w / 2 + 2; }
    else b.x1 = b.x0 + w + 4;
    return b;
}

GfxBox GfxPlayer::Impl::bounds(const GfxNode& n) const {
    std::optional<GfxBox> out;
    const auto of = [](const GfxCharacter& c) -> GfxBox {
        if (const auto* s = std::get_if<GfxShape>(&c.what)) return s->bounds;
        if (const auto* t = std::get_if<GfxStaticText>(&c.what)) return moved(t->matrix, t->bounds);
        if (const auto* b = std::get_if<GfxBitmap>(&c.what)) return {0, 0, b->width, b->height};
        return {};
    };
    if (n.character) add_to(out, of(*n.character));
    if (n.field()) add_to(out, field_box(n));
    if (n.character && n.movie)
        if (const auto* b = std::get_if<GfxButton>(&n.character->what))
            for (const auto& part : b->parts)
                if ((part.hit || part.up) && part.placement.character)
                    if (const auto c = n.movie->scene.characters.find(*part.placement.character); c != n.movie->scene.characters.end()) {
                        GfxBox box = of(c->second);
                        if (const auto* t = std::get_if<GfxTimeline>(&c->second.what); t && !t->frames.empty())  // a clip of shapes, one level deep
                            for (const auto& p : t->frames[0])
                                if (p.character)
                                    if (const auto d = n.movie->scene.characters.find(*p.character); d != n.movie->scene.characters.end()) {
                                        std::optional<GfxBox> all;
                                        add_to(all, box);
                                        add_to(all, moved(p.matrix.value_or(GfxMatrix{}), of(d->second)));
                                        if (all) box = *all;
                                    }
                        add_to(out, moved(part.placement.matrix.value_or(GfxMatrix{}), box));
                    }
    for (const GfxShape& s : n.drawn) add_to(out, s.bounds);
    if (!n.picture.empty()) add_to(out, {0, 0, n.picture_width, n.picture_height});
    for (const auto& [d, c] : n.children) {
        const GfxBox b = bounds(*c);
        if (b.x1 > b.x0 || b.y1 > b.y0) add_to(out, moved(c->matrix(), b));
    }
    return out.value_or(GfxBox{});
}

GfxMatrix GfxPlayer::Impl::to_root(const GfxNode& n) { return n.parent ? gfx_times(to_root(*n.parent), n.matrix()) : n.matrix(); }

GfxBox GfxPlayer::Impl::bounds_in(const GfxNode& n, const GfxNode* space) const {
    GfxMatrix m = to_root(n);
    if (space)
        if (const auto back = gfx_inverse(to_root(*space))) m = gfx_times(*back, m);
    return moved(m, bounds(n));
}

GfxTextState& GfxPlayer::Impl::text_state(GfxNode& n) {
    if (!n.text) {
        n.text.emplace();
        if (const GfxEditText* f = n.field()) {
            n.text->text = f->text.value_or("");
            n.text->html = f->flags & GfxEditText::Html;
            if (f->flags & GfxEditText::AutoSize) n.text->auto_size = "left";
        }
    }
    return *n.text;
}

std::string GfxPlayer::Impl::shown_text(const GfxNode& n) const {
    const GfxEditText* f = n.field();
    const bool html = n.text ? n.text->html : f && (f->flags & GfxEditText::Html);
    const std::string text = n.text ? n.text->text : f ? f->text.value_or("") : std::string();
    return html ? gfx_plain_text(text) : text;
}

std::pair<double, double> GfxPlayer::Impl::text_size(const GfxNode& n) const {
    if (host.measure) return host.measure(n);
    const GfxEditText* f = n.field();
    const double size = n.text && n.text->size ? *n.text->size : f ? f->height / 20.0 : 12;
    const std::string s = shown_text(n);
    double width = 0, line = 0, lines = 1;
    for (char c : s) {
        if (c == '\n' || c == '\r') { ++lines; line = 0; } else if ((static_cast<uint8_t>(c) & 0xC0) != 0x80) line += size * 0.5;
        width = std::max(width, line);
    }
    return {width, s.empty() ? 0 : lines * size * 1.2};
}

// ── Events ──────────────────────────────────────────────────────────────────────────────────

void GfxPlayer::Impl::say(const std::string& line) { if (log.size() < 5000) log.push_back(line); }

void GfxPlayer::Impl::event(GfxNode& n, const std::string& handler, const std::string& clip_event) {
    auto* o = static_cast<GfxClipObject*>(n.object);
    if (!o) return;
    if (!clip_event.empty() && n.parent && n.parent->movie) {
        const std::optional<uint16_t> in = n.parent->whole ? std::nullopt : std::optional(n.parent->id);
        for (const GfxCode& c : n.parent->movie->code.code)
            if (c.where == GfxCode::Where::Clip && c.sprite == in && c.frame == n.born && c.on == clip_event && c.name == n.placement.name && n.depth < 0) run_code(c.code, o);
    }
    if (!o->node || handler.empty()) return;
    if (const GfxValue f = get(GfxValue(o), handler); f.kind == GfxValue::Kind::Object) {
        GfxObject* holder = nullptr;
        get(GfxValue(o), handler, &holder);
        call(f, GfxValue(o), {}, holder && holder != o ? holder : nullptr);
    }
}

void GfxPlayer::Impl::broadcast(const GfxValue& to, const std::string& name, const std::vector<GfxValue>& args) {
    const GfxValue list = get(to, "_listeners");
    if (list.kind != GfxValue::Kind::Object) return;
    auto* a = dynamic_cast<GfxArray*>(list.object);
    if (!a) return;
    const auto copy = a->items;
    for (const GfxValue& v : copy) call_method(v, name, args);
}

GfxNode* GfxPlayer::Impl::node_at(GfxNode& n, double px, double py) {
    if (!n.visible || n.is_mask) return nullptr;
    for (auto it = n.children.rbegin(); it != n.children.rend(); ++it)
        if (GfxNode* found = node_at(*it->second, px, py)) return found;
    if (!n.object) return nullptr;
    if (get(GfxValue(n.object), "enabled").kind == GfxValue::Kind::Bool && !truth(get(GfxValue(n.object), "enabled"))) return nullptr;
    bool wants = n.character && std::holds_alternative<GfxButton>(n.character->what);
    for (const char* h : {"onPress", "onRelease", "onRollOver", "onRollOut", "onReleaseOutside", "onDragOver"})
        wants = wants || get(GfxValue(n.object), h).kind == GfxValue::Kind::Object;
    if (!wants) return nullptr;
    const GfxNode* area = &n;
    if (GfxNode* hit = node_of(get(GfxValue(n.object), "hitArea"))) area = hit;
    const auto back = gfx_inverse(to_root(*area));
    if (!back) return nullptr;
    const double x = back->a * px + back->c * py + back->tx, y = back->b * px + back->d * py + back->ty;
    const GfxBox b = bounds(*area);
    return x >= b.x0 && x < b.x1 && y >= b.y0 && y < b.y1 ? &n : nullptr;
}

// ── The player ──────────────────────────────────────────────────────────────────────────────

GfxPlayer::Impl::Impl(GfxHost h) : host(std::move(h)) { add_classes(); }

GfxPlayer::GfxPlayer(GfxHost host) : impl_(std::make_unique<Impl>(std::move(host))) {}
GfxPlayer::~GfxPlayer() = default;

bool GfxPlayer::open(const std::string& name) {
    if (!impl_->host.load) return false;
    const auto file = impl_->host.load(name, {});
    if (!file) return false;
    try {
        return open(file->path, gfx_parse(file->bytes));
    } catch (const std::exception& e) {
        impl_->say(name + " cannot be read: " + e.what());
        return false;
    }
}

bool GfxPlayer::open(const std::string& path, const GfxFile& file) {
    Impl& p = *impl_;
    GfxMovie* m = nullptr;
    try {
        m = p.add_movie(path, file);
    } catch (const std::exception& e) {
        p.say(path + " cannot be read: " + e.what());
        return false;
    }
    p.safely("The first frame", [&] {
        if (p.root) p.bury(std::exchange(p.root, nullptr));
        p.root = std::make_unique<GfxNode>();
        p.root->movie = m;
        p.root->whole = true;
        p.root->name = "_level0";
        p.give_object(*p.root);
        p.run_classes(*m);
        p.enter(*p.root);
    });
    return true;
}

void GfxPlayer::advance() {
    Impl& p = *impl_;
    if (!p.root) return;
    ++p.frames;
    p.time += 1000.0 / std::max(1.0, frames_per_second());
    std::vector<GfxClipObject*> all;
    for (GfxNode* n : p.all_nodes())
        if (n->object && !n->field()) all.push_back(static_cast<GfxClipObject*>(n->object));
    p.safely("A frame", [&] {
        for (GfxClipObject* o : all) {
            if (!o->node) continue;
            const GfxTimeline* t = o->node->timeline();
            if (o->node->playing && t && t->frames.size() > 1) p.go_to(*o->node, o->node->frame + 1 < t->frames.size() ? o->node->frame + 1 : 0, true);
        }
    });
    for (GfxClipObject* o : all)
        if (o->node) p.safely(p.path_of(*o->node) + ".onEnterFrame", [&] { p.event(*o->node, "onEnterFrame", "onClipEvent(enterFrame)"); });
    // Timers that are due
    std::vector<int> due;
    for (const auto& t : p.timers)
        if (t.at <= p.time) due.push_back(t.id);
    for (int id : due) {
        const auto it = std::find_if(p.timers.begin(), p.timers.end(), [&](const Impl::Timer& t) { return t.id == id; });
        if (it == p.timers.end()) continue;
        const Impl::Timer t = *it;
        if (t.once) p.timers.erase(it);
        else it->at = p.time + t.every;
        p.safely("A timer", [&] { t.method.empty() ? p.call(t.what, {}, t.args) : p.call_method(t.what, t.method, t.args); });
    }
}

GfxValue GfxPlayer::object(const std::vector<std::pair<std::string, GfxValue>>& members) {
    GfxObject* o = impl_->object();
    for (const auto& [name, v] : members) Impl::put(o, name, v);
    return o;
}
GfxValue GfxPlayer::list(std::vector<GfxValue> items) { return impl_->array(std::move(items)); }
GfxValue GfxPlayer::member(const GfxValue& of, const std::string& name) { return impl_->get(of, name); }
std::vector<std::string> GfxPlayer::members(const GfxValue& of) { return of.kind == GfxValue::Kind::Object ? impl_->names_of(of.object) : std::vector<std::string>{}; }
GfxBox GfxPlayer::text_box(const GfxNode& n) const { return n.field() ? impl_->field_box(n) : GfxBox{}; }
std::string GfxPlayer::shown_text(const GfxNode& n) const { return impl_->shown_text(n); }

std::vector<GfxPlayer::Callable> GfxPlayer::functions() {
    std::vector<Callable> out;
    if (!impl_->root) return out;
    const GfxObject& top = *impl_->root->object;
    for (const std::string& name : top.order)
        if (const auto it = top.props.find(name); it != top.props.end())
            if (auto c = describe(it->second.value)) {
                c->name = name;
                out.push_back(std::move(*c));
            }
    return out;
}

std::optional<GfxPlayer::Callable> GfxPlayer::describe(const GfxValue& function) const {
    const auto* f = function.kind == GfxValue::Kind::Object ? dynamic_cast<const GfxFunction*>(function.object) : nullptr;
    if (!f || !f->program) return std::nullopt;
    Callable c;
    for (const auto& [reg, parameter] : f->info.parameters) c.parameters.push_back(parameter);
    // push first, "member" / getMember, or push "first" / getVariable / push "member" / getMember
    const auto text = [&](const GfxPushValue& v) -> std::string {
        if (v.kind == GfxPushValue::Kind::String) return v.text;
        return v.kind == GfxPushValue::Kind::Constant && f->pool && v.number < static_cast<double>(f->pool->size()) ? (*f->pool)[static_cast<size_t>(v.number)] : std::string();
    };
    const auto& a = f->program->actions;
    for (size_t i = f->begin + 1; !c.parameters.empty() && i < f->end; ++i) {
        if (a[i].code != 0x4E || a[i - 1].code != 0x96 || a[i - 1].values.empty()) continue;
        const auto& pushed = a[i - 1].values;
        const uint8_t reg = f->info.parameters[0].first;
        const bool first = pushed.size() > 1 ? reg && pushed[pushed.size() - 2].kind == GfxPushValue::Kind::Register && pushed[pushed.size() - 2].number == reg
                                             : i >= f->begin + 3 && a[i - 2].code == 0x1C && a[i - 3].code == 0x96 && !a[i - 3].values.empty() && text(a[i - 3].values.back()) == c.parameters[0];
        const std::string member = text(pushed.back());
        if (first && !member.empty() && std::find(c.members.begin(), c.members.end(), member) == c.members.end()) c.members.push_back(member);
    }
    return c;
}

void GfxPlayer::resize(double width, double height) {
    impl_->window = GfxBox{0, 0, width, height};
    if (impl_->root) impl_->safely("onResize", [&] { impl_->broadcast(impl_->get(GfxValue(impl_->global), "Stage"), "onResize", {}); });
}
GfxBox GfxPlayer::stage() const { return impl_->stage(); }
bool GfxPlayer::fits_itself() { return text_of(get("Stage.scaleMode")) == "noScale"; }

GfxNode& GfxPlayer::root() { return *impl_->root; }
double GfxPlayer::frames_per_second() const { return impl_->root && impl_->root->movie ? impl_->root->movie->scene.frames_per_second : 30; }
size_t GfxPlayer::frames_run() const { return impl_->frames; }
const std::vector<std::string>& GfxPlayer::log() const { return impl_->log; }
void GfxPlayer::clear_log() { impl_->log.clear(); }
std::string GfxPlayer::text_of(const GfxValue& v) {
    std::string out;
    impl_->safely("The value", [&] { out = impl_->text(v); });
    return out;
}

GfxValue GfxPlayer::get(const std::string& path) {
    GfxValue out;
    if (impl_->root) impl_->safely(path, [&] { out = impl_->resolve(path, static_cast<GfxClipObject*>(impl_->root->object)); });
    return out;
}

bool GfxPlayer::set(const std::string& path, const GfxValue& value) {
    bool done = false;
    if (impl_->root) impl_->safely(path, [&] {
        auto* top = static_cast<GfxClipObject*>(impl_->root->object);
        const size_t cut = path.find_last_of('.');
        const GfxValue on = cut == std::string::npos ? GfxValue(top) : impl_->resolve(path.substr(0, cut), top);
        if (on.kind != GfxValue::Kind::Object) return;
        impl_->set(on, cut == std::string::npos ? path : path.substr(cut + 1), value);
        done = true;
    });
    return done;
}

GfxValue GfxPlayer::call(const std::string& path, const std::vector<GfxValue>& arguments) {
    GfxValue out;
    if (impl_->root) impl_->safely(path, [&] {
        auto* top = static_cast<GfxClipObject*>(impl_->root->object);
        const size_t cut = path.find_last_of('.');
        const GfxValue on = cut == std::string::npos ? GfxValue(top) : impl_->resolve(path.substr(0, cut), top);
        const std::string name = cut == std::string::npos ? path : path.substr(cut + 1);
        GfxValue f = impl_->get(on, name);
        if (f.kind != GfxValue::Kind::Object && cut == std::string::npos) f = impl_->get(GfxValue(impl_->global), name);
        if (f.kind != GfxValue::Kind::Object) return impl_->say("There is no function " + path);
        out = f.kind == GfxValue::Kind::Object && impl_->has(on.object, name) ? impl_->call_method(on, name, arguments) : impl_->call(f, on, arguments);
    });
    return out;
}

GfxValue GfxPlayer::run_line(const std::string& line) {
    size_t i = 0;
    auto space = [&] { while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i; };
    auto name = [&] {
        space();
        const size_t from = i;
        while (i < line.size() && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '_' || line[i] == '.' || line[i] == '$')) ++i;
        return line.substr(from, i - from);
    };
    std::function<GfxValue()> value = [&]() -> GfxValue {
        space();
        if (i >= line.size()) throw GfxError("a value is missing at the end");
        if (line[i] == '"' || line[i] == '\'') {
            const char quote = line[i++];
            std::string out;
            for (; i < line.size() && line[i] != quote; ++i) {
                if (line[i] == '\\' && i + 1 < line.size()) out += line[++i] == 'n' ? '\n' : line[i];
                else out += line[i];
            }
            if (i++ >= line.size()) throw GfxError("a text does not end");
            return out;
        }
        if (line[i] == '[') {
            std::vector<GfxValue> items;
            for (++i, space(); i < line.size() && line[i] != ']'; space()) {
                items.push_back(value());
                space();
                if (i < line.size() && line[i] == ',') ++i;
            }
            if (i++ >= line.size()) throw GfxError("a list does not end");
            return impl_->array(std::move(items));
        }
        if (line[i] == '{') {
            GfxObject* o = impl_->object();
            for (++i, space(); i < line.size() && line[i] != '}'; space()) {
                const std::string key = line[i] == '"' || line[i] == '\'' ? value().text : name();
                space();
                if (key.empty() || i >= line.size() || line[i++] != ':') throw GfxError("{name: value} is expected");
                Impl::put(o, key, value());
                space();
                if (i < line.size() && line[i] == ',') ++i;
            }
            if (i++ >= line.size()) throw GfxError("an object does not end");
            return o;
        }
        if (std::isdigit(static_cast<unsigned char>(line[i])) || line[i] == '-') {
            const size_t from = i++;
            while (i < line.size() && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '.')) ++i;
            const double v = impl_->number(GfxValue(line.substr(from, i - from)));
            if (std::isnan(v)) throw GfxError(line.substr(from, i - from) + " is no number");
            return v;
        }
        const std::string word = name();
        if (word.empty()) throw GfxError(std::string("'") + line[i] + "' is not understood");
        if (word == "true" || word == "false") return word == "true";
        if (word == "null") return GfxValue::null();
        if (word == "undefined") return {};
        return get(word);
    };
    const std::string path = name();
    if (path.empty()) throw GfxError("a name comes first, as in window.setText(\"Hello\")");
    space();
    GfxValue out;
    if (i < line.size() && line[i] == '(') {
        std::vector<GfxValue> args;
        for (++i, space(); i < line.size() && line[i] != ')'; space()) {
            args.push_back(value());
            space();
            if (i < line.size() && line[i] == ',') ++i;
        }
        if (i++ >= line.size()) throw GfxError("a ) is missing");
        out = call(path, args);
    } else if (i < line.size() && line[i] == '=') {
        ++i;
        out = value();
        if (!set(path, out)) throw GfxError("there is no " + path.substr(0, path.find_last_of('.')));
    } else out = get(path);
    space();
    if (i < line.size() && line[i] == ';') ++i;
    space();
    if (i < line.size()) throw GfxError("\"" + line.substr(i) + "\" is not understood");
    return out;
}

void GfxPlayer::mouse_move(double x, double y) {
    Impl& p = *impl_;
    if (!p.root) return;
    p.mouse_x = x;
    p.mouse_y = y;
    p.safely("onMouseMove", [&] {
        p.broadcast(p.get(GfxValue(p.global), "Mouse"), "onMouseMove", {});
        GfxNode* n = p.node_at(*p.root, x, y);
        auto* now = n ? static_cast<GfxClipObject*>(n->object) : nullptr;
        if (now == p.over) return;
        GfxClipObject* was = p.over;
        p.over = now;
        if (was && was->node) {
            was->node->button = 0;
            p.event(*was->node, p.pressed == was ? "onDragOut" : "onRollOut", {});
        }
        if (now && now->node) {
            now->node->button = p.pressed == now ? 2 : 1;
            p.event(*now->node, p.pressed == now ? "onDragOver" : "onRollOver", {});
        }
    });
}

void GfxPlayer::mouse_button(bool down) {
    Impl& p = *impl_;
    if (!p.root) return;
    p.safely(down ? "onPress" : "onRelease", [&] {
        p.broadcast(p.get(GfxValue(p.global), "Mouse"), down ? "onMouseDown" : "onMouseUp", {});
        for (GfxNode* n : p.all_nodes())
            if (n->object)
                if (auto* o = static_cast<GfxClipObject*>(n->object); p.get(GfxValue(o), down ? "onMouseDown" : "onMouseUp").kind == GfxValue::Kind::Object)
                    p.queue.push_back({o, [&p, o, down] { p.event(*o->node, down ? "onMouseDown" : "onMouseUp", {}); }});
        if (down) {
            p.pressed = p.over;
            if (p.pressed && p.pressed->node) {
                p.pressed->node->button = 2;
                p.event(*p.pressed->node, "onPress", {});
            }
            return;
        }
        GfxClipObject* was = p.pressed;
        p.pressed = nullptr;
        if (!was || !was->node) return;
        const bool inside = was == p.over;
        was->node->button = inside ? 1 : 0;
        const GfxNode& n = *was->node;
        if (inside && n.character && std::holds_alternative<GfxButton>(n.character->what) && n.parent)
            for (const GfxCode& c : n.movie->code.code)
                if (c.where == GfxCode::Where::Button && c.character == n.id && c.on.find("release") != std::string::npos && c.on.find("releaseOutside") == std::string::npos)
                    p.run_code(c.code, static_cast<GfxClipObject*>(n.parent->object));
        if (was->node) p.event(*was->node, inside ? "onRelease" : "onReleaseOutside", {});
    });
}

} // namespace lu::assets
