#include "netdevil/zone/hfv/hfv_reader.h"

#include "common/xml/xml_doc.h"

#include <cstdlib>

namespace lu::assets {

HfvFile hfv_parse(std::span<const uint8_t> data) {
    XmlDocument doc;
    try {
        doc = xml_parse(data);
    } catch (const XmlError& e) {
        throw HfvError(std::string("HFV: ") + e.what());
    }
    const XmlNode* root = doc.root();
    if (!root || root->name != "vignette") throw HfvError("HFV: missing root <vignette> element");

    HfvFile f;
    f.name = root->attr_value("name").value_or("");
    for (const auto& a : root->attrs)
        if (a.name != "name") f.unmodeled.push_back("vignette@" + a.name);
    for (const auto& n : root->children) {
        if (!n.is_element()) {
            if (n.raw.find_first_not_of(" \t\r\n") != std::string::npos) f.unmodeled.push_back("vignette/text");
            continue;
        }
        if (n.name != "object") { f.unmodeled.push_back("vignette/" + n.name); continue; }
        if (!n.children.empty()) f.unmodeled.push_back("object has content");
        HfvObject o;
        auto number = [&](const std::string& name, const std::string& v) {
            char* end = nullptr;
            const float x = std::strtof(v.c_str(), &end);
            if (v.empty() || *end) f.unmodeled.push_back("object@" + name + "=\"" + v + "\" (not a number)");
            return x;
        };
        for (const auto& a : n.attrs) {
            const std::string v = a.value();
            if (a.name == "template") {
                char* end = nullptr;
                o.lot = static_cast<int32_t>(std::strtol(v.c_str(), &end, 10));
                if (v.empty() || *end) f.unmodeled.push_back("object@template=\"" + v + "\" (not a number)");
            } else if (a.name == "type") o.type = v;
            else if (a.name == "x") o.position[0] = number(a.name, v);
            else if (a.name == "y") o.position[1] = number(a.name, v);
            else if (a.name == "z") o.position[2] = number(a.name, v);
            else if (a.name == "rw") {
                o.rotation[0] = number(a.name, v);
                const size_t dot = v.find('.');
                o.rotation_decimals = dot == std::string::npos ? 0 : static_cast<int>(v.size() - dot - 1);
            } else if (a.name == "rx") o.rotation[1] = number(a.name, v);
            else if (a.name == "ry") o.rotation[2] = number(a.name, v);
            else if (a.name == "rz") o.rotation[3] = number(a.name, v);
            else if (a.name == "scale") o.scale = number(a.name, v);
            else if (a.name == "configData") o.config = v;
            else f.unmodeled.push_back("object@" + a.name);
        }
        f.objects.push_back(std::move(o));
    }
    return f;
}

} // namespace lu::assets
