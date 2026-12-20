#include "forkparticle/effect/effect_client.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <optional>
#ifdef __APPLE__
#include <locale>
#include <sstream>
#endif

namespace lu::assets {

namespace {

// The keys sub_010c8610 tests, in its order (strings at 0x0156082c..0x01560888,
// TRANSFORM at 0x0155330c), and how far past the line start it reads the value.
struct Key { const char* text; size_t skip; };
constexpr Key kKeys[] = {
    {"EMITTERNAME", 12}, {"TRANSFORM", 10}, {"FACING", 6}, {"ROT", 3}, {"TRAIL", 5},
    {"TIME", 4}, {"SE", 2}, {"DS", 2}, {"DIST", 4}, {"DMIN", 4}, {"MT", 2}, {"CR", 2},
    {"PRIO:", 5}, {"LOOP", 4}, {"RSX", 3},
};
enum KeyIndex { K_EMITTERNAME, K_TRANSFORM, K_FACING, K_ROT, K_TRAIL, K_TIME, K_SE, K_DS,
                K_DIST, K_DMIN, K_MT, K_CR, K_PRIO, K_LOOP, K_RSX };

bool c_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

// strtok_s over [pos, end) of one line: skip leading delimiters, return the
// token, leave pos after it.
std::optional<std::string> next_token(const std::string& s, size_t& pos, const char* delims) {
    while (pos < s.size() && std::strchr(delims, s[pos])) ++pos;
    if (pos >= s.size()) return std::nullopt;
    size_t start = pos;
    while (pos < s.size() && !std::strchr(delims, s[pos])) ++pos;
    std::string tok = s.substr(start, pos - start);
    if (pos < s.size()) ++pos;
    return tok;
}

// MSVC atoi/atol: whitespace, sign, decimal digits; wraps on overflow.
int32_t c_atoi(const std::string& s, size_t pos = 0) {
    while (pos < s.size() && c_space(s[pos])) ++pos;
    bool neg = false;
    if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) neg = s[pos++] == '-';
    uint32_t v = 0;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') v = v * 10 + uint32_t(s[pos++] - '0');
    return static_cast<int32_t>(neg ? 0u - v : v);
}

// atof, decimal forms only, narrowed to float as the client stores it.
float c_atof(const std::string& s) {
    size_t pos = 0;
    while (pos < s.size() && c_space(s[pos])) ++pos;
    bool neg = false;
    if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) neg = s[pos++] == '-';
    double v = 0.0;
    const char* b = s.data() + pos;
    const char* e = s.data() + s.size();
    // from_chars would also take "inf"/"nan", which the CRT's atof does not.
    // Apple libc++ lacks the floating-point overload on supported SDKs.
#ifdef __APPLE__
    if (b < e && (std::isdigit(static_cast<unsigned char>(*b)) || *b == '.')) {
        std::istringstream input{s.substr(pos)};
        input.imbue(std::locale::classic());
        if (!(input >> v)) v = 0.0;
    }
#else
    if (b < e && (std::isdigit(static_cast<unsigned char>(*b)) || *b == '.'))
        std::from_chars(b, e, v, std::chars_format::general);
#endif
    return static_cast<float>(neg ? -v : v);
}

uint8_t cap10(int32_t v) {
    uint32_t u = static_cast<uint32_t>(v);
    return static_cast<uint8_t>(u > 10 ? 10 : u);
}

void set_bit(uint8_t& flags, uint8_t bit, int32_t v) {
    flags = static_cast<uint8_t>((flags & ~bit) | (v > 0 ? bit : 0));
}

// The PRIO value list: strtok "," from line+5. "zone:value" entries and plain
// values, in order.
std::vector<EffectPrioEntry> prio_entries(const std::string& line) {
    std::vector<EffectPrioEntry> out;
    size_t pos = std::min<size_t>(5, line.size());
    while (auto tok = next_token(line, pos, ",")) {
        EffectPrioEntry e;
        auto colon = tok->find(':');
        if (colon != std::string::npos) {
            e.has_zone = true;
            e.zone = c_atoi(tok->substr(0, colon));
            e.value = c_atoi(*tok, colon + 1);
        } else {
            e.value = c_atoi(*tok);
        }
        out.push_back(e);
    }
    return out;
}

// The client's PRIO for a zone: plain entries set it; the first entry whose
// zone matches sets it and ends the list.
std::optional<int32_t> prio_for_zone(const std::vector<EffectPrioEntry>& entries, int32_t zone,
                                     bool match_zones) {
    std::optional<int32_t> v;
    for (const auto& e : entries) {
        if (!e.has_zone) { v = e.value; continue; }
        if (match_zones && e.zone == zone) { v = e.value; break; }
    }
    return v;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

int effect_line_key(const std::string& line) {
    for (int i = 0; i < int(std::size(kKeys)); ++i)
        if (line.find(kKeys[i].text) != std::string::npos) return i;
    return -1;
}

std::string effect_client_key(const std::string& line) {
    std::string out;
    for (size_t i = std::min<size_t>(12, line.size()); i < line.size(); ++i)
        if (!c_space(line[i])) out += line[i];
    return lower(out);
}

bool effect_apply_line(EffectEmitter& em, const std::string& line) {
    int k = effect_line_key(line);
    if (k <= K_EMITTERNAME) return true;
    size_t pos = kKeys[k].skip;
    const char* d = " :,\t\n";
    if (k == K_TRANSFORM) {
        for (int i = 0; i < 16; ++i) {
            auto tok = next_token(line, pos, d);
            if (!tok) return false;
            em.transform[i] = c_atof(*tok);
        }
        return true;
    }
    if (k == K_PRIO) {
        em.prio_list = prio_entries(line);
        bool zoned = std::any_of(em.prio_list.begin(), em.prio_list.end(),
                                 [](const EffectPrioEntry& e) { return e.has_zone; });
        if (!zoned) em.prio_list.clear();
        if (auto v = prio_for_zone(prio_entries(line), 0, false)) em.prio = *v;
        return true;
    }
    auto tok = next_token(line, pos, d);
    if (!tok) return true;
    switch (k) {
        case K_FACING: em.facing = c_atoi(*tok); break;
        case K_ROT: em.rot = c_atoi(*tok); break;
        case K_TRAIL: em.trail = c_atoi(*tok); break;
        case K_TIME: em.time = c_atof(*tok); break;
        case K_SE: em.se = c_atoi(*tok); break;
        case K_DS: em.ds = c_atoi(*tok); break;
        case K_DIST: em.dist = c_atof(*tok); break;
        case K_DMIN: em.dmin = c_atof(*tok); break;
        case K_MT: em.mt = c_atoi(*tok); break;
        case K_CR: em.cr = c_atof(*tok); em.has_cr = true; break;
        case K_LOOP: em.loop = c_atoi(*tok); break;
        case K_RSX: em.rsx = c_atoi(*tok); break;
        default: break;
    }
    return true;
}

EffectClientView effect_client_records(const std::string& text, int32_t zone_id) {
    EffectClientView view;

    // The loader (LoadEffectAssets 0x010509c0): lines split at CR/LF, those
    // starting "EMITTERNAME: " (strnicmp) name a .psb.
    {
        size_t pos = 0;
        while (pos <= text.size()) {
            size_t nl = text.find_first_of("\r\n", pos);
            std::string l = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
            if (l.size() >= 13 && lower(l.substr(0, 13)) == "emittername: ")
                view.psb_names.push_back(l.substr(13));
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
    }

    // The parser (sub_010c8610).
    EffectClientRecord* cur = nullptr;
    size_t pos = 0;
    const char* d = " :,\t\n";
    while (auto line = next_token(text, pos, "\n")) {
        const std::string& l = *line;
        int k = effect_line_key(l);
        if (k < 0) continue;
        if (k == K_EMITTERNAME) {
            cur = &view.records.try_emplace(effect_client_key(l)).first->second;
            continue;
        }
        if (!cur) { ++view.lines_before_first_emitter; continue; }
        size_t vp = kKeys[k].skip;
        if (k == K_TRANSFORM) {
            bool ok = true;
            for (int i = 0; i < 16 && ok; ++i) {
                auto tok = next_token(l, vp, d);
                if (tok) cur->transform[i] = c_atof(*tok);
                else ok = false;
            }
            if (!ok) { view.stopped_at_short_transform = true; break; }
            continue;
        }
        if (k == K_PRIO) {
            if (auto v = prio_for_zone(prio_entries(l), zone_id, true)) cur->prio = cap10(*v);
            continue;
        }
        auto tok = next_token(l, vp, d);
        if (!tok) continue;
        switch (k) {
            case K_FACING: cur->facing = c_atoi(*tok); break;
            case K_ROT: set_bit(cur->flags, EffectClientRecord::ROT, c_atoi(*tok)); break;
            case K_TRAIL: set_bit(cur->flags, EffectClientRecord::TRAIL, c_atoi(*tok)); break;
            case K_TIME: cur->time = c_atof(*tok); break;
            case K_SE: set_bit(cur->flags, EffectClientRecord::SE, c_atoi(*tok)); break;
            case K_DS: set_bit(cur->flags, EffectClientRecord::DS, c_atoi(*tok)); break;
            case K_DIST: { float f = c_atof(*tok); cur->dist_sq = float(double(f) * f); break; }
            case K_DMIN: { float f = c_atof(*tok); cur->dmin_sq = float(double(f) * f); break; }
            case K_MT: set_bit(cur->flags, EffectClientRecord::MT, c_atoi(*tok)); break;
            case K_CR: cur->cr = c_atof(*tok); break;
            case K_LOOP: set_bit(cur->flags, EffectClientRecord::LOOP, c_atoi(*tok)); break;
            case K_RSX: set_bit(cur->flags, EffectClientRecord::RSX, c_atoi(*tok)); break;
            default: break;
        }
    }
    return view;
}

EffectClientRecord effect_client_record_for(const EffectClientView& view, const std::string& psb_name) {
    std::string key = lower(psb_name);
    if (key.size() >= 4 && key.compare(key.size() - 4, 4, ".psb") == 0) key.resize(key.size() - 4);
    auto it = view.records.find(key);
    return it == view.records.end() ? EffectClientRecord{} : it->second;
}

} // namespace lu::assets
