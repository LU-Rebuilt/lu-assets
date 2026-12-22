#include "netdevil/gating/gating_writer.h"

#include "common/xml/xml_doc.h"

namespace lu::assets {

std::vector<uint8_t> gating_write(const GatingFile& f) {
    auto q = [](const std::string& v) { return "\"" + xml_encode(v, '"') + "\""; };
    std::string out = "<?xml version=\"1.0\" ?>\r\n\r\n<GatingOptions>\r\n";
    for (const auto& g : f.groups) {
        out += "\t<" + g.name + " id=" + q(g.id) + ">\r\n";
        for (const auto& v : g.values) out += "\t\t<" + g.tag_name + " type=" + q(v) + "/>\r\n";
        out += "\t</" + g.name + ">\r\n\r\n";
    }
    out += "</GatingOptions>\r\n";
    return {out.begin(), out.end()};
}

} // namespace lu::assets
