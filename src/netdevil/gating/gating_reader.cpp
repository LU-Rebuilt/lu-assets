#include "netdevil/gating/gating_reader.h"

#include "common/xml/xml_doc.h"

namespace lu::assets {

GatingFile gating_parse(std::span<const uint8_t> data) {
    XmlDocument doc;
    try {
        doc = xml_parse(data);
    } catch (const XmlError& e) {
        throw GatingError(std::string("RGV: ") + e.what());
    }
    const XmlNode* root = doc.root();
    if (!root || root->name != "GatingOptions") throw GatingError("RGV: missing root <GatingOptions> element");
    GatingFile f;
    for (const XmlNode* g : root->elements()) {
        GatingGroup group{g->name, g->attr_value("id").value_or(""), {}, {}};
        for (const auto& a : g->attrs)
            if (a.name != "id") f.unmodeled.push_back(g->name + "@" + a.name);
        for (const XmlNode* t : g->elements()) {
            if (group.tag_name.empty()) group.tag_name = t->name;
            if (t->name != group.tag_name || !t->attr("type") || t->attrs.size() != 1 || !t->elements().empty())
                f.unmodeled.push_back(g->name + "/" + t->name);
            else
                group.values.push_back(*t->attr_value("type"));
        }
        f.groups.push_back(std::move(group));
    }
    return f;
}

} // namespace lu::assets
