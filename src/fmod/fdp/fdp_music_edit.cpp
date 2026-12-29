#include "fmod/fdp/fdp_music_edit.h"

#include <algorithm>
#include <limits>
#include <set>

namespace lu::assets {

namespace {

using Items = std::vector<FevMusicDataItem>;

template <typename T>
FevMusicDataChunk chunk(const char* type, T body) {
    FevMusicDataChunk c;
    c.type = type;
    c.body = std::move(body);
    return c;
}

FevMusicDataItem item(FevMusicDataChunk c) {
    FevMusicDataItem i;
    i.chunks.push_back(std::move(c));
    return i;
}

template <typename T>
void add(Items& to, const char* type, T body) {
    to.push_back(item(chunk(type, std::move(body))));
}

uint16_t count(size_t n, const char* what) {
    if (n > std::numeric_limits<uint16_t>::max()) throw FevError(std::string("music data: too many ") + what);
    return static_cast<uint16_t>(n);
}

FevMdEntl entries(const std::vector<std::pair<uint32_t, std::string>>& list, const char* what) {
    FevMdEntl e;
    size_t length = 0;
    for (const auto& [id, name] : list) {
        e.ids.push_back(id);
        e.cue_names.push_back(name);
        length += name.size() + 1;
    }
    count(list.size(), what);
    e.names_length = count(length, "characters in names");
    return e;
}

Items condition(const std::vector<FdpMusicCondition>& list) {
    Items out;
    for (const auto& c : list) {
        if (c.is_parameter) add(out, "cprm", c.cprm);
        else add(out, "cms ", c.cms);
    }
    return out;
}

template <typename T, typename Id>
uint32_t next_id(const std::vector<T>& list, Id id) {
    uint32_t most = 0;
    for (const auto& x : list) most = std::max<uint32_t>(most, id(x));
    if (most == std::numeric_limits<uint32_t>::max()) throw FevError("music data: no id is left");
    return most + 1;
}

uint32_t segment_id(const FdpMusicSegment& s) { return s.sgmd.segment_id; }
uint32_t theme_id(const FdpMusicTheme& t) { return t.thmd.theme_id; }
uint32_t link_id(const FdpMusicLink& l) { return l.lnkd.link_id; }

template <typename List, typename Id>
auto* find(List& list, uint32_t id, Id of) {
    const auto it = std::find_if(list.begin(), list.end(), [&](const auto& x) { return of(x) == id; });
    return it == list.end() ? nullptr : &*it;
}

void drop(std::vector<uint32_t>& list, uint32_t id) { list.erase(std::remove(list.begin(), list.end(), id), list.end()); }

void drop_start(FdpMusicTheme& t, uint32_t segment) {
    auto& ids = t.thmd.start_sequence_ids;
    for (size_t i = ids.size(); i-- > 0;)
        if (ids[i] == segment) {
            ids.erase(ids.begin() + static_cast<std::ptrdiff_t>(i));
            t.start_conditions.erase(t.start_conditions.begin() + static_cast<std::ptrdiff_t>(i));
        }
}

// Links and start segments that ask for something that is gone.
void drop_where(FdpMusic& m, const std::function<bool(const FevMdCms&)>& gone) {
    const auto asks = [&](const std::vector<FdpMusicCondition>& list) {
        return std::any_of(list.begin(), list.end(), [&](const auto& c) { return !c.is_parameter && gone(c.cms); });
    };
    std::vector<uint32_t> links;
    for (const auto& l : m.links)
        if (asks(l.condition)) links.push_back(link_id(l));
    for (uint32_t l : links) fdp_remove_link(m, l);
    for (auto& t : m.themes)
        for (size_t i = t.start_conditions.size(); i-- > 0;)
            if (asks(t.start_conditions[i])) {
                t.start_conditions.erase(t.start_conditions.begin() + static_cast<std::ptrdiff_t>(i));
                t.thmd.start_sequence_ids.erase(t.thmd.start_sequence_ids.begin() + static_cast<std::ptrdiff_t>(i));
            }
}

FdpMusicSegment& need_segment(FdpMusic& m, uint32_t id) {
    auto* s = fdp_segment(m, id);
    if (!s) throw FevError("music data: there is no segment " + std::to_string(id));
    return *s;
}

FdpMusicTheme& need_theme(FdpMusic& m, uint32_t id) {
    auto* t = fdp_theme(m, id);
    if (!t) throw FevError("music data: there is no theme " + std::to_string(id));
    return *t;
}

// The links that leave a segment again from its copy; `to` says where each one leads.
void copy_links(FdpMusic& m, uint32_t from, uint32_t copy, const std::function<uint32_t(uint32_t)>& to) {
    const auto ids = m.links_from[from];  // in the order of priority
    for (uint32_t id : ids) {
        const FdpMusicLink l = *find(m.links, id, link_id);
        const uint32_t made = fdp_add_link(m, copy, to(l.lnkd.end_segment_id));
        auto& n = *fdp_link(m, made);
        n.condition = l.condition;
        n.lnkd.transition_flags = l.lnkd.transition_flags;
    }
}

} // namespace

// ── finding ─────────────────────────────────────────────────────────────────

FdpMusicSegment* fdp_segment(FdpMusic& m, uint32_t id) { return find(m.segments, id, segment_id); }
FdpMusicTheme* fdp_theme(FdpMusic& m, uint32_t id) { return find(m.themes, id, theme_id); }
FdpMusicLink* fdp_link(FdpMusic& m, uint32_t id) { return find(m.links, id, link_id); }
const FdpMusicSegment* fdp_segment(const FdpMusic& m, uint32_t id) { return find(m.segments, id, segment_id); }
const FdpMusicTheme* fdp_theme(const FdpMusic& m, uint32_t id) { return find(m.themes, id, theme_id); }
const FdpMusicLink* fdp_link(const FdpMusic& m, uint32_t id) { return find(m.links, id, link_id); }

uint32_t fdp_link_start(const FdpMusic& m, uint32_t link) {
    for (const auto& [segment, ids] : m.links_from)
        if (std::find(ids.begin(), ids.end(), link) != ids.end()) return segment;
    return 0;
}

const FevMdScnd* fdp_scene(const FdpMusic& m) {
    for (const auto& s : m.scenes)
        if (s.scene_id == FDP_SCENE) return &s;
    return nullptr;
}

uint32_t fdp_cue_theme(const FdpMusic& m, uint32_t cue) {
    if (const auto* s = fdp_scene(m))
        for (const auto& c : s->cue_instances)
            if (c.cue_id == cue) return c.theme_id;
    return 0;
}

// ── writing ─────────────────────────────────────────────────────────────────

FevMusicData fdp_music_data(const FdpMusic& m) {
    FevMusicData data;
    Items comp;
    if (m.present) {
        if (m.has_settings) add(comp, "sett", m.settings);

        Items cues;
        add(cues, "entl", entries(m.cues, "cues"));
        add(comp, "cues", std::move(cues));

        Items parameters;
        add(parameters, "prmh", count(m.parameters.size(), "parameters"));
        std::set<uint32_t> ids;  // in their own order, unlike the names
        for (const auto& [id, name] : m.parameters) ids.insert(id);
        for (uint32_t id : ids) add(parameters, "prmd", id);
        add(parameters, "entl", entries(m.parameters, "parameters"));
        add(comp, "prms", std::move(parameters));

        Items links;
        add(links, "lnkh", count(m.links.size(), "links"));
        for (const auto& l : m.links) {
            Items link;
            add(link, "lnkd", l.lnkd);
            add(link, "cond", condition(l.condition));
            add(links, "lnk ", std::move(link));
        }
        add(links, "lfsh", count(m.links_from.size(), "segments"));
        for (const auto& [segment, ids] : m.links_from) {
            count(ids.size(), "links from a segment");
            add(links, "lfsd", FevMdLfsd{segment, ids});
        }
        add(comp, "lnks", std::move(links));

        Items timelines;
        add(timelines, "tlnh", count(m.timelines.size(), "timelines"));
        for (uint32_t t : m.timelines) add(timelines, "tlnd", FevMdTlnd{t});
        add(comp, "tlns", std::move(timelines));

        Items segments;
        add(segments, "sgmh", count(m.segments.size(), "segments"));
        std::set<std::string> files;
        for (const auto& s : m.segments) {
            Items samples;
            add(samples, "smph", FevMdSmph{s.play_mode, static_cast<uint32_t>(s.samples.size())});
            for (const auto& f : s.samples) add(samples, "smp ", f);
            FevMusicDataChunk c = chunk("sgmd", s.sgmd);
            c.sgmd_nested_items.push_back(item(chunk("smps", std::move(samples))));
            segments.push_back(item(std::move(c)));
            files.insert(s.files.begin(), s.files.end());
        }
        if (m.names_files) {
            FevMdStr names;
            uint32_t end = 0;
            for (const auto& f : files) {
                end += static_cast<uint32_t>(f.size() + 1);
                names.names.push_back(f);
                names.name_end_offsets.push_back(end);
            }
            FevMdSmpm map;
            for (const auto& s : m.segments)
                for (size_t i = 0; i < s.files.size(); ++i)
                    map.entries.push_back({s.sgmd.segment_id, static_cast<uint32_t>(i),
                                           static_cast<uint32_t>(std::distance(files.begin(), files.find(s.files[i])))});
            Items list;
            add(list, "str ", std::move(names));
            add(list, "smpm", std::move(map));
            add(segments, "smpf", std::move(list));
        }
        add(comp, "sgms", std::move(segments));

        Items themes;
        add(themes, "thmh", count(m.themes.size(), "themes"));
        for (const auto& t : m.themes) {
            count(t.thmd.start_sequence_ids.size(), "start segments");
            count(t.thmd.end_sequence_ids.size(), "end segments");
            Items theme;
            add(theme, "thmd", t.thmd);
            for (const auto& c : t.start_conditions) add(theme, "cond", condition(c));
            add(themes, "thm ", std::move(theme));
        }
        add(comp, "thms", std::move(themes));

        Items scenes;
        add(scenes, "scnh", count(m.scenes.size(), "scenes"));
        for (const auto& s : m.scenes) {
            count(s.cue_instances.size(), "cues in a scene");
            add(scenes, "scnd", s);
        }
        add(comp, "scns", std::move(scenes));
    }
    data.items.push_back(item(chunk("comp", std::move(comp))));
    return data;
}

void fdp_tidy_music(FdpMusic& m) {
    const auto by_name = [](const auto& a, const auto& b) { return a.second < b.second; };
    std::stable_sort(m.cues.begin(), m.cues.end(), by_name);
    std::stable_sort(m.parameters.begin(), m.parameters.end(), by_name);
    const auto by = [](auto id) { return [id](const auto& a, const auto& b) { return id(a) < id(b); }; };
    std::stable_sort(m.links.begin(), m.links.end(), by(link_id));
    std::stable_sort(m.segments.begin(), m.segments.end(), by(segment_id));
    std::stable_sort(m.themes.begin(), m.themes.end(), by(theme_id));
    std::sort(m.timelines.begin(), m.timelines.end());
    for (auto& s : m.segments) {
        m.links_from.try_emplace(segment_id(s));
        if (s.samples.empty()) s.sgmd.length_seconds = 0;
    }
}

std::vector<std::string> fdp_music_problems(const FdpMusic& m) {
    std::vector<std::string> out;
    const auto ids = [&](const auto& list, auto id, const std::string& what) {
        std::set<uint32_t> all;
        for (const auto& x : list)
            if (!all.insert(id(x)).second) out.push_back("two " + what + "s have the number " + std::to_string(id(x)));
        return all;
    };
    const auto first = [](const auto& p) { return p.first; };
    const auto cues = ids(m.cues, first, "cue"), parameters = ids(m.parameters, first, "parameter");
    const auto links = ids(m.links, link_id, "link"), segments = ids(m.segments, segment_id, "segment"), themes = ids(m.themes, theme_id, "theme");
    const std::set<uint32_t> timelines(m.timelines.begin(), m.timelines.end());
    const auto check = [&](const std::set<uint32_t>& in, uint32_t id, const std::string& who, const char* what) {
        if (!in.count(id)) out.push_back(who + " points to the " + what + " " + std::to_string(id) + ", which there is not");
    };
    const auto conditions = [&](const std::vector<FdpMusicCondition>& list, const std::string& who) {
        // FMOD does not load a file with a longer list, and Designer never writes one.
        if (list.size() > 1) out.push_back(who + " has more than one condition");
        for (const auto& c : list) {
            if (c.is_parameter) check(parameters, c.cprm.param_id, who, "parameter");
            else if (c.cms.condition_type == FevConditionType_Cms::ON_THEME) check(themes, c.cms.theme_id, who, "theme");
            else if (c.cms.condition_type == FevConditionType_Cms::ON_CUE) check(cues, c.cms.cue_id, who, "cue");
        }
    };
    std::map<uint32_t, int> starts;
    for (const auto& [segment, list] : m.links_from) {
        check(segments, segment, "a list of links", "segment");
        for (uint32_t l : list) {
            check(links, l, "segment " + std::to_string(segment), "link");
            ++starts[l];
        }
    }
    for (const auto& l : m.links) {
        const std::string who = "link " + std::to_string(link_id(l));
        check(segments, l.lnkd.end_segment_id, who, "segment");
        if (starts[link_id(l)] != 1) out.push_back(who + " leaves " + std::to_string(starts[link_id(l)]) + " segments");
        conditions(l.condition, who);
    }
    for (const auto& s : m.segments) {
        const std::string who = "segment " + std::to_string(segment_id(s));
        check(themes, s.sgmd.theme_id, who, "theme");
        if (s.sgmd.timeline_id) check(timelines, s.sgmd.timeline_id, who, "timeline");
        if (s.files.size() != s.samples.size()) out.push_back(who + " has another number of samples than of files");
        for (const auto& f : s.files)
            if (m.names_files && f.empty()) out.push_back(who + " has a file without a name");
    }
    for (const auto& t : m.themes) {
        const std::string who = "theme " + std::to_string(theme_id(t));
        for (uint32_t s : t.thmd.start_sequence_ids) check(segments, s, who, "segment");
        for (uint32_t s : t.thmd.end_sequence_ids) check(segments, s, who, "segment");
        if (t.start_conditions.size() != t.thmd.start_sequence_ids.size()) out.push_back(who + " has another number of conditions than of start segments");
        for (const auto& c : t.start_conditions) conditions(c, who);
    }
    for (const auto& s : m.scenes)
        for (const auto& c : s.cue_instances) {
            check(cues, c.cue_id, "the scene", "cue");
            check(themes, c.theme_id, "the scene", "theme");
        }
    return out;
}

void fdp_set_music(FevFile& fev, FdpMusic m) {
    fdp_tidy_music(m);
    if (const auto wrong = fdp_music_problems(m); !wrong.empty()) throw FevError("music data: " + wrong[0]);
    fev.music_data = fdp_music_data(m);
}

// ── new objects ─────────────────────────────────────────────────────────────

uint32_t fdp_add_cue(FdpMusic& m, const std::string& name, uint32_t theme) {
    const uint32_t id = next_id(m.cues, [](const auto& c) { return c.first; });
    m.present = true;
    m.cues.emplace_back(id, name);
    if (theme) fdp_set_cue_theme(m, id, theme);
    return id;
}

uint32_t fdp_add_parameter(FdpMusic& m, const std::string& name) {
    const uint32_t id = next_id(m.parameters, [](const auto& p) { return p.first; });
    m.present = true;
    m.parameters.emplace_back(id, name);
    return id;
}

uint32_t fdp_add_timeline(FdpMusic& m) {
    const uint32_t id = next_id(m.timelines, [](uint32_t t) { return t; });
    m.present = true;
    m.timelines.push_back(id);
    return id;
}

uint32_t fdp_add_theme(FdpMusic& m) {
    FdpMusicTheme t;
    t.thmd.theme_id = next_id(m.themes, theme_id);
    t.thmd.default_transition = FevThemeDefaultTransition::QUEUED;
    m.present = true;
    m.themes.push_back(t);
    return t.thmd.theme_id;
}

uint32_t fdp_add_segment(FdpMusic& m, uint32_t theme) {
    need_theme(m, theme);
    FdpMusicSegment s;
    s.sgmd.segment_id = next_id(m.segments, segment_id);
    s.sgmd.theme_id = theme;
    s.sgmd.time_signature_beats = s.sgmd.time_signature_beat_value = 4;
    s.sgmd.beats_per_minute = 120;
    m.segments.push_back(s);
    m.links_from[s.sgmd.segment_id];
    return s.sgmd.segment_id;
}

uint32_t fdp_add_link(FdpMusic& m, uint32_t from, uint32_t to) {
    need_segment(m, from);
    need_segment(m, to);
    FdpMusicLink l;
    l.lnkd.link_id = next_id(m.links, link_id);
    l.lnkd.end_segment_id = to;
    if (!m.links.empty()) l.lnkd.has_transition_behavior = m.links[0].lnkd.has_transition_behavior;
    m.links.push_back(l);
    m.links_from[from].push_back(l.lnkd.link_id);
    return l.lnkd.link_id;
}

void fdp_set_link_start(FdpMusic& m, uint32_t link, uint32_t from) {
    need_segment(m, from);
    if (!fdp_link(m, link)) throw FevError("the music has no link " + std::to_string(link));
    for (auto& [segment, ids] : m.links_from) drop(ids, link);
    m.links_from[from].push_back(link);
}

uint32_t fdp_copy_segment(FdpMusic& m, uint32_t segment) {
    FdpMusicSegment s = need_segment(m, segment);
    const uint32_t id = s.sgmd.segment_id = next_id(m.segments, segment_id);
    m.segments.push_back(s);
    copy_links(m, segment, id, [&](uint32_t to) { return to == segment ? id : to; });
    if (auto* t = fdp_theme(m, s.sgmd.theme_id)) {
        auto& starts = t->thmd.start_sequence_ids;
        if (const auto at = std::find(starts.begin(), starts.end(), segment); at != starts.end()) {
            const auto condition = t->start_conditions[static_cast<size_t>(at - starts.begin())];
            starts.push_back(id);
            t->start_conditions.push_back(condition);
        }
        auto& ends = t->thmd.end_sequence_ids;
        if (std::find(ends.begin(), ends.end(), segment) != ends.end()) ends.push_back(id);
    }
    return id;
}

uint32_t fdp_copy_theme(FdpMusic& m, uint32_t theme) {
    FdpMusicTheme t = need_theme(m, theme);
    const uint32_t id = t.thmd.theme_id = next_id(m.themes, theme_id);
    std::map<uint32_t, uint32_t> to;
    std::vector<uint32_t> old;
    for (const auto& s : m.segments)
        if (s.sgmd.theme_id == theme) old.push_back(segment_id(s));
    for (uint32_t s : old) {
        FdpMusicSegment copy = need_segment(m, s);
        to[s] = copy.sgmd.segment_id = next_id(m.segments, segment_id);
        copy.sgmd.theme_id = id;
        m.segments.push_back(copy);
    }
    const auto moved = [&](uint32_t s) { const auto it = to.find(s); return it == to.end() ? s : it->second; };
    for (uint32_t s : old) copy_links(m, s, to[s], moved);
    for (auto& s : t.thmd.start_sequence_ids) s = moved(s);
    for (auto& s : t.thmd.end_sequence_ids) s = moved(s);
    m.themes.push_back(t);
    return id;
}

// ── changes that others follow ──────────────────────────────────────────────

void fdp_set_cue_theme(FdpMusic& m, uint32_t cue, uint32_t theme) {
    if (theme) need_theme(m, theme);
    auto* scene = const_cast<FevMdScnd*>(fdp_scene(m));
    if (!theme) {
        // Also entries after its first one, which would be the first then.
        if (scene) std::erase_if(scene->cue_instances, [&](const auto& c) { return c.cue_id == cue; });
        return;
    }
    if (!scene) scene = &*m.scenes.insert(m.scenes.begin(), {FDP_SCENE, {}});
    for (auto& c : scene->cue_instances)
        if (c.cue_id == cue) {
            c.theme_id = theme;
            return;
        }
    scene->cue_instances.push_back({cue, theme});
}

void fdp_move_segment(FdpMusic& m, uint32_t segment, uint32_t theme) {
    auto& s = need_segment(m, segment);
    need_theme(m, theme);
    if (s.sgmd.theme_id == theme) return;
    for (auto& t : m.themes) {
        drop_start(t, segment);
        drop(t.thmd.end_sequence_ids, segment);
    }
    s.sgmd.theme_id = theme;
}

void fdp_set_start_segment(FdpMusic& m, uint32_t segment, bool start) {
    auto& t = need_theme(m, need_segment(m, segment).sgmd.theme_id);
    auto& ids = t.thmd.start_sequence_ids;
    const bool is = std::find(ids.begin(), ids.end(), segment) != ids.end();
    if (is && !start) drop_start(t, segment);
    if (is || !start) return;
    ids.push_back(segment);
    t.start_conditions.emplace_back();
}

void fdp_set_end_segment(FdpMusic& m, uint32_t segment, bool end) {
    auto& ids = need_theme(m, need_segment(m, segment).sgmd.theme_id).thmd.end_sequence_ids;
    const bool is = std::find(ids.begin(), ids.end(), segment) != ids.end();
    if (is && !end) drop(ids, segment);
    if (!is && end) ids.push_back(segment);
}

// ── removing ────────────────────────────────────────────────────────────────

void fdp_remove_link(FdpMusic& m, uint32_t link) {
    std::erase_if(m.links, [&](const auto& l) { return link_id(l) == link; });
    for (auto& [segment, ids] : m.links_from) drop(ids, link);
}

void fdp_remove_cue(FdpMusic& m, uint32_t cue) {
    for (auto& s : m.scenes) std::erase_if(s.cue_instances, [&](const auto& c) { return c.cue_id == cue; });
    drop_where(m, [&](const FevMdCms& c) { return c.condition_type == FevConditionType_Cms::ON_CUE && c.cue_id == cue; });
    std::erase_if(m.cues, [&](const auto& c) { return c.first == cue; });
}

void fdp_remove_parameter(FdpMusic& m, uint32_t parameter) {
    const auto on = [&](const FdpMusicCondition& c) { return c.is_parameter && c.cprm.param_id == parameter; };
    for (auto& l : m.links) std::erase_if(l.condition, on);
    for (auto& t : m.themes)
        for (auto& c : t.start_conditions) std::erase_if(c, on);
    std::erase_if(m.parameters, [&](const auto& p) { return p.first == parameter; });
}

void fdp_remove_timeline(FdpMusic& m, uint32_t timeline) {
    for (auto& s : m.segments)
        if (s.sgmd.timeline_id == timeline) s.sgmd.timeline_id = 0;
    drop(m.timelines, timeline);
}

void fdp_remove_segment(FdpMusic& m, uint32_t segment) {
    std::vector<uint32_t> links = m.links_from[segment];
    for (const auto& l : m.links)
        if (l.lnkd.end_segment_id == segment) links.push_back(link_id(l));
    for (uint32_t l : links) fdp_remove_link(m, l);
    m.links_from.erase(segment);
    for (auto& t : m.themes) {
        drop_start(t, segment);
        drop(t.thmd.end_sequence_ids, segment);
    }
    std::erase_if(m.segments, [&](const auto& s) { return segment_id(s) == segment; });
}

void fdp_remove_theme(FdpMusic& m, uint32_t theme) {
    std::vector<uint32_t> segments;
    for (const auto& s : m.segments)
        if (s.sgmd.theme_id == theme) segments.push_back(segment_id(s));
    for (uint32_t s : segments) fdp_remove_segment(m, s);
    for (auto& s : m.scenes) std::erase_if(s.cue_instances, [&](const auto& c) { return c.theme_id == theme; });
    drop_where(m, [&](const FevMdCms& c) { return c.condition_type == FevConditionType_Cms::ON_THEME && c.theme_id == theme; });
    std::erase_if(m.themes, [&](const auto& t) { return theme_id(t) == theme; });
}

// ── drawing ─────────────────────────────────────────────────────────────────

std::map<uint32_t, FdpMusicCell> fdp_music_layout(const FdpMusic& m) {
    std::map<uint32_t, uint32_t> theme_of, end_of;
    std::map<uint32_t, std::vector<uint32_t>> members;
    for (const auto& s : m.segments) {
        theme_of[s.sgmd.segment_id] = s.sgmd.theme_id;
        members[s.sgmd.theme_id].push_back(s.sgmd.segment_id);
    }
    for (const auto& l : m.links) end_of[l.lnkd.link_id] = l.lnkd.end_segment_id;
    // Links inside a theme, highest weight first.
    std::map<uint32_t, std::vector<uint32_t>> next;
    std::set<uint32_t> entered;
    for (const auto& [seg, ids] : m.links_from)
        for (uint32_t id : ids) {
            auto e = end_of.find(id);
            if (e == end_of.end() || e->second == seg) continue;
            auto a = theme_of.find(seg), b = theme_of.find(e->second);
            if (a == theme_of.end() || b == theme_of.end() || a->second != b->second) continue;
            next[seg].push_back(e->second);
            entered.insert(e->second);
        }
    std::map<uint32_t, std::vector<uint32_t>> starts;
    for (const auto& t : m.themes) starts[t.thmd.theme_id] = t.thmd.start_sequence_ids;

    std::map<uint32_t, FdpMusicCell> cells;
    for (const auto& [theme, segs] : members) {
        int row = 0;
        auto place = [&](const std::vector<uint32_t>& roots) {
            // Breadth first, so a segment hangs off its shortest way in.
            std::map<uint32_t, std::vector<uint32_t>> children;
            std::vector<uint32_t> queue;
            std::vector<uint32_t> tops;
            for (uint32_t r : roots)
                if (auto t = theme_of.find(r); t != theme_of.end() && t->second == theme && !cells.count(r)) {
                    cells[r] = {};
                    queue.push_back(r);
                    tops.push_back(r);
                }
            for (size_t i = 0; i < queue.size(); ++i) {
                const uint32_t seg = queue[i];
                for (uint32_t n : next[seg])
                    if (!cells.count(n)) {
                        cells[n].col = cells[seg].col + 1;
                        children[seg].push_back(n);
                        queue.push_back(n);
                    }
            }
            // Rows: the first child continues its parent's row.
            std::vector<uint32_t> stack(tops.rbegin(), tops.rend());
            bool new_row = false;
            while (!stack.empty()) {
                const uint32_t seg = stack.back();
                stack.pop_back();
                if (new_row) ++row;
                cells[seg].row = row;
                const auto& c = children[seg];
                new_row = c.empty();
                stack.insert(stack.end(), c.rbegin(), c.rend());
            }
            if (!tops.empty()) ++row;
        };
        place(starts[theme]);
        for (uint32_t seg : segs)
            if (!entered.count(seg)) place({seg});
        for (uint32_t seg : segs) place({seg});   // loops nothing leads into
    }
    return cells;
}

} // namespace lu::assets
