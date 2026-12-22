#include "lego/paxml/paxml_writer.h"

namespace lu::assets {

std::vector<uint8_t> paxml_write(const PaxmlFile& f) {
    auto attr = [](const char* name, int32_t v) {
        return std::string(" ") + name + "=\"" + std::to_string(v) + "\"";
    };
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>\r\n<PAXML" +
                      attr("versionMajor", f.version_major) + attr("versionMinor", f.version_minor) + ">\r\n";
    for (const auto& bag : f.bags) {
        out += "\t<Bag>\r\n";
        for (const auto& b : bag) {
            out += "\t\t<Brick" + attr("designID", b.design_id) + attr("materialID", b.material_id) +
                   attr("quantity", b.quantity);
            if (b.sub_materials.empty() && b.decorations.empty()) { out += "/>\r\n"; continue; }
            out += ">\r\n";
            for (const auto& s : b.sub_materials)
                out += "\t\t\t<SubMaterial" + attr("surfaceID", s.surface_id) + attr("materialID", s.material_id) + "/>\r\n";
            for (const auto& d : b.decorations)
                out += "\t\t\t<Decoration" + attr("surfaceID", d.surface_id) + attr("decorationID", d.decoration_id) + "/>\r\n";
            out += "\t\t</Brick>\r\n";
        }
        out += "\t</Bag>\r\n";
    }
    out += "</PAXML>\r\n";
    return {out.begin(), out.end()};
}

} // namespace lu::assets
