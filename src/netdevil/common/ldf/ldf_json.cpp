#include "netdevil/common/ldf/ldf_json.h"
#include "netdevil/common/ldf/ldf_reader.h"

#include <stdexcept>
#include <string>

using json = nlohmann::json;

namespace lu::assets {

static const char* ldf_type_name(LdfType t) {
    switch (t) {
    case LdfType::WString: return "WString";
    case LdfType::S32:     return "S32";
    case LdfType::Float:   return "Float";
    case LdfType::Double:  return "Double";
    case LdfType::U32:     return "U32";
    case LdfType::Bool:    return "Bool";
    case LdfType::U64:     return "U64";
    case LdfType::ObjId:   return "ObjId";
    case LdfType::Utf8:    return "Utf8";
    case LdfType::Unknown: return "Unknown";
    }
    return "Unknown";
}

void to_json(json& j, const LdfEntry& e) {
    j = json{
        {"key", e.key},
        {"type", static_cast<uint8_t>(e.type)},
        {"type_name", ldf_type_name(e.type)},
        {"raw_value", e.raw_value},
        {"type_id", e.type_id},
    };
}

void from_json(const json& j, LdfEntry& e) {
    j.at("key").get_to(e.key);
    e.type = static_cast<LdfType>(j.value("type", uint8_t(255)));
    e.raw_value = j.value("raw_value", "");
    e.type_id = j.value("type_id", e.type == LdfType::Unknown ? 255 : static_cast<int32_t>(e.type));
    // The two say the same unless FDB-style text had an unknown type; an edit to one of them
    // must not be dropped.
    if (e.type != LdfType::Unknown && e.type_id != static_cast<int32_t>(e.type))
        throw std::invalid_argument("LDF JSON: \"type\" and \"type_id\" of \"" + e.key + "\" disagree. Change both.");
    // The value raw_value stands for. A ',' or '\n' in it would end the entry when the text is
    // read again, so the .lvl writer refuses those.
    e.value = e.type_id == -1 ? LdfValue(std::string()) : ldf_parse_value(e.type, e.raw_value);
}

json ldf_config_to_json(const LdfConfig& config) {
    json arr = json::array();
    for (auto& [key, val] : config) {
        auto colon = val.find(':');
        if (colon != std::string::npos) {
            const std::string before = val.substr(0, colon);
            int type_id = std::atoi(before.c_str());
            std::string raw = val.substr(colon + 1);
            // Only a plain type number comes back the same way; keep any other text whole.
            if (type_id == 255 || std::to_string(type_id) != before) {
                type_id = 255;
                raw = val;
            }
            arr.push_back(json{
                {"key", key},
                {"type", type_id},
                {"type_name", ldf_type_name(static_cast<LdfType>(type_id))},
                {"raw_value", raw},
            });
        } else {
            arr.push_back(json{
                {"key", key},
                {"type", 255},
                {"type_name", "Unknown"},
                {"raw_value", val},
            });
        }
    }
    return arr;
}

LdfConfig ldf_config_from_json(const json& j) {
    LdfConfig config;
    for (auto& item : j) {
        std::string key = item.at("key").get<std::string>();
        if (item.contains("type") && item.contains("raw_value")) {
            int type_id = item.at("type").get<int>();
            std::string raw = item.at("raw_value").get<std::string>();
            if (type_id == 255) {
                config.emplace_back(std::move(key), std::move(raw));
            } else {
                config.emplace_back(std::move(key),
                                    std::to_string(type_id) + ":" + raw);
            }
        } else {
            config.emplace_back(std::move(key),
                                item.at("value").get<std::string>());
        }
    }
    return config;
}

} // namespace lu::assets
