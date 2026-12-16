#include "forkparticle/effect/effect_reader.h"
#include "forkparticle/effect/effect_client.h"

#include <sstream>
#include <string>
#include <algorithm>
#include <cctype>
#include <iterator>

namespace lu::assets {

namespace {

// Trim trailing whitespace from a name.
std::string trim_for_parse(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

} // namespace

EffectFile effect_parse(const std::string& text) {
    EffectFile ef;
    ef.line_ending = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    ef.trailing_newline = !text.empty() &&
        (text.back() == '\n' || text.back() == '\r');

    EffectEmitter* current = nullptr;
    bool client_stopped = false;  // a short TRANSFORM line ends the client's parse

    // Split on '\n' only, then drop a trailing '\r' from the piece (CRLF files) — the
    // stored raw_lines/prefix_lines entry must NOT carry its own terminator, since
    // effect_write() re-adds exactly one file-wide line_ending between entries. The
    // final element after the last '\n' is the (usually empty) tail after the file's
    // closing line terminator, skipped via last_iteration so it doesn't turn into a
    // phantom trailing blank line.
    //
    // The typed fields follow the client (effect_client.h): a line containing
    // "EMITTERNAME" anywhere starts a new emitter, and every other line is applied
    // with the client's key order and value offsets. The client sees the '\r', so
    // the line is applied with it.
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        bool last_iteration = (nl == std::string::npos);
        std::string client_line = last_iteration ? text.substr(pos) : text.substr(pos, nl - pos);
        std::string line = client_line;
        if (!line.empty() && line.back() == '\r') line.pop_back();

        if (!last_iteration || !line.empty()) {
            if (effect_line_key(client_line) == 0) {
                ef.emitters.push_back({});
                current = &ef.emitters.back();
                // The client defaults, which differ from a new emitter's only in
                // the all-zero TRANSFORM.
                std::fill(std::begin(current->transform), std::end(current->transform), 0.0f);
                current->key = effect_client_key(client_line);
                current->loaded = line.size() >= 13 &&
                    std::equal(line.begin(), line.begin() + 13, "EMITTERNAME: ",
                               [](char a, char b) { return std::toupper(static_cast<unsigned char>(a)) == b; });
                size_t at = line.find("EMITTERNAME") + 11;
                while (at < line.size() && (line[at] == ':' || line[at] == ' ')) ++at;
                current->name = trim_for_parse(line.substr(at));
            } else if (current && !client_stopped) {
                if (!effect_apply_line(*current, client_line)) client_stopped = true;
            }

            // Preserve every line verbatim (blank lines included), attached to
            // whichever emitter is currently open, or to the file-level prefix if
            // none has started yet.
            if (current) current->raw_lines.push_back(line);
            else ef.prefix_lines.push_back(line);
        }

        if (last_iteration) break;
        pos = nl + 1;
    }

    for (auto& em : ef.emitters) {
        auto& snap = em.parse_snapshot;
        for (int i = 0; i < 16; ++i) snap.transform[i] = em.transform[i];
        snap.facing = em.facing; snap.prio = em.prio;
        snap.rot = em.rot; snap.trail = em.trail; snap.ds = em.ds; snap.se = em.se;
        snap.mt = em.mt; snap.loop = em.loop; snap.rsx = em.rsx;
        snap.time = em.time; snap.dist = em.dist; snap.dmin = em.dmin; snap.cr = em.cr;
        snap.has_cr = em.has_cr;
        snap.prio_list = em.prio_list;
    }

    return ef;
}

} // namespace lu::assets
