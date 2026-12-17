#include "netdevil/zone/aud/aud_reader.h"

#include "common/xml/xml_doc.h"

#include <cstdlib>

namespace lu::assets {

AudFile aud_parse(std::span<const uint8_t> data) {
    XmlDocument doc;
    try {
        doc = xml_parse(data);
    } catch (const XmlError& e) {
        throw AudError(std::string("AUD: ") + e.what());
    }
    const XmlNode* root = doc.root();
    if (!root || root->name != "SceneAudioAttributes") {
        throw AudError("AUD: missing root <SceneAudioAttributes> element");
    }

    AudFile aud;
    auto str = [&](const char* name) { return root->attr_value(name).value_or(""); };
    auto flt = [&](const char* name, float def) {
        auto v = root->attr_value(name);
        if (!v) return def;
        char* end = nullptr;
        float x = std::strtof(v->c_str(), &end);
        if (v->empty() || *end != '\0') {
            aud.unmodeled.push_back(std::string("@") + name + "=\"" + *v + "\" (not a number)");
            return def;
        }
        return x;
    };
    aud.music_cue = str("musicCue");
    aud.music_param_name = str("musicParamName");
    aud.guid_2d = str("guid2D");
    aud.guid_3d = str("guid3D");
    aud.group_name = str("groupName");
    aud.program_name = str("programName");
    aud.music_param_value = flt("musicParamValue", 0.0f);
    aud.boredom_time = flt("boredomTime", -1.0f);

    static const char* known[] = {"musicCue", "musicParamName", "guid2D", "guid3D",
                                  "groupName", "programName", "musicParamValue", "boredomTime"};
    for (const auto& a : root->attrs) {
        bool ok = false;
        for (const char* k : known) ok |= a.name == k;
        if (!ok) aud.unmodeled.push_back("SceneAudioAttributes@" + a.name);
    }
    for (const auto& c : root->children)
        if (c.is_element() || c.raw.find_first_not_of(" \t\r\n") != std::string::npos)
            aud.unmodeled.push_back("SceneAudioAttributes/" + (c.is_element() ? c.name : std::string("text")));
    return aud;
}

} // namespace lu::assets
