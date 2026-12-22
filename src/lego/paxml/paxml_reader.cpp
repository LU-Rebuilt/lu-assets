#include "lego/paxml/paxml_reader.h"

#include "common/xml/xml_doc.h"

#include <algorithm>
#include <cstdlib>
#include <initializer_list>
#include <string_view>

namespace lu::assets {

PaxmlFile paxml_parse(std::span<const uint8_t> data) {
    XmlDocument doc;
    try {
        doc = xml_parse(data);
    } catch (const XmlError& e) {
        throw PaxmlError(std::string("PAXML: ") + e.what());
    }
    const XmlNode* root = doc.root();
    if (!root || root->name != "PAXML") throw PaxmlError("PAXML: missing root <PAXML> element");

    PaxmlFile f;
    auto check = [&](const XmlNode& n, std::initializer_list<std::string_view> attrs) {
        for (const auto& a : n.attrs)
            if (std::find(attrs.begin(), attrs.end(), a.name) == attrs.end())
                f.unmodeled.push_back(n.name + "@" + a.name);
    };
    auto number = [&](const XmlNode& n, const char* attr) {
        const std::string v = n.attr_value(attr).value_or("");
        char* end = nullptr;
        const long x = std::strtol(v.c_str(), &end, 10);
        if (v.empty() || *end) f.unmodeled.push_back(n.name + "@" + attr + "=\"" + v + "\" (not a number)");
        return static_cast<int32_t>(x);
    };
    check(*root, {"versionMajor", "versionMinor"});
    f.version_major = number(*root, "versionMajor");
    f.version_minor = number(*root, "versionMinor");
    for (const XmlNode* bag : root->elements()) {
        if (bag->name != "Bag") { f.unmodeled.push_back("PAXML/" + bag->name); continue; }
        check(*bag, {});
        auto& bricks = f.bags.emplace_back();
        for (const XmlNode* n : bag->elements()) {
            if (n->name != "Brick") { f.unmodeled.push_back("Bag/" + n->name); continue; }
            check(*n, {"designID", "materialID", "quantity"});
            PaxmlBrick b;
            b.design_id = number(*n, "designID");
            b.material_id = number(*n, "materialID");
            b.quantity = number(*n, "quantity");
            for (const XmlNode* s : n->elements()) {
                if (s->name == "SubMaterial") {
                    check(*s, {"surfaceID", "materialID"});
                    b.sub_materials.push_back({number(*s, "surfaceID"), number(*s, "materialID")});
                } else if (s->name == "Decoration") {
                    check(*s, {"surfaceID", "decorationID"});
                    b.decorations.push_back({number(*s, "surfaceID"), number(*s, "decorationID")});
                } else {
                    f.unmodeled.push_back("Brick/" + s->name);
                }
            }
            bricks.push_back(std::move(b));
        }
    }
    return f;
}

} // namespace lu::assets
