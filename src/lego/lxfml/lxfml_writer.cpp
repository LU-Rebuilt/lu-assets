#include "lego/lxfml/lxfml_writer.h"
#include "lego/lxfml/crt_number.h"
#include "lego/lxfml/lxfml_fields.h"

#include <cstdio>
#include <cmath>
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>

namespace lu::assets {

namespace {

// ── Float formatting ──────────────────────────────────────────────────────────
//
// v5 Bricks / v4 Scene: "%.17G" of the float as a double, as Microsoft's older C runtimes write it
// (crt_number.h). 221,643 of the 221,651 different numbers in the 1.10.64 client's models are
// written that way to the last digit; the other 8 are not a float's value: they were a double, or
// written by hand.
std::string format_float17(float value) {
    if (value == 0.0f) return std::signbit(value) ? "-0" : "0";
    return crt_number_g17(static_cast<double>(value));
}

// v2 Models: fixed 8-decimal-place formatting of a double (v2's fields are double, not
// float32 — see lxfml_types.h), verified byte-exact against all 6 real v2 files.
std::string format_float8(double value) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.8f", value);
    return buf;
}

std::string format_int_list(const std::vector<int32_t>& values) {
    std::string out;
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out += ",";
        out += std::to_string(values[i]);
    }
    return out;
}

// XML-escape attribute value content (real files only ever contain plain ASCII names,
// but escape defensively for correctness).
std::string xml_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// Versions after 5.0 write the apostrophe as an entity as well.
std::string escape_later(const std::string& s) {
    std::string out;
    for (char c : xml_escape(s)) {
        if (c == '\'') out += "&apos;";
        else out += c;
    }
    return out;
}

// ── Small XML text builder ──────────────────────────────────────────────────────
// Not using pugixml for writing: real files need exact attribute order (schema-
// declaration order, not alphabetical, for v4/v5; alphabetical for v2), exact self-
// closing-vs-open-empty control, and specific blank-line placement pugixml's own
// serializer doesn't offer control over.

struct Attr {
    enum class Kind {
        Text,
        Integer,  // also a design number with its revision
        Boolean,
        Float,   // the field is a float (or several)
        Double,  // the field is a double (or several)
    };
    std::string name;
    std::string value;
    Kind kind = Kind::Text;
};

class XmlBuilder {
public:
    explicit XmlBuilder(std::string line_ending) : nl_(std::move(line_ending)) {}

    // Versions after 5.0: 14 significant digits, and the spelling of LxfmlSource where there is one.
    bool later_version = false;
    bool uuids = false;  // 8.0 on
    bool space_before_slash = false;

    std::string num(double v) const {
        if (!later_version) return format_float17(static_cast<float>(v));
        if (v == 0) return std::signbit(v) ? "-0" : "0";
        char buf[40];
        std::snprintf(buf, sizeof buf, "%.14G", v);
        return buf;
    }
    template <class T> std::string nums(const T* v, size_t count) const {
        std::string out;
        for (size_t i = 0; i < count; ++i) {
            if (i) out += ",";
            out += num(v[i]);
        }
        return out;
    }

    void raw(const std::string& s) { out_ += s; }
    void blank_line() { out_ += nl_; }

    void open(int depth, const std::string& tag, const std::vector<Attr>& attrs) {
        tag_line(depth, tag, attrs, false, false);
    }
    void self_closed(int depth, const std::string& tag, const std::vector<Attr>& attrs) {
        tag_line(depth, tag, attrs, true, false);
    }
    void close(int depth, const std::string& tag) {
        out_ += std::string(static_cast<size_t>(depth) * 2, ' ') + "</" + tag + ">" + nl_;
    }
    // Open tag on its own line, close tag on the next line at the SAME depth (not
    // depth+1 — there's no real child content, just the whitespace pugixml's
    // parse_ws_pcdata_single preserved as a single text node). Real files use this for
    // GroupSystem/BuildingInstructions when non-self-closed but childless.
    void open_close_empty(int depth, const std::string& tag,
                           const std::vector<Attr>& attrs) {
        tag_line(depth, tag, attrs, false, false);
        out_ += std::string(static_cast<size_t>(depth) * 2, ' ') + "</" + tag + ">" + nl_;
    }

    void line(int depth, const std::string& text) {
        out_ += std::string(static_cast<size_t>(depth) * 2, ' ') + text + nl_;
    }
    void with_text(int depth, const std::string& tag, const std::vector<Attr>& attrs, const std::string& text) {
        tag_line(depth, tag, attrs, false, false);
        out_.resize(out_.size() - nl_.size());
        out_ += xml_escape(text) + "</" + tag + ">" + nl_;
    }

    std::string str() const { return out_; }

private:
    void tag_line(int depth, const std::string& tag, const std::vector<Attr>& attrs,
                  bool self_close, bool immediate_close) {
        out_ += std::string(static_cast<size_t>(depth) * 2, ' ');
        out_ += "<" + tag;
        for (const auto& a : attrs) {
            out_ += " " + a.name + "=\"" + (later_version ? escape_later(a.value) : xml_escape(a.value)) + "\"";
        }
        if (self_close) {
            out_ += space_before_slash ? " />" : "/>";
        } else if (immediate_close) {
            out_ += "></" + tag + ">";
        } else {
            out_ += ">";
        }
        out_ += nl_;
    }

    std::string out_;
    std::string nl_;
};

// ── Versions after 5.0 ──────────────────────────────────────────────────────────

// Whether the text of a file still says what the field has.
bool same_value(const XmlBuilder& xml, const Attr& field, const std::string& text) {
    if (field.value == text) return true;
    if (field.kind == Attr::Kind::Text) return false;
    if (field.kind == Attr::Kind::Boolean) return field.value == "true" ? text == "True" : text == "False";
    if (field.value + ";" == text) return true;  // "3024;": no revision
    // A float was read either directly or by way of a double, which can differ in the last bit.
    const bool single = field.kind == Attr::Kind::Float;
    std::string normal, by_double;
    const char* p = text.c_str();
    for (;;) {
        char* e = nullptr;
        const double v = std::strtod(p, &e);
        while (e != p && *e == ' ') ++e;
        // Not a number ("2.2.3"): the field was left at 0.
        if (e == p || (*e && *e != ',')) return field.value == "0";
        normal += xml.num(single ? static_cast<double>(std::strtof(p, nullptr)) : v);
        by_double += xml.num(single ? static_cast<double>(static_cast<float>(v)) : v);
        if (!*e) break;
        normal += ",";
        by_double += ",";
        p = e + 1;
    }
    return normal == field.value || by_double == field.value;
}

// The attributes to write: those of the source in their order and spelling, with the values of
// fields that were changed since, and without those of fields that were emptied.
std::vector<Attr> merge(const XmlBuilder& xml, std::vector<Attr> fields, const LxfmlSource& source) {
    if (source.attrs.empty()) return fields;
    std::vector<Attr> out;
    std::vector<bool> done(fields.size());
    for (const auto& a : source.attrs) {
        size_t i = 0;
        while (i < fields.size() && fields[i].name != a.name) ++i;
        if (i < fields.size()) {
            done[i] = true;
            out.push_back({a.name, same_value(xml, fields[i], a.value) ? a.value : fields[i].value});
        } else if (!a.has_field || a.value.empty()) {
            out.push_back({a.name, a.value});
        }
    }
    // Fields that the file did not have, unless they still have the value they start with.
    for (size_t i = 0; i < fields.size(); ++i) {
        const auto& f = fields[i];
        const bool initial = f.value.empty() || f.value == "0" || (f.name == "fieldOfView" && f.value == "80") ||
                             (f.name == "ay" && f.value == "1");
        if (!done[i] && !initial) out.push_back(f);
    }
    return out;
}

void write_node(XmlBuilder& xml, int depth, const LxfmlNode& n) {
    if (n.name == "#comment") return xml.line(depth, n.text);
    if (n.name == "#text") return xml.line(depth, xml_escape(n.text));
    std::vector<Attr> attrs;
    for (const auto& [k, v] : n.attrs) attrs.push_back({k, v});
    if (!n.children.empty()) {
        xml.open(depth, n.name, attrs);
        for (const auto& c : n.children) write_node(xml, depth + 1, c);
        xml.close(depth, n.name);
    } else if (!n.text.empty()) {
        xml.with_text(depth, n.name, attrs, n.text);
    } else if (n.self_closed) {
        xml.self_closed(depth, n.name, attrs);
    } else {
        xml.open_close_empty(depth, n.name, attrs);
    }
}

// A child element to write: its name and what writes it.
struct Child {
    std::string name;
    std::function<void()> write;
};

// An element with the children in the order of the source. Children the source does not know
// stand after those of the same name, else in the order of `children`.
void write_element(XmlBuilder& xml, int depth, const std::string& tag, std::vector<Attr> fields,
                   const LxfmlSource& source, std::vector<Child> children) {
    const auto attrs = merge(xml, std::move(fields), source);
    const size_t first_other = children.size();
    for (const auto& n : source.other)
        children.push_back({"*", [&xml, depth, &n] { write_node(xml, depth + 1, n); }});
    if (children.empty()) {
        if (source.self_closed) xml.self_closed(depth, tag, attrs);
        else xml.open_close_empty(depth, tag, attrs);
        return;
    }
    xml.open(depth, tag, attrs);

    std::map<std::string, std::vector<size_t>> by_name;  // indices into children, still to write
    for (size_t i = children.size(); i-- > 0;) by_name[children[i].name].push_back(i);
    std::map<std::string, size_t> last_run;
    for (size_t i = 0; i < source.order.size(); ++i) last_run[source.order[i].first] = i;
    std::vector<size_t> unknown;  // children with a name the source does not have
    for (size_t i = 0; i < first_other; ++i)
        if (!last_run.count(children[i].name)) unknown.push_back(i);
    size_t next_unknown = 0;

    for (size_t run = 0; run < source.order.size(); ++run) {
        const auto& [name, count] = source.order[run];
        auto& left = by_name[name];
        if (!left.empty() && name != "*")
            for (; next_unknown < unknown.size() && unknown[next_unknown] < left.back(); ++next_unknown)
                children[unknown[next_unknown]].write();
        for (uint32_t i = 0; !left.empty() && (i < count || last_run[name] == run); ++i) {
            children[left.back()].write();
            left.pop_back();
        }
    }
    for (; next_unknown < unknown.size(); ++next_unknown) children[unknown[next_unknown]].write();
    if (!last_run.count("*"))
        for (size_t i = first_other; i < children.size(); ++i) children[i].write();
    xml.close(depth, tag);
}

void add_properties(XmlBuilder& xml, int depth, const std::vector<LxfmlNode>& properties, std::vector<Child>& out) {
    if (properties.empty()) return;
    out.push_back({"Behaviors", [&xml, depth, &properties] {
        xml.open(depth, "Behaviors", {});
        for (const auto& p : properties) write_node(xml, depth + 1, p);
        xml.close(depth, "Behaviors");
    }});
}

// Version 5.0.
void write_behavior(XmlBuilder& xml, int depth, const LxfmlBehavior& b) {
    const std::vector<Attr> attrs = {{"BehaviorName", b.name}};
    if (b.attributes.empty()) return xml.self_closed(depth, "Behavior", attrs);
    xml.open(depth, "Behavior", attrs);
    for (const auto& [k, v] : b.attributes) xml.self_closed(depth + 1, "Attribute", {{"Key", k}, {"Value", v}});
    xml.close(depth, "Behavior");
}

void add_behaviors(XmlBuilder& xml, int depth, const std::vector<LxfmlBehavior>& behaviors, std::vector<Child>& out) {
    for (const auto& b : behaviors) out.push_back({"Behavior", [&xml, depth, &b] { write_behavior(xml, depth, b); }});
}

// Collects the attributes of lxfml_fields.h that have a value.
struct FieldWriter {
    const XmlBuilder& xml;
    std::vector<Attr> attrs;

    void operator()(const char* name, const std::string& v) {
        if (!v.empty()) attrs.push_back({name, v});
    }
    void operator()(const char* name, const std::optional<double>& v) {
        if (v) attrs.push_back({name, xml.num(*v), Attr::Kind::Double});
    }
    template <size_t N> void operator()(const char* name, const std::optional<std::array<double, N>>& v) {
        if (v) attrs.push_back({name, xml.nums(v->data(), N), Attr::Kind::Double});
    }
};

using namespace lxfml_detail;

std::string design(int32_t id, const std::string& revision) {
    return std::to_string(id) + (revision.empty() ? "" : ";" + revision);
}

// refID, unless the element is known by its uuid.
std::vector<Attr> id_attrs(const XmlBuilder& xml, int32_t ref_id, const std::string& uuid) {
    if (xml.uuids && ref_id == 0 && !uuid.empty()) return {};
    return {{"refID", std::to_string(ref_id), Attr::Kind::Integer}};
}

void write_explode(XmlBuilder& xml, int depth, const LxfmlExplode& x) {
    FieldWriter w{xml, {}};
    explode_fields(w, x);
    std::vector<Child> children;
    if (xml.uuids) {
        for (const auto& p : x.parts)
            children.push_back({"Part", [&xml, depth, &p] { xml.self_closed(depth + 1, "Part", {{"partRef", p}}); }});
    } else if (!x.parts.empty()) {
        children.push_back({"Parts", [&xml, depth, &x] {
            std::string list;
            for (const auto& p : x.parts) list += (list.empty() ? "" : ",") + p;
            xml.self_closed(depth + 1, "Parts", {{"partRefs", list}});
        }});
    }
    for (const auto& a : x.arrows) {
        children.push_back({"Arrow", [&xml, depth, &a] {
            FieldWriter wa{xml, {}};
            arrow_fields(wa, a);
            write_element(xml, depth + 1, "Arrow", std::move(wa.attrs), a.source, {});
        }});
    }
    for (const auto& e : x.explodes)
        children.push_back({"Explode", [&xml, depth, &e] { write_explode(xml, depth + 1, e); }});
    write_element(xml, depth, "Explode", std::move(w.attrs), x.source, std::move(children));
}

void add_views(XmlBuilder& xml, int depth, const std::vector<LxfmlExtraView>& views, std::vector<Child>& out) {
    for (const auto& v : views) {
        out.push_back({v.kind, [&xml, depth, &v] {
            FieldWriter w{xml, {}};
            head_fields(w, v);
            std::vector<Child> children;
            for (const auto& e : v.explodes)
                children.push_back({"Explode", [&xml, depth, &e] { write_explode(xml, depth + 1, e); }});
            write_element(xml, depth, v.kind, std::move(w.attrs), v.source, std::move(children));
        }});
    }
}

void add_fitting_ranges(XmlBuilder& xml, int depth, const std::vector<LxfmlFittingRange>& ranges,
                        std::vector<Child>& out) {
    for (const auto& r : ranges) {
        out.push_back({"CameraFittingRange", [&xml, depth, &r] {
            xml.self_closed(depth, "CameraFittingRange",
                            {{"range", std::to_string(r.first) + "," + std::to_string(r.last)}});
        }});
    }
}

void write_build_step(XmlBuilder& xml, int depth, const LxfmlBuildStep& s);

void write_sub_build(XmlBuilder& xml, int depth, const LxfmlSubBuild& x) {
    FieldWriter w{xml, {}};
    head_fields(w, x);
    std::vector<Child> children;
    for (const auto& s : x.steps)
        children.push_back({"Step", [&xml, depth, &s] { write_build_step(xml, depth + 1, s); }});
    add_fitting_ranges(xml, depth + 1, x.fitting_ranges, children);
    add_views(xml, depth + 1, x.views, children);
    add_properties(xml, depth + 1, x.properties, children);
    write_element(xml, depth, "SubBuild", std::move(w.attrs), x.source, std::move(children));
}

void write_build_step(XmlBuilder& xml, int depth, const LxfmlBuildStep& s) {
    FieldWriter w{xml, {}};
    head_fields(w, s);
    std::vector<Child> children;
    add_views(xml, depth + 1, s.views, children);
    for (const auto& x : s.sub_builds)
        children.push_back({"SubBuild", [&xml, depth, &x] { write_sub_build(xml, depth + 1, x); }});
    for (const auto& b : s.bricks) {
        children.push_back({"In", [&xml, depth, &b] {
            FieldWriter wb{xml, {}};
            step_brick_fields(wb, b);
            write_element(xml, depth + 1, "In", std::move(wb.attrs), b.source, {});
        }});
    }
    for (const auto& e : s.explodes)
        children.push_back({"Explode", [&xml, depth, &e] { write_explode(xml, depth + 1, e); }});
    add_properties(xml, depth + 1, s.properties, children);
    write_element(xml, depth, "Step", std::move(w.attrs), s.source, std::move(children));
}

void write_instruction(XmlBuilder& xml, int depth, const LxfmlInstruction& x) {
    FieldWriter w{xml, {}};
    head_fields(w, x);
    std::vector<Child> children = {{"Steps", [&xml, depth, &x] {
        FieldWriter ws{xml, {}};
        steps_fields(ws, x);
        std::vector<Child> inside;
        for (const auto& s : x.steps)
            inside.push_back({"Step", [&xml, depth, &s] { write_build_step(xml, depth + 2, s); }});
        add_fitting_ranges(xml, depth + 2, x.fitting_ranges, inside);
        add_views(xml, depth + 2, x.views, inside);
        write_element(xml, depth + 1, "Steps", std::move(ws.attrs), x.steps_source, std::move(inside));
    }}};
    write_element(xml, depth, "BuildingInstruction", std::move(w.attrs), x.source, std::move(children));
}

void write_bag(XmlBuilder& xml, int depth, const LxfmlBag& b) {
    FieldWriter w{xml, {}};
    bag_fields(w, b);
    std::vector<Child> children;
    for (const auto& ref : b.bricks)
        children.push_back({"Brick", [&xml, depth, &ref] { xml.self_closed(depth + 1, "Brick", {{"brickRef", ref}}); }});
    write_element(xml, depth, b.kind, std::move(w.attrs), b.source, std::move(children));
}

// ── v5 Bricks serializer ─────────────────────────────────────────────────────────

void write_bone(XmlBuilder& xml, int depth, const LxfmlBone& b) {
    auto attrs = id_attrs(xml, b.ref_id, b.uuid);
    if (!b.uuid.empty()) attrs.push_back({"uuid", b.uuid});
    if (b.has_transformation) {
        attrs.push_back({"transformation", xml.nums(b.transform, 12), Attr::Kind::Float});
    } else {
        attrs.push_back({"angle", xml.num(b.angle), Attr::Kind::Float});
        attrs.push_back({"ax", xml.num(b.ax), Attr::Kind::Float});
        attrs.push_back({"ay", xml.num(b.ay), Attr::Kind::Float});
        attrs.push_back({"az", xml.num(b.az), Attr::Kind::Float});
        attrs.push_back({"tx", xml.num(b.tx), Attr::Kind::Float});
        attrs.push_back({"ty", xml.num(b.ty), Attr::Kind::Float});
        attrs.push_back({"tz", xml.num(b.tz), Attr::Kind::Float});
    }
    std::vector<Child> children;
    add_behaviors(xml, depth + 1, b.behaviors, children);
    add_properties(xml, depth + 1, b.properties, children);
    if (xml.later_version || !children.empty()) return write_element(xml, depth, "Bone", attrs, b.source, children);
    // Up to 5.0 Bone is never self-closed in any real file (224054/224054 use the open-tag/
    // close-tag-on-next-line form despite having no real child content) — universal,
    // unlike Part/Group where the shape varies per-instance.
    xml.open_close_empty(depth, "Bone", attrs);
}

void write_part_v5(XmlBuilder& xml, int depth, const LxfmlPart& p) {
    auto attrs = id_attrs(xml, p.ref_id, p.uuid);
    if (!p.uuid.empty()) attrs.push_back({"uuid", p.uuid});
    attrs.push_back({"designID", design(p.design_id, p.design_revision), Attr::Kind::Integer});
    if (!p.part_type.empty()) attrs.push_back({"partType", p.part_type});
    attrs.push_back({"materials", p.materials});
    if (!p.decoration.empty()) attrs.push_back({"decoration", p.decoration});
    if (!p.sticker_sheet_id.empty()) attrs.push_back({"stickerSheetId", p.sticker_sheet_id});
    if (!p.variant_id.empty()) attrs.push_back({"variantID", p.variant_id});
    std::vector<Child> children;
    for (const auto& s : p.stickers) {
        children.push_back({"Sticker", [&xml, depth, &s] {
            FieldWriter w{xml, {}};
            sticker_fields(w, s);
            write_element(xml, depth + 1, "Sticker", std::move(w.attrs), s.source, {});
        }});
    }
    for (const auto& b : p.bones) children.push_back({"Bone", [&xml, depth, &b] { write_bone(xml, depth + 1, b); }});
    add_behaviors(xml, depth + 1, p.behaviors, children);
    add_properties(xml, depth + 1, p.properties, children);
    write_element(xml, depth, "Part", std::move(attrs), p.source, std::move(children));
}

void write_bricks(XmlBuilder& xml, int depth, const LxfmlFile& lxfml) {
    std::vector<Attr> attrs;
    if (lxfml.has_bricks_camera_ref) {
        attrs.push_back({"cameraRef", std::to_string(lxfml.bricks_camera_ref), Attr::Kind::Integer});
    }
    std::vector<Child> bricks;
    bricks.reserve(lxfml.bricks.size());
    for (const auto& brick : lxfml.bricks) {
        bricks.push_back({"Brick", [&xml, depth, &brick] {
            auto battrs = id_attrs(xml, brick.ref_id, brick.uuid);
            battrs.push_back({"designID", design(brick.design_id, brick.design_revision), Attr::Kind::Integer});
            if (brick.has_item_nos) battrs.push_back({"itemNos", brick.item_nos});
            if (!brick.uuid.empty()) battrs.push_back({"uuid", brick.uuid});
            if (!brick.decoration_brief_id.empty()) battrs.push_back({"decorationBriefId", brick.decoration_brief_id});
            std::vector<Child> children;
            if (xml.later_version) add_properties(xml, depth + 2, brick.properties, children);
            for (const auto& part : brick.parts)
                children.push_back({"Part", [&xml, depth, &part] { write_part_v5(xml, depth + 2, part); }});
            add_behaviors(xml, depth + 2, brick.behaviors, children);
            write_element(xml, depth + 1, "Brick", std::move(battrs), brick.source, std::move(children));
        }});
    }
    write_element(xml, depth, "Bricks", std::move(attrs), lxfml.bricks_source, std::move(bricks));
}

// ── v4 Scene serializer ──────────────────────────────────────────────────────────

void write_rigid_ref(XmlBuilder& xml, int depth, const LxfmlRigidRef& rr) {
    std::vector<Attr> attrs = {{"rigidRef", std::to_string(rr.rigid_ref), Attr::Kind::Integer}};
    if (!rr.rigid_uuid.empty()) attrs = {{"rigidRef", rr.rigid_uuid}};
    if (rr.side) attrs.push_back({"side", std::to_string(*rr.side), Attr::Kind::Integer});
    if (rr.has_vec3_form) {
        attrs.push_back({"a", xml.nums(rr.a, 3), Attr::Kind::Float});
        attrs.push_back({"z", xml.nums(rr.z, 3), Attr::Kind::Float});
        attrs.push_back({"t", xml.nums(rr.t, 3), Attr::Kind::Float});
    } else {
        attrs.push_back({"ax", xml.num(rr.ax), Attr::Kind::Float});
        attrs.push_back({"ay", xml.num(rr.ay), Attr::Kind::Float});
        attrs.push_back({"az", xml.num(rr.az), Attr::Kind::Float});
        attrs.push_back({"zx", xml.num(rr.zx), Attr::Kind::Float});
        attrs.push_back({"zy", xml.num(rr.zy), Attr::Kind::Float});
        attrs.push_back({"zz", xml.num(rr.zz), Attr::Kind::Float});
        attrs.push_back({"tx", xml.num(rr.tx), Attr::Kind::Float});
        attrs.push_back({"ty", xml.num(rr.ty), Attr::Kind::Float});
        attrs.push_back({"tz", xml.num(rr.tz), Attr::Kind::Float});
    }
    write_element(xml, depth, "RigidRef", std::move(attrs), rr.source, {});
}

void write_group_ref(XmlBuilder& xml, int depth, const LxfmlGroupRef& gr) {
    std::vector<Attr> attrs = {
        {"groupRef", std::to_string(gr.group_ref), Attr::Kind::Integer},
        {"ax", xml.num(gr.ax), Attr::Kind::Float}, {"ay", xml.num(gr.ay), Attr::Kind::Float}, {"az", xml.num(gr.az), Attr::Kind::Float},
        {"zx", xml.num(gr.zx), Attr::Kind::Float}, {"zy", xml.num(gr.zy), Attr::Kind::Float}, {"zz", xml.num(gr.zz), Attr::Kind::Float},
        {"tx", xml.num(gr.tx), Attr::Kind::Float}, {"ty", xml.num(gr.ty), Attr::Kind::Float}, {"tz", xml.num(gr.tz), Attr::Kind::Float},
    };
    xml.self_closed(depth, "GroupRef", attrs);
}

void write_joint(XmlBuilder& xml, int depth, const LxfmlJoint& j) {
    std::vector<Attr> attrs = {{"type", j.type}};
    if (xml.later_version) {
        std::vector<Child> children;
        for (const auto& rr : j.rigid_refs)
            children.push_back({"RigidRef", [&xml, depth, &rr] { write_rigid_ref(xml, depth + 1, rr); }});
        return write_element(xml, depth, "Joint", std::move(attrs), j.source, std::move(children));
    }
    if (j.rigid_refs.empty() && j.group_refs.empty()) {
        xml.self_closed(depth, "Joint", attrs);
        return;
    }
    xml.open(depth, "Joint", attrs);
    for (const auto& rr : j.rigid_refs) write_rigid_ref(xml, depth + 1, rr);
    for (const auto& gr : j.group_refs) write_group_ref(xml, depth + 1, gr);
    xml.close(depth, "Joint");
}

void write_scene_part(XmlBuilder& xml, int depth, const LxfmlScenePart& p) {
    std::vector<Attr> attrs = {{"refID", std::to_string(p.ref_id), Attr::Kind::Integer}};
    if (!p.name.empty()) attrs.push_back({"name", p.name});
    attrs.push_back({"designID", std::to_string(p.design_id), Attr::Kind::Integer});
    attrs.push_back({"materialID", std::to_string(p.material_id), Attr::Kind::Integer});
    if (!p.item_nos.empty()) attrs.push_back({"itemNos", p.item_nos});
    if (p.has_assembly) {
        attrs.push_back({"assemblyID", std::to_string(p.assembly_id), Attr::Kind::Integer});
        attrs.push_back({"assemblyRefID", std::to_string(p.assembly_ref_id), Attr::Kind::Integer});
    }
    attrs.push_back({"angle", xml.num(p.angle), Attr::Kind::Float});
    attrs.push_back({"ax", xml.num(p.ax), Attr::Kind::Float});
    attrs.push_back({"ay", xml.num(p.ay), Attr::Kind::Float});
    attrs.push_back({"az", xml.num(p.az), Attr::Kind::Float});
    attrs.push_back({"tx", xml.num(p.tx), Attr::Kind::Float});
    attrs.push_back({"ty", xml.num(p.ty), Attr::Kind::Float});
    attrs.push_back({"tz", xml.num(p.tz), Attr::Kind::Float});

    if (p.sub_materials.empty() && p.decorations.empty()) {
        if (p.empty_self_closed) {
            xml.self_closed(depth, "Part", attrs);
        } else {
            xml.open_close_empty(depth, "Part", attrs);
        }
        return;
    }
    xml.open(depth, "Part", attrs);
    for (const auto& sm : p.sub_materials) {
        xml.self_closed(depth + 1, "SubMaterial", {
            {"surfaceID", std::to_string(sm.surface_id), Attr::Kind::Integer},
            {"materialID", std::to_string(sm.material_id), Attr::Kind::Integer},
        });
    }
    for (const auto& d : p.decorations) {
        xml.self_closed(depth + 1, "Decoration", {
            {"surfaceID", std::to_string(d.surface_id), Attr::Kind::Integer},
            {"decorationID", std::to_string(d.decoration_id), Attr::Kind::Integer},
        });
    }
    xml.close(depth, "Part");
}

void write_scene_group(XmlBuilder& xml, int depth, const LxfmlSceneGroup& g) {
    std::vector<Attr> attrs = {{"refID", std::to_string(g.ref_id), Attr::Kind::Integer}};
    if (!g.name.empty()) attrs.push_back({"name", g.name});
    attrs.push_back({"angle", xml.num(g.angle), Attr::Kind::Float});
    attrs.push_back({"ax", xml.num(g.ax), Attr::Kind::Float});
    attrs.push_back({"ay", xml.num(g.ay), Attr::Kind::Float});
    attrs.push_back({"az", xml.num(g.az), Attr::Kind::Float});
    attrs.push_back({"tx", xml.num(g.tx), Attr::Kind::Float});
    attrs.push_back({"ty", xml.num(g.ty), Attr::Kind::Float});
    attrs.push_back({"tz", xml.num(g.tz), Attr::Kind::Float});

    if (g.parts.empty() && g.joints.empty()) {
        if (g.empty_self_closed) {
            xml.self_closed(depth, "Group", attrs);
        } else {
            xml.open_close_empty(depth, "Group", attrs);
        }
        return;
    }
    xml.open(depth, "Group", attrs);
    for (const auto& p : g.parts) write_scene_part(xml, depth + 1, p);
    for (const auto& j : g.joints) write_joint(xml, depth + 1, j);
    xml.close(depth, "Group");
}

void write_scene(XmlBuilder& xml, int depth, const LxfmlScene& scene) {
    std::vector<Attr> attrs;
    if (scene.has_camera_ref_id) {
        attrs.push_back({"cameraRefID", std::to_string(scene.camera_ref_id), Attr::Kind::Integer});
    }
    if (scene.models.empty()) {
        xml.self_closed(depth, "Scene", attrs);
        return;
    }
    xml.open(depth, "Scene", attrs);
    for (const auto& model : scene.models) {
        std::vector<Attr> mattrs;
        if (!model.name.empty()) mattrs.push_back({"name", model.name});
        if (model.groups.empty() && model.joints.empty()) {
            xml.self_closed(depth + 1, "Model", mattrs);
            continue;
        }
        xml.open(depth + 1, "Model", mattrs);
        for (const auto& g : model.groups) write_scene_group(xml, depth + 2, g);
        for (const auto& j : model.joints) write_joint(xml, depth + 2, j);
        xml.close(depth + 1, "Model");
    }
    xml.close(depth, "Scene");
}

// ── v2 Models serializer (alphabetical attribute order, %.8f floats) ─────────────

void write_v2_subbrick(XmlBuilder& xml, int depth, const LxfmlSubBrick& sb) {
    // Alphabetical: materialID, surfaceID.
    xml.self_closed(depth, "SubBrick", {
        {"materialID", std::to_string(sb.material_id), Attr::Kind::Integer},
        {"surfaceID", std::to_string(sb.surface_id), Attr::Kind::Integer},
    });
}

void write_v2_brick(XmlBuilder& xml, int depth, const LxfmlV2Brick& b) {
    // Alphabetical order: angle, [assemblyID, assemblyRefID], ax, ay, az, brickID,
    // brickName, brickRefID, materialID, objectUniqueID, rotPivW/X/Y/Z, x, y, z.
    std::vector<Attr> attrs = {{"angle", format_float8(b.angle)}};
    if (b.has_assembly) {
        attrs.push_back({"assemblyID", std::to_string(b.assembly_id), Attr::Kind::Integer});
        attrs.push_back({"assemblyRefID", std::to_string(b.assembly_ref_id), Attr::Kind::Integer});
    }
    attrs.push_back({"ax", format_float8(b.ax)});
    attrs.push_back({"ay", format_float8(b.ay)});
    attrs.push_back({"az", format_float8(b.az)});
    attrs.push_back({"brickID", std::to_string(b.brick_id), Attr::Kind::Integer});
    attrs.push_back({"brickName", b.brick_name});
    attrs.push_back({"brickRefID", std::to_string(b.brick_ref_id), Attr::Kind::Integer});
    if (b.has_material_id) attrs.push_back({"materialID", std::to_string(b.material_id), Attr::Kind::Integer});
    attrs.push_back({"objectUniqueID", std::to_string(b.object_unique_id), Attr::Kind::Integer});
    attrs.push_back({"rotPivW", format_float8(b.rot_piv_w)});
    attrs.push_back({"rotPivX", format_float8(b.rot_piv_x)});
    attrs.push_back({"rotPivY", format_float8(b.rot_piv_y)});
    attrs.push_back({"rotPivZ", format_float8(b.rot_piv_z)});
    attrs.push_back({"x", format_float8(b.x)});
    attrs.push_back({"y", format_float8(b.y)});
    attrs.push_back({"z", format_float8(b.z)});

    if (b.sub_bricks.empty()) {
        xml.self_closed(depth, "Brick", attrs);
        return;
    }
    xml.open(depth, "Brick", attrs);
    for (const auto& sb : b.sub_bricks) write_v2_subbrick(xml, depth + 1, sb);
    xml.close(depth, "Brick");
}

void write_v2_group(XmlBuilder& xml, int depth, const LxfmlV2Group& g) {
    // Alphabetical: angle, [assemblyID], ax, ay, az, groupID, groupName, groupRefID,
    // objectUniqueID, rotPivW/X/Y/Z, x, y, z.
    std::vector<Attr> attrs = {{"angle", format_float8(g.angle)}};
    if (g.has_assembly) attrs.push_back({"assemblyID", std::to_string(g.assembly_id), Attr::Kind::Integer});
    attrs.push_back({"ax", format_float8(g.ax)});
    attrs.push_back({"ay", format_float8(g.ay)});
    attrs.push_back({"az", format_float8(g.az)});
    attrs.push_back({"groupID", std::to_string(g.group_id), Attr::Kind::Integer});
    attrs.push_back({"groupName", g.group_name});
    attrs.push_back({"groupRefID", std::to_string(g.group_ref_id), Attr::Kind::Integer});
    attrs.push_back({"objectUniqueID", std::to_string(g.object_unique_id), Attr::Kind::Integer});
    attrs.push_back({"rotPivW", format_float8(g.rot_piv_w)});
    attrs.push_back({"rotPivX", format_float8(g.rot_piv_x)});
    attrs.push_back({"rotPivY", format_float8(g.rot_piv_y)});
    attrs.push_back({"rotPivZ", format_float8(g.rot_piv_z)});
    attrs.push_back({"x", format_float8(g.x)});
    attrs.push_back({"y", format_float8(g.y)});
    attrs.push_back({"z", format_float8(g.z)});

    if (g.child_order.empty()) {
        xml.self_closed(depth, "Group", attrs);
        return;
    }
    xml.open(depth, "Group", attrs);
    for (const auto& ref : g.child_order) {
        if (ref.kind == LxfmlV2ChildRef::Kind::Brick) {
            write_v2_brick(xml, depth + 1, g.bricks[ref.index]);
        } else {
            write_v2_group(xml, depth + 1, g.groups[ref.index]);
        }
    }
    xml.close(depth, "Group");
}

void write_v2_model(XmlBuilder& xml, int depth, const LxfmlV2Model& m) {
    // Alphabetical: angle, ax, ay, az, modelName, rotPivW/X/Y/Z, x, y, z.
    std::vector<Attr> attrs = {
        {"angle", format_float8(m.angle)},
        {"ax", format_float8(m.ax)}, {"ay", format_float8(m.ay)}, {"az", format_float8(m.az)},
        {"modelName", m.model_name},
        {"rotPivW", format_float8(m.rot_piv_w)}, {"rotPivX", format_float8(m.rot_piv_x)},
        {"rotPivY", format_float8(m.rot_piv_y)}, {"rotPivZ", format_float8(m.rot_piv_z)},
        {"x", format_float8(m.x)}, {"y", format_float8(m.y)}, {"z", format_float8(m.z)},
    };
    if (m.child_order.empty()) {
        xml.self_closed(depth, "Model", attrs);
        return;
    }
    xml.open(depth, "Model", attrs);
    for (const auto& ref : m.child_order) {
        if (ref.kind == LxfmlV2ChildRef::Kind::Brick) {
            write_v2_brick(xml, depth + 1, m.bricks[ref.index]);
        } else {
            write_v2_group(xml, depth + 1, m.groups[ref.index]);
        }
    }
    xml.close(depth, "Model");
}

// ── Shared elements ───────────────────────────────────────────────────────────

void write_camera(XmlBuilder& xml, int depth, const LxfmlCamera& c) {
    std::vector<Attr> attrs = {{"refID", std::to_string(c.ref_id), Attr::Kind::Integer}};
    if (!c.name.empty()) attrs.push_back({"name", c.name});
    attrs.push_back({"fieldOfView", xml.num(c.field_of_view), Attr::Kind::Float});
    if (c.has_orthographic) attrs.push_back({"orthographic", c.orthographic ? "true" : "false", Attr::Kind::Boolean});
    if (c.has_distance) attrs.push_back({"distance", xml.num(c.distance), Attr::Kind::Float});
    if (c.has_transformation) {
        attrs.push_back({"transformation", xml.nums(c.transformation, 12), Attr::Kind::Float});
    } else {
        attrs.push_back({"angle", xml.num(c.angle), Attr::Kind::Float});
        attrs.push_back({"ax", xml.num(c.ax), Attr::Kind::Float});
        attrs.push_back({"ay", xml.num(c.ay), Attr::Kind::Float});
        attrs.push_back({"az", xml.num(c.az), Attr::Kind::Float});
        attrs.push_back({"tx", xml.num(c.tx), Attr::Kind::Float});
        attrs.push_back({"ty", xml.num(c.ty), Attr::Kind::Float});
        attrs.push_back({"tz", xml.num(c.tz), Attr::Kind::Float});
    }
    write_element(xml, depth, "Camera", std::move(attrs), c.source, {});
}

void write_rigid(XmlBuilder& xml, int depth, const LxfmlRigid& r) {
    auto attrs = id_attrs(xml, r.ref_id, r.uuid);
    if (!r.uuid.empty()) attrs.push_back({"uuid", r.uuid});
    if (r.has_transformation) {
        attrs.push_back({"transformation", xml.nums(r.transformation, 12), Attr::Kind::Float});
    } else {
        attrs.push_back({"angle", xml.num(r.angle), Attr::Kind::Float});
        attrs.push_back({"ax", xml.num(r.ax), Attr::Kind::Float});
        attrs.push_back({"ay", xml.num(r.ay), Attr::Kind::Float});
        attrs.push_back({"az", xml.num(r.az), Attr::Kind::Float});
        attrs.push_back({"tx", xml.num(r.tx), Attr::Kind::Float});
        attrs.push_back({"ty", xml.num(r.ty), Attr::Kind::Float});
        attrs.push_back({"tz", xml.num(r.tz), Attr::Kind::Float});
    }
    if (!r.bone_refs.empty()) {
        attrs.push_back({"boneRefs", format_int_list(r.bone_refs)});
    }
    std::vector<Child> children;
    for (const auto& b : r.bone_uuids)
        children.push_back({"Bone", [&xml, depth, &b] { xml.self_closed(depth + 1, "Bone", {{"boneRef", b}}); }});
    write_element(xml, depth, "Rigid", std::move(attrs), r.source, std::move(children));
}

void write_group_system_group(XmlBuilder& xml, int depth, const LxfmlGroupSystemGroup& g) {
    std::vector<Attr> attrs = {
        {"transformation", xml.nums(g.transformation, 12), Attr::Kind::Float},
        {"pivot", xml.nums(g.pivot, 3), Attr::Kind::Float},
        {"partRefs", format_int_list(g.part_refs)},
    };
    if (g.children.empty() && g.behaviors.empty()) {
        xml.self_closed(depth, "Group", attrs);
        return;
    }
    xml.open(depth, "Group", attrs);
    for (const auto& b : g.behaviors) write_behavior(xml, depth + 1, b);
    for (const auto& c : g.children) write_group_system_group(xml, depth + 1, c);
    xml.close(depth, "Group");
}

void write_step(XmlBuilder& xml, int depth, const LxfmlStep& s, bool v5);

// The steps with the cameras that stand between them.
void write_steps(XmlBuilder& xml, int depth, const std::vector<LxfmlStep>& steps,
                 const std::vector<LxfmlStepCamera>& cameras, bool v5) {
    for (size_t i = 0; i <= steps.size(); ++i) {
        for (const auto& c : cameras) {
            // One placed past the last step goes to the end.
            const size_t at = std::min(static_cast<size_t>(std::max(c.before_step, 0)), steps.size());
            if (at == i) xml.self_closed(depth, "Camera", {{"cameraRef", std::to_string(c.camera_ref), Attr::Kind::Integer}});
        }
        if (i < steps.size()) write_step(xml, depth, steps[i], v5);
    }
}

void write_step(XmlBuilder& xml, int depth, const LxfmlStep& s, bool v5) {
    std::vector<Attr> attrs = {{"name", s.name}};
    if (s.has_camera_ref_id) attrs.push_back({"cameraRefID", std::to_string(s.camera_ref_id), Attr::Kind::Integer});
    if (!s.exploded.empty()) attrs.push_back({"exploded", s.exploded});
    if (s.part_refs.empty() && s.steps.empty() && s.cameras.empty()) {
        xml.self_closed(depth, "Step", attrs);
        return;
    }
    xml.open(depth, "Step", attrs);
    for (const auto& pr : s.part_refs) {
        std::vector<Attr> refs = {{v5 ? "partRef" : "partRefID", std::to_string(pr.part_ref_id)}};
        if (!pr.exploded.empty()) refs.push_back({"exploded", pr.exploded});
        xml.self_closed(depth + 1, "PartRef", refs);
    }
    write_steps(xml, depth + 1, s.steps, s.cameras, v5);
    xml.close(depth, "Step");
}

void write_meta_later(XmlBuilder& xml, const LxfmlMeta& m) {
    std::vector<Child> children;
    const auto& a = m.application;
    auto known = [&](std::string_view name) {
        return std::any_of(m.source.order.begin(), m.source.order.end(), [&](const auto& o) { return o.first == name; });
    };
    if (known("Application") || !a.name.empty() || a.version_major || a.version_minor) {
        children.push_back({"Application", [&xml, &a] {
            write_element(xml, 2, "Application",
                          {{"name", a.name},
                           {"versionMajor", std::to_string(a.version_major), Attr::Kind::Integer},
                           {"versionMinor", std::to_string(a.version_minor), Attr::Kind::Integer}},
                          a.source, {});
        }});
    }
    if (known("Brand") || !m.brand.empty())
        children.push_back({"Brand", [&xml, &m] { write_element(xml, 2, "Brand", {{"name", m.brand}}, m.brand_source, {}); }});
    if (known("BrickSet") || !m.brick_set_version.empty())
        children.push_back({"BrickSet", [&xml, &m] {
            write_element(xml, 2, "BrickSet", {{"version", m.brick_set_version}}, m.brick_set_source, {});
        }});
    for (const auto& o : m.other) {
        children.push_back({o.element, [&xml, &o] {
            LxfmlNode n;
            n.name = o.element;
            n.attrs = o.attrs;
            n.text = o.text;
            write_node(xml, 2, n);
        }});
    }
    write_element(xml, 1, "Meta", {}, m.source, std::move(children));
}

void write_rigid_systems_later(XmlBuilder& xml, const LxfmlFile& f) {
    std::vector<Child> systems;
    for (const auto& rs : f.rigid_systems) {
        systems.push_back({"RigidSystem", [&xml, &rs] {
            std::vector<Child> children;
            for (const auto& r : rs.rigids) children.push_back({"Rigid", [&xml, &r] { write_rigid(xml, 3, r); }});
            for (const auto& j : rs.joints) children.push_back({"Joint", [&xml, &j] { write_joint(xml, 3, j); }});
            write_element(xml, 2, "RigidSystem", {}, rs.source, std::move(children));
        }});
    }
    write_element(xml, 1, "RigidSystems", {}, f.rigid_systems_source, std::move(systems));
}

// The whole file, for versions after 5.0.
std::string write_later(const LxfmlFile& f) {
    XmlBuilder xml(f.uses_lf_line_endings ? "\n" : f.uses_double_cr_line_endings ? "\r\r\n" : "\r\n");
    xml.later_version = true;
    xml.uuids = f.version_major >= 8;
    xml.space_before_slash = f.space_before_slash;
    if (!f.declaration.empty()) xml.raw(f.declaration);
    else xml.raw("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>");
    xml.blank_line();

    std::vector<Attr> attrs = {{"versionMajor", std::to_string(f.version_major), Attr::Kind::Integer},
                               {"versionMinor", std::to_string(f.version_minor), Attr::Kind::Integer}};
    if (f.version_major >= 6 && f.source.attrs.empty()) attrs.push_back({"versionPatch", "0"});
    if (!f.name.empty()) attrs.push_back({"name", f.name});

    std::vector<Child> children;
    if (f.has_meta) children.push_back({"Meta", [&] { write_meta_later(xml, f.meta); }});
    if (f.has_cameras) {
        children.push_back({"Cameras", [&] {
            std::vector<Child> cameras;
            for (const auto& c : f.cameras) cameras.push_back({"Camera", [&xml, &c] { write_camera(xml, 2, c); }});
            write_element(xml, 1, "Cameras", {}, f.cameras_source, std::move(cameras));
        }});
    }
    if (f.format == LxfmlFormat::Bricks) children.push_back({"Bricks", [&] { write_bricks(xml, 1, f); }});
    if (f.has_rigid_systems) children.push_back({"RigidSystems", [&] { write_rigid_systems_later(xml, f); }});
    if (!f.bags.empty() || !f.bags_source.order.empty()) {
        children.push_back({"Bags", [&] {
            std::vector<Child> bags;
            for (const auto& b : f.bags) bags.push_back({b.kind, [&xml, &b] { write_bag(xml, 2, b); }});
            write_element(xml, 1, "Bags", {}, f.bags_source, std::move(bags));
        }});
    }
    if (f.version_major >= 8) {
        if (!f.instructions.empty() || f.building_instructions != LxfmlFile::ElementShape::Absent) {
            children.push_back({"BuildingInstructions", [&] {
                std::vector<Child> inside;
                for (const auto& x : f.instructions)
                    inside.push_back({"BuildingInstruction", [&xml, &x] { write_instruction(xml, 2, x); }});
                write_element(xml, 1, "BuildingInstructions", {}, f.building_instructions_source, std::move(inside));
            }});
        }
    } else {
        for (const auto& x : f.instructions)
            children.push_back({"BuildingInstruction", [&xml, &x] { write_instruction(xml, 1, x); }});
    }
    write_element(xml, 0, "LXFML", std::move(attrs), f.source, std::move(children));

    std::string out = xml.str();
    while (!f.final_line_ending && (out.ends_with('\n') || out.ends_with('\r'))) out.pop_back();
    return out;
}

} // anonymous namespace

std::string lxfml_write(const LxfmlFile& lxfml) {
    if (lxfml.version_major > 5 || (lxfml.version_major == 5 && lxfml.version_minor > 0)) return write_later(lxfml);

    // ~10% of real files use "\r\r\n" as the line ending throughout the whole file
    // instead of plain "\r\n" (see LxfmlFile::uses_double_cr_line_endings) — apply it
    // uniformly rather than special-casing just the declaration line.
    XmlBuilder xml(lxfml.uses_lf_line_endings ? "\n" : lxfml.uses_double_cr_line_endings ? "\r\r\n" : "\r\n");

    // XML declaration: identical in every real file (aside from the line ending above).
    xml.raw("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>");
    xml.blank_line();

    // Root <LXFML ...> — v2 uses majorVersion/minorVersion, v4/v5 use
    // versionMajor/versionMinor[/name].
    {
        std::vector<Attr> attrs;
        if (lxfml.format == LxfmlFormat::Models) {
            attrs = {
                {"majorVersion", std::to_string(lxfml.version_major), Attr::Kind::Integer},
                {"minorVersion", std::to_string(lxfml.version_minor), Attr::Kind::Integer},
            };
        } else {
            attrs = {
                {"versionMajor", std::to_string(lxfml.version_major), Attr::Kind::Integer},
                {"versionMinor", std::to_string(lxfml.version_minor), Attr::Kind::Integer},
            };
            if (!lxfml.name.empty()) attrs.push_back({"name", lxfml.name});
        }
        xml.open(0, "LXFML", attrs);
    }
    if (lxfml.format == LxfmlFormat::Models) xml.blank_line();

    if (lxfml.has_meta) {
        xml.open(1, "Meta", {});
        // Application, Brand, BrickSet in that order, with the other items at their
        // recorded positions.
        struct Item {
            std::string element;
            std::vector<Attr> attrs;
            std::string text;
        };
        std::vector<Item> items;
        if (!lxfml.meta.application.name.empty() ||
            lxfml.meta.application.version_major != 0 ||
            lxfml.meta.application.version_minor != 0) {
            items.push_back({"Application", {
                {"name", lxfml.meta.application.name},
                {"versionMajor", std::to_string(lxfml.meta.application.version_major), Attr::Kind::Integer},
                {"versionMinor", std::to_string(lxfml.meta.application.version_minor), Attr::Kind::Integer},
            }, {}});
        }
        if (!lxfml.meta.brand.empty()) {
            items.push_back({"Brand", {{"name", lxfml.meta.brand}}, {}});
        }
        if (!lxfml.meta.brick_set_version.empty()) {
            items.push_back({"BrickSet", {{"version", lxfml.meta.brick_set_version}}, {}});
        }
        for (const auto& o : lxfml.meta.other) {
            std::vector<Attr> attrs;
            for (const auto& [k, v] : o.attrs) attrs.push_back({k, v});
            size_t at = std::min(o.position, items.size());
            items.insert(items.begin() + static_cast<std::ptrdiff_t>(at), {o.element, attrs, o.text});
        }
        for (const auto& item : items) {
            if (item.text.empty()) xml.self_closed(2, item.element, item.attrs);
            else xml.with_text(2, item.element, item.attrs, item.text);
        }
        xml.close(1, "Meta");
    }

    if (lxfml.has_cameras) {
        if (lxfml.cameras.empty()) {
            xml.self_closed(1, "Cameras", {});
        } else {
            xml.open(1, "Cameras", {});
            for (const auto& c : lxfml.cameras) write_camera(xml, 2, c);
            xml.close(1, "Cameras");
        }
    }

    if (!lxfml.behaviors.empty()) {
        xml.open(1, "Behaviors", {});
        for (const auto& b : lxfml.behaviors) write_behavior(xml, 2, b);
        xml.close(1, "Behaviors");
    }

    switch (lxfml.format) {
        case LxfmlFormat::Bricks:
            write_bricks(xml, 1, lxfml);
            break;
        case LxfmlFormat::Scene:
            write_scene(xml, 1, lxfml.scene);
            break;
        case LxfmlFormat::Models:
            for (const auto& m : lxfml.v2_models) {
                if (&m == &lxfml.v2_models.front()) xml.open(1, "Models", {});
                write_v2_model(xml, 2, m);
            }
            if (!lxfml.v2_models.empty()) xml.close(1, "Models");
            else xml.self_closed(1, "Models", {});
            break;
        case LxfmlFormat::None:
            break;
    }

    if (lxfml.has_rigid_systems) {
        if (lxfml.rigid_systems.empty()) {
            xml.self_closed(1, "RigidSystems", {});
        } else {
            xml.open(1, "RigidSystems", {});
            for (const auto& rs : lxfml.rigid_systems) {
                if (rs.rigids.empty() && rs.joints.empty()) {
                    xml.self_closed(2, "RigidSystem", {});
                    continue;
                }
                xml.open(2, "RigidSystem", {});
                for (const auto& r : rs.rigids) write_rigid(xml, 3, r);
                for (const auto& j : rs.joints) write_joint(xml, 3, j);
                xml.close(2, "RigidSystem");
            }
            xml.close(1, "RigidSystems");
        }
    }

    if (lxfml.has_group_systems) {
        xml.open(1, "GroupSystems", {});
        for (const auto& groups : lxfml.group_systems) {
            if (groups.empty()) {
                xml.open_close_empty(2, "GroupSystem", {});
            } else {
                xml.open(2, "GroupSystem", {});
                for (const auto& g : groups) write_group_system_group(xml, 3, g);
                xml.close(2, "GroupSystem");
            }
        }
        xml.close(1, "GroupSystems");
    }

    // v2's fixed template has a blank line before BuildingInstructions (see the
    // Prepacks/trailing blank-line block below for the rest of that template).
    if (lxfml.format == LxfmlFormat::Models &&
        lxfml.building_instructions != LxfmlFile::ElementShape::Absent) {
        xml.blank_line();
    }

    switch (lxfml.building_instructions) {
        case LxfmlFile::ElementShape::Absent:
            break;
        case LxfmlFile::ElementShape::SelfClosed:
            xml.self_closed(1, "BuildingInstructions", {});
            break;
        case LxfmlFile::ElementShape::OpenEmpty:
            if (lxfml.building_instruction_data.empty()) {
                xml.open_close_empty(1, "BuildingInstructions", {});
            } else {
                xml.open(1, "BuildingInstructions", {});
                for (const auto& bi : lxfml.building_instruction_data) {
                    std::vector<Attr> attrs;
                    if (!bi.name.empty()) attrs.push_back({"name", bi.name});
                    if (bi.has_camera_ref_id) attrs.push_back({"cameraRefID", std::to_string(bi.camera_ref_id)});
                    if (bi.steps.empty() && bi.cameras.empty()) {
                        xml.self_closed(2, "BuildingInstruction", attrs);
                        continue;
                    }
                    xml.open(2, "BuildingInstruction", attrs);
                    write_steps(xml, 3, bi.steps, bi.cameras, lxfml.format == LxfmlFormat::Bricks);
                    xml.close(2, "BuildingInstruction");
                }
                xml.close(1, "BuildingInstructions");
            }
            break;
    }

    if (lxfml.has_prepacks) {
        xml.blank_line();
        xml.self_closed(1, "Prepacks", {});
        xml.blank_line();
    }

    xml.close(0, "LXFML");
    return xml.str();
}

} // namespace lu::assets
