#include "netdevil/common/ldf/ldf_writer.h"
#include "netdevil/common/ldf/ldf_reader.h"

#include <cstring>
#include <stdexcept>
#include <variant>

#include <string>

namespace lu::assets {

namespace {

// Same typed value, comparing floating point by bit pattern (so NaN equals itself and
// -0 differs from 0: either would change the text).
bool same_value(const LdfValue& a, const LdfValue& b) {
    if (a.index() != b.index()) return false;
    if (auto* fa = std::get_if<float>(&a)) {
        float fb = std::get<float>(b);
        return std::memcmp(fa, &fb, sizeof fb) == 0;
    }
    if (auto* da = std::get_if<double>(&a)) {
        double db = std::get<double>(b);
        return std::memcmp(da, &db, sizeof db) == 0;
    }
    return a == b;
}

} // anonymous namespace

std::string ldf_value_text(const LdfEntry& e) {
    if (e.type_id == -1 || same_value(ldf_parse_value(e.type, e.raw_value), e.value)) return e.raw_value;
    throw std::invalid_argument("LDF: entry '" + e.key + "' has raw_value \"" + e.raw_value +
                                "\" but a different value; set both (value = ldf_parse_value(type, raw_value))");
}

std::string ldf_write_text(const std::vector<LdfEntry>& entries) {
    std::string text;
    for (auto& e : entries) {
        // Every reader ends an entry at a line break. A comma is fine for ldf_parse (boot.cfg),
        // but not for the client's reader of .lvl configs; the .lvl writer checks that.
        if (e.key.find_first_of("\n=") != std::string::npos || e.raw_value.find('\n') != std::string::npos)
            throw std::invalid_argument("LDF: entry '" + e.key + "' has a line break, which would end it early");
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
        text += ldf_value_text(e);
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
