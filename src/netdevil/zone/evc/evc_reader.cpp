#include "netdevil/zone/evc/evc_reader.h"

#include "common/xml/xml_doc.h"

#include <algorithm>
#include <cstdlib>
#include <initializer_list>
#include <string_view>

namespace lu::assets {

namespace {

struct Reader {
    std::vector<std::string>& unmodeled;

    void note(const std::string& s) { unmodeled.push_back(s); }

    // Reports attributes, child elements and text that are not listed.
    void check(const XmlNode& n, std::initializer_list<std::string_view> attrs,
               std::initializer_list<std::string_view> children, bool text = false) {
        for (const auto& a : n.attrs)
            if (std::find(attrs.begin(), attrs.end(), a.name) == attrs.end()) note(n.name + "@" + a.name);
        for (const auto& c : n.children) {
            if (c.is_element()) {
                if (std::find(children.begin(), children.end(), c.name) == children.end()) note(n.name + "/" + c.name);
            } else if (!text && c.raw.find_first_not_of(" \t\r\n") != std::string::npos) {
                note(n.name + "/text");
            }
        }
    }

    float number(const XmlNode& n, const char* attr) {
        auto v = n.attr_value(attr);
        if (!v) { note(n.name + " has no " + attr); return 0.0f; }
        char* end = nullptr;
        float x = std::strtof(v->c_str(), &end);
        if (v->empty() || *end) note(n.name + "@" + attr + "=\"" + *v + "\" (not a number)");
        return x;
    }

    int32_t integer(const XmlNode& n, const char* attr) {
        auto v = n.attr_value(attr);
        if (!v) { note(n.name + " has no " + attr); return 0; }
        char* end = nullptr;
        long x = std::strtol(v->c_str(), &end, 10);
        if (v->empty() || *end) note(n.name + "@" + attr + "=\"" + *v + "\" (not a number)");
        return static_cast<int32_t>(x);
    }

    std::string text_attr(const XmlNode& n, const char* attr) {
        auto v = n.attr_value(attr);
        if (!v) note(n.name + " has no " + attr);
        return v.value_or("");
    }

    const XmlNode* one(const XmlNode& n, const char* child) {
        auto all = n.elements(child);
        if (all.size() != 1) note(n.name + " has " + std::to_string(all.size()) + " " + child);
        return all.empty() ? nullptr : all.front();
    }

    std::array<float, 3> vec3(const XmlNode& n, const char* child) {
        std::array<float, 3> out{};
        const XmlNode* c = one(n, child);
        if (!c) return out;
        check(*c, {}, {}, true);
        const std::string t = c->text();
        const char* p = t.c_str();
        for (int i = 0; i < 3; ++i) {
            char* end = nullptr;
            out[i] = std::strtof(p, &end);
            const char want = i < 2 ? ',' : '\0';
            if (end == p || *end != want) { note(std::string(child) + " \"" + t + "\" (not three numbers)"); break; }
            p = end + 1;
        }
        return out;
    }

    EvcDrawDistance distance(const XmlNode& n, const char* child) {
        EvcDrawDistance d;
        const XmlNode* c = one(n, child);
        if (!c) return d;
        check(*c, {"fogFar", "fogNear", "postFogFade", "postFogSolid"}, {});
        d.fog_far = number(*c, "fogFar");
        d.fog_near = number(*c, "fogNear");
        d.post_fog_fade = number(*c, "postFogFade");
        d.post_fog_solid = number(*c, "postFogSolid");
        return d;
    }
};

} // namespace

EvcFile evc_parse(std::span<const uint8_t> data) {
    XmlDocument doc;
    try {
        doc = xml_parse(data);
    } catch (const XmlError& e) {
        throw EvcError(std::string("EVC: ") + e.what());
    }
    const XmlNode* root = doc.root();
    if (!root || root->name != "envData") throw EvcError("EVC: missing root <envData> element");

    EvcFile f;
    Reader r{f.unmodeled};
    const std::string_view bytes(reinterpret_cast<const char*>(data.data()), data.size());
    const size_t nl = bytes.find('\n');
    f.newline = nl != bytes.npos && (nl == 0 || bytes[nl - 1] != '\r') ? "\n" : "\r\n";

    r.check(*root, {}, {"bindings", "configuration"});
    if (const XmlNode* b = r.one(*root, "bindings")) {
        r.check(*b, {}, {"binding"});
        for (const XmlNode* n : b->elements("binding")) {
            r.check(*n, {"sceneID", "configuration"}, {});
            f.bindings.push_back({r.integer(*n, "sceneID"), r.text_attr(*n, "configuration")});
        }
    }
    for (const XmlNode* n : root->elements("configuration")) {
        r.check(*n, {"name"}, {"ambientLightColor", "directionalLightColor", "fogColor", "maxDrawDistance",
                               "minDrawDistance", "position", "skydomeFilename", "specularLightColor",
                               "upperHemiColor", "cullSettings"});
        EvcConfiguration c;
        c.name = r.text_attr(*n, "name");
        c.ambient_light_color = r.vec3(*n, "ambientLightColor");
        c.directional_light_color = r.vec3(*n, "directionalLightColor");
        c.fog_color = r.vec3(*n, "fogColor");
        c.max_draw_distance = r.distance(*n, "maxDrawDistance");
        c.min_draw_distance = r.distance(*n, "minDrawDistance");
        c.position = r.vec3(*n, "position");
        if (const XmlNode* s = r.one(*n, "skydomeFilename")) {
            r.check(*s, {}, {}, true);
            c.skydome_filename = s->text();
        }
        c.specular_light_color = r.vec3(*n, "specularLightColor");
        c.upper_hemi_color = r.vec3(*n, "upperHemiColor");
        if (const XmlNode* s = r.one(*n, "cullSettings")) {
            r.check(*s, {}, {"cullData"});
            for (const XmlNode* d : s->elements("cullData")) {
                r.check(*d, {"cullGroupID", "cullMax", "cullMin"}, {});
                c.cull_settings.push_back({r.integer(*d, "cullGroupID"), r.number(*d, "cullMax"),
                                           r.number(*d, "cullMin")});
            }
        }
        f.configurations.push_back(std::move(c));
    }
    return f;
}

} // namespace lu::assets
