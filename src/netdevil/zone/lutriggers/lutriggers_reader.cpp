#include "netdevil/zone/lutriggers/lutriggers_reader.h"

#include "common/xml/xml_doc.h"

#include <cstdlib>
#include <initializer_list>

namespace lu::assets {

namespace {

// Lists attributes outside `known` and child content other than `child` elements.
void check_node(const XmlNode& n, const std::string& path,
                std::initializer_list<std::string_view> known, std::string_view child,
                std::vector<std::string>& out) {
    for (const auto& a : n.attrs) {
        bool ok = false;
        for (auto k : known) ok |= a.name == k;
        if (!ok) out.push_back(path + "@" + a.name);
    }
    for (const auto& c : n.children) {
        if (c.is_element()) {
            if (child.empty() || c.name != child) out.push_back(path + "/" + c.name);
        } else if (c.kind != XmlNode::Kind::Text ||
                   c.raw.find_first_not_of(" \t\r\n") != std::string::npos) {
            out.push_back(path + (c.kind == XmlNode::Kind::Comment ? " comment" : " text"));
        }
    }
}

uint32_t read_u32(const XmlNode& n, std::string_view name, const std::string& path,
                  std::vector<std::string>& out) {
    auto v = n.attr_value(name);
    if (!v) return 0;
    char* end = nullptr;
    unsigned long long x = std::strtoull(v->c_str(), &end, 10);
    if (v->empty() || *end != '\0' || x > 0xFFFFFFFFull || (*v)[0] == '-') {
        out.push_back(path + "@" + std::string(name) + "=\"" + *v + "\" (not a u32)");
        return 0;
    }
    return uint32_t(x);
}

} // namespace

LuTriggersFile lutriggers_parse(std::span<const uint8_t> data) {
    XmlDocument doc;
    try {
        doc = xml_parse(data);
    } catch (const XmlError& e) {
        throw LuTriggersError(std::string("LuTriggers: ") + e.what());
    }
    const XmlNode* root = doc.root();
    if (!root || root->name != "triggers") {
        throw LuTriggersError("LuTriggers: missing root <triggers> element");
    }

    LuTriggersFile file;
    auto& un = file.unmodeled;
    check_node(*root, "triggers", {"nextID"}, "trigger", un);
    file.next_id = read_u32(*root, "nextID", "triggers", un);
    for (const XmlNode* tn : root->elements("trigger")) {
        const std::string tp = "triggers/trigger";
        check_node(*tn, tp, {"id", "enabled"}, "event", un);
        LuTrigger trigger;
        trigger.id = read_u32(*tn, "id", tp, un);
        trigger.enabled = read_u32(*tn, "enabled", tp, un) != 0;
        if (auto v = tn->attr_value("enabled"); v && *v != "0" && *v != "1")
            un.push_back(tp + "@enabled=\"" + *v + "\" (written back as 0/1)");
        for (const XmlNode* en : tn->elements("event")) {
            const std::string ep = tp + "/event";
            check_node(*en, ep, {"id"}, "command", un);
            LuTriggerEvent event;
            event.id = en->attr_value("id").value_or("");
            for (const XmlNode* cn : en->elements("command")) {
                check_node(*cn, ep + "/command", {"id", "target", "targetName", "args"}, {}, un);
                LuTriggerCommand cmd;
                cmd.id = cn->attr_value("id").value_or("");
                cmd.target = cn->attr_value("target").value_or("");
                if (auto v = cn->attr_value("targetName")) {
                    cmd.has_target_name = true;
                    cmd.target_name = *v;
                }
                if (auto v = cn->attr_value("args")) {
                    cmd.args = *v;
                } else {
                    cmd.has_args = false;
                }
                event.commands.push_back(std::move(cmd));
            }
            trigger.events.push_back(std::move(event));
        }
        file.triggers.push_back(std::move(trigger));
    }
    for (const auto& n : doc.nodes)
        if (n.kind == XmlNode::Kind::Doctype) un.push_back("top-level DOCTYPE");
    return file;
}

} // namespace lu::assets
