#include "netdevil/common/ldf/ldf_writer.h"

#include <string>

namespace lu::assets {

std::string ldf_write_text(const std::vector<LdfEntry>& entries) {
    std::string text;
    for (auto& e : entries) {
        text += e.key;
        text += '=';
        if (e.type != LdfType::Unknown) {
            text += std::to_string(static_cast<int>(e.type));
        } else if (e.type_id == -1) {
            // No ':' in the source entry: the client reads such an entry as "no type,
            // empty value", which "key=" reproduces.
            text += '\n';
            continue;
        } else {
            text += std::to_string(e.type_id);
        }
        text += ':';
        text += e.raw_value;
        text += '\n';
    }
    return text;
}

void ldf_write_binary(BinaryWriter& w, const LdfConfig& config) {
    w.write_u32(static_cast<uint32_t>(config.size()));
    for (auto& [key, val] : config) {
        w.write_wstr8_utf8(key);
        w.write_wstr8_utf8(val);
    }
}

} // namespace lu::assets
