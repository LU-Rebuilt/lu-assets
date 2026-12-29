#include "fmod/fev/fev_game_check.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

namespace lu::assets {

namespace {

template <class F> void each_event(const std::vector<FevEventGroup>& groups, const std::string& above, const F& f) {
    for (const auto& g : groups) {
        const std::string path = above + g.name + "/";
        each_event(g.subgroups, path, f);
        for (const auto& e : g.events) f(e, path + e.name);
    }
}

std::array<uint8_t, 16> guid_of(const FevEvent& e) {
    std::array<uint8_t, 16> g;
    std::copy(std::begin(e.guid), std::end(e.guid), g.begin());
    return g;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

} // namespace

std::string fev_guid_text(std::span<const uint8_t, 16> g) {
    char text[39];
    std::snprintf(text, sizeof text, "{%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x}", g[3], g[2], g[1], g[0], g[5], g[4],
                  g[7], g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return text;
}

std::vector<FevEventId> fev_event_ids(const FevFile& fev) {
    std::vector<FevEventId> all;
    each_event(fev.event_groups, {}, [&](const FevEvent& e, const std::string& path) { all.push_back({guid_of(e), path}); });
    return all;
}

std::vector<FevGameProblem> fev_game_check(const FevFile& fev, std::span<const FevLoadedBeside> others) {
    std::vector<FevGameProblem> found;
    std::map<std::array<uint8_t, 16>, std::string> here;
    std::map<std::array<uint8_t, 16>, std::pair<const FevLoadedBeside*, const FevEventId*>> beside;
    for (const auto& o : others)
        for (const auto& e : o.events) beside.try_emplace(e.guid, &o, &e);
    std::set<std::string> paths;
    each_event(fev.event_groups, {}, [&](const FevEvent& e, const std::string& path) {
        if (e.category.empty() || e.category == fev.root_category.name) found.push_back({FevGameProblem::IN_MASTER, path, {}, {}});
        const auto guid = guid_of(e);
        if (const auto [at, first] = here.try_emplace(guid, path); !first) found.push_back({FevGameProblem::SAME_GUID, path, at->second, {}});
        if (const auto at = beside.find(guid); at != beside.end())
            found.push_back({FevGameProblem::GUID_IN_FILE, path, at->second.second->path, at->second.first->file});
        if (!paths.insert(path).second) found.push_back({FevGameProblem::SAME_PATH, path, {}, {}});
        for (const auto& p : e.user_properties)
            if ((p.name == "NDAudioMixerProgram" && p.type != FevUserPropertyType::STRING) ||
                (p.name == "NDAudioMixerProgramAOE" && p.type != FevUserPropertyType::FLOAT))
                found.push_back({FevGameProblem::PROPERTY_TYPE, path, p.name, {}});
    });
    return found;
}

bool fev_other_language(const std::filesystem::path& a, const std::filesystem::path& b) {
    const auto folder = [](const std::filesystem::path& p) { return p.parent_path(); };
    return lower(a.filename().string()) == "vo.fev" && lower(b.filename().string()) == "vo.fev" && folder(a) != folder(b) &&
           folder(folder(a)) == folder(folder(b));
}

} // namespace lu::assets
