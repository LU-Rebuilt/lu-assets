// Creating, deleting and changing interactive music. With LU_CLIENT_DIR or LU_FEV_DIR set, the
// music of every project below them is also built again from new objects: the result has to be
// the same file, byte for byte.

#include "fmod/diff/fmod_diff.h"
#include "fmod/fdp/fdp_music_edit.h"
#include "fmod/fev/fev_reader.h"
#include "fmod/fev/fev_writer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace lu::assets;

namespace {

std::vector<uint8_t> read(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

std::vector<std::filesystem::path> projects() {
    std::vector<std::filesystem::path> out;
    for (const char* name : {"LU_CLIENT_DIR", "LU_FEV_DIR"})
        if (const char* dir = std::getenv(name))
            for (const auto& e : std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied))
                if (e.is_regular_file() && e.path().extension() == ".fev") out.push_back(e.path());
    std::sort(out.begin(), out.end());
    return out;
}

FdpMusicCondition on_theme(uint32_t theme) {
    FdpMusicCondition c;
    c.cms.theme_id = theme;
    return c;
}

FdpMusicCondition on_cue(uint32_t cue) {
    FdpMusicCondition c;
    c.cms.condition_type = FevConditionType_Cms::ON_CUE;
    c.cms.cue_id = cue;
    return c;
}

FdpMusicCondition above(uint32_t parameter, float value) {
    FdpMusicCondition c;
    c.is_parameter = true;
    c.cprm.condition_type = FevConditionType_Cprm::GREATER_THAN;
    c.cprm.param_id = parameter;
    c.cprm.value_1 = std::bit_cast<uint32_t>(value);
    return c;
}

// Two themes: a (segments 1, 2) and b (segment 3), with a link for each kind of condition.
struct Score {
    FdpMusic m;
    uint32_t a = fdp_add_theme(m), b = fdp_add_theme(m);
    uint32_t intro = fdp_add_segment(m, a), loop = fdp_add_segment(m, a), other = fdp_add_segment(m, b);
    uint32_t mood = fdp_add_parameter(m, "mood");
    uint32_t day = fdp_add_cue(m, "day", a), night = fdp_add_cue(m, "night", b);
    uint32_t on = fdp_add_link(m, intro, loop), again = fdp_add_link(m, loop, loop), over = fdp_add_link(m, loop, other), louder = fdp_add_link(m, loop, intro);
    Score() {
        fdp_link(m, over)->condition = {on_theme(b)};
        fdp_link(m, louder)->condition = {above(mood, 2)};
        fdp_set_start_segment(m, intro, true);
        fdp_set_end_segment(m, loop, true);
        fdp_set_start_segment(m, other, true);
        fdp_theme(m, b)->start_conditions[0] = {on_cue(night)};
        for (uint32_t s : {intro, loop, other}) {
            fdp_segment(m, s)->samples.push_back({"Bank", s});
            fdp_segment(m, s)->files.push_back("music/" + std::to_string(s) + ".wav");
        }
    }
};

FevFile with(const FdpMusic& m) {
    FevFile f;
    f.version = FEV_VERSION;
    f.project_name = "Music";
    f.root_category.name = "master";
    fdp_set_music(f, m);
    return f;
}

} // namespace

TEST(FdpMusicEdit, ReadsBackWhatItWrote) {
    const Score s;
    const FevFile f = with(s.m);
    const auto bytes = fev_write(f);
    const FevFile back = fev_parse(bytes);
    const FdpMusic m = fdp_music_model(back);
    EXPECT_TRUE(m.names_files);
    ASSERT_EQ(m.segments.size(), 3u);
    EXPECT_EQ(m.segments[1].files, std::vector<std::string>{"music/2.wav"});
    EXPECT_EQ(m.links_from.at(s.loop), (std::vector<uint32_t>{s.again, s.over, s.louder}));
    EXPECT_EQ(fdp_cue_theme(m, s.night), s.b);
    EXPECT_EQ(m.themes[1].start_conditions[0][0].cms.cue_id, s.night);
    EXPECT_EQ(fev_write(with(m)), bytes);
}

TEST(FdpMusicEdit, NothingIsMusicToo) {
    FdpMusic m;
    const auto data = fdp_music_data(m);
    ASSERT_EQ(data.items.size(), 1u);
    EXPECT_EQ(data.items[0].chunks[0].type, "comp");
    fdp_add_cue(m, "first");
    const auto back = fdp_music_model(fev_parse(fev_write(with(m))));
    ASSERT_EQ(back.cues.size(), 1u);
    EXPECT_EQ(back.cues[0], (std::pair<uint32_t, std::string>(1, "first")));
}

TEST(FdpMusicEdit, NamesAreInOrder) {
    FdpMusic m;
    for (const char* n : {"b", "a", "B"}) fdp_add_cue(m, n);
    fdp_tidy_music(m);
    EXPECT_EQ(m.cues[0].second, "B");
    EXPECT_EQ(m.cues[1].second, "a");
    EXPECT_EQ(m.cues[2].first, 1u);
}

TEST(FdpMusicEdit, RemovingASegmentTakesItsLinks) {
    Score s;
    fdp_remove_segment(s.m, s.loop);
    EXPECT_TRUE(s.m.links.empty());
    EXPECT_TRUE(fdp_theme(s.m, s.a)->thmd.end_sequence_ids.empty());
    EXPECT_EQ(s.m.links_from.count(s.loop), 0u);
    EXPECT_TRUE(fdp_music_problems(s.m).empty());
}

TEST(FdpMusicEdit, RemovingAThemeTakesWhatAsksForIt) {
    Score s;
    fdp_remove_theme(s.m, s.b);
    EXPECT_EQ(s.m.segments.size(), 2u);
    EXPECT_EQ(fdp_link(s.m, s.over), nullptr);
    EXPECT_NE(fdp_link(s.m, s.again), nullptr);
    EXPECT_EQ(fdp_cue_theme(s.m, s.night), 0u);
    EXPECT_EQ(s.m.cues.size(), 2u);
    EXPECT_TRUE(fdp_music_problems(s.m).empty());
}

TEST(FdpMusicEdit, RemovingACueOrParameter) {
    Score s;
    fdp_remove_cue(s.m, s.night);
    EXPECT_TRUE(fdp_theme(s.m, s.b)->thmd.start_sequence_ids.empty());
    EXPECT_EQ(s.m.scenes[0].cue_instances.size(), 1u);
    fdp_remove_parameter(s.m, s.mood);
    ASSERT_NE(fdp_link(s.m, s.louder), nullptr);
    EXPECT_TRUE(fdp_link(s.m, s.louder)->condition.empty());
    EXPECT_TRUE(fdp_music_problems(s.m).empty());
}

// As FMOD 4.32.06 does with a cue that is there twice, and with a second scene.
TEST(FdpMusicEdit, TheFirstEntryInSceneOneCounts) {
    Score s;
    s.m.scenes.insert(s.m.scenes.begin(), {2, {{s.night, s.a}}});
    EXPECT_EQ(fdp_cue_theme(s.m, s.night), s.b);
    s.m.scenes[1].cue_instances.push_back({s.night, s.a});
    EXPECT_EQ(fdp_cue_theme(s.m, s.night), s.b);
    fdp_set_cue_theme(s.m, s.night, 0);
    EXPECT_EQ(fdp_cue_theme(s.m, s.night), 0u);
    s.m.scenes.pop_back();
    EXPECT_EQ(fdp_scene(s.m), nullptr);
    fdp_set_cue_theme(s.m, s.night, s.b);
    ASSERT_NE(fdp_scene(s.m), nullptr);
    EXPECT_EQ(fdp_cue_theme(s.m, s.night), s.b);
    fdp_remove_cue(s.m, s.night);
    for (const auto& scene : s.m.scenes) EXPECT_TRUE(scene.cue_instances.empty());
}

TEST(FdpMusicEdit, ALinkLeavesAnotherSegment) {
    Score s;
    fdp_set_link_start(s.m, s.over, s.intro);
    EXPECT_EQ(fdp_link_start(s.m, s.over), s.intro);
    EXPECT_EQ(s.m.links_from.at(s.intro), (std::vector<uint32_t>{s.on, s.over}));
    EXPECT_EQ(s.m.links_from.at(s.loop), (std::vector<uint32_t>{s.again, s.louder}));
    EXPECT_TRUE(fdp_music_problems(s.m).empty());
    EXPECT_THROW(fdp_set_link_start(s.m, s.over, 99), FevError);
    EXPECT_THROW(fdp_set_link_start(s.m, 99, s.intro), FevError);
}

TEST(FdpMusicEdit, CopiesLeadWhereTheOriginalLeads) {
    Score s;
    const uint32_t copy = fdp_copy_segment(s.m, s.loop);
    const auto& links = s.m.links_from[copy];
    ASSERT_EQ(links.size(), 3u);
    EXPECT_EQ(fdp_link(s.m, links[0])->lnkd.end_segment_id, copy);
    EXPECT_EQ(fdp_link(s.m, links[1])->lnkd.end_segment_id, s.other);
    EXPECT_EQ(fdp_theme(s.m, s.a)->thmd.end_sequence_ids, (std::vector<uint32_t>{s.loop, copy}));
    const uint32_t theme = fdp_copy_theme(s.m, s.a);
    EXPECT_EQ(s.m.segments.size(), 7u);
    const uint32_t start = fdp_theme(s.m, theme)->thmd.start_sequence_ids.at(0);
    EXPECT_EQ(fdp_segment(s.m, start)->sgmd.theme_id, theme);
    EXPECT_EQ(fdp_segment(s.m, fdp_link(s.m, s.m.links_from[start].at(0))->lnkd.end_segment_id)->sgmd.theme_id, theme);
    EXPECT_TRUE(fdp_music_problems(s.m).empty());
}

TEST(FdpMusicEdit, MovingASegmentLeavesTheOldThemesStart) {
    Score s;
    fdp_move_segment(s.m, s.intro, s.b);
    EXPECT_TRUE(fdp_theme(s.m, s.a)->thmd.start_sequence_ids.empty());
    EXPECT_TRUE(fdp_theme(s.m, s.a)->start_conditions.empty());
    EXPECT_EQ(fdp_segment(s.m, s.intro)->sgmd.theme_id, s.b);
}

TEST(FdpMusicEdit, WhatPointsToNothingIsNotWritten) {
    Score s;
    fdp_link(s.m, s.on)->lnkd.end_segment_id = 99;
    FevFile f;
    EXPECT_THROW(fdp_set_music(f, s.m), FevError);
    EXPECT_TRUE(f.music_data.items.empty());
}

TEST(FdpMusicEdit, OneConditionIsTheMost) {
    Score link, start;
    fdp_link(link.m, link.over)->condition.push_back(on_cue(link.night));
    fdp_theme(start.m, start.b)->start_conditions[0].push_back(on_theme(start.b));
    FevFile f;
    EXPECT_THROW(fdp_set_music(f, link.m), FevError);
    EXPECT_THROW(fdp_set_music(f, start.m), FevError);
}

// Every object as a new one with the same settings. Ids are not what is tested: they are set.
TEST(RealFdpMusicEdit, MusicBuiltFromNewObjects) {
    const auto files = projects();
    if (files.empty()) GTEST_SKIP() << "LU_CLIENT_DIR or LU_FEV_DIR not set";
    size_t with_music = 0, removed = 0;
    for (const auto& path : files) {
        SCOPED_TRACE(path.filename().string());
        const auto bytes = read(path);
        const FevFile original = fev_parse(bytes);
        if (!original.music_data.unparsed.empty()) continue;
        const FdpMusic m = fdp_music_model(original);
        FevFile f = original;
        FdpMusic n;
        n.present = m.present;
        n.has_settings = m.has_settings;
        n.settings = m.settings;
        n.names_files = m.names_files;
        for (auto i = m.cues.rbegin(); i != m.cues.rend(); ++i) { fdp_add_cue(n, i->second); n.cues.back().first = i->first; }
        for (auto i = m.parameters.rbegin(); i != m.parameters.rend(); ++i) { fdp_add_parameter(n, i->second); n.parameters.back().first = i->first; }
        for (auto i = m.timelines.rbegin(); i != m.timelines.rend(); ++i) { fdp_add_timeline(n); n.timelines.back() = *i; }
        for (auto i = m.themes.rbegin(); i != m.themes.rend(); ++i) {
            fdp_add_theme(n);
            auto& h = n.themes.back().thmd;
            const auto& o = i->thmd;
            h.theme_id = o.theme_id;
            h.playback_method = o.playback_method;
            h.default_transition = o.default_transition;
            h.quantization = o.quantization;
            h.transition_timeout = o.transition_timeout;
            h.crossfade_duration = o.crossfade_duration;
        }
        for (auto i = m.segments.rbegin(); i != m.segments.rend(); ++i) {
            const uint32_t id = i->sgmd.segment_id, made = fdp_add_segment(n, i->sgmd.theme_id);
            n.links_from.erase(made);
            n.links_from[id];
            auto& s = n.segments.back();
            s.sgmd = {id, i->sgmd.theme_id, i->sgmd.timeline_id, i->sgmd.time_signature_beats, i->sgmd.time_signature_beat_value,
                      i->sgmd.beats_per_minute, i->sgmd.length_seconds, i->sgmd.step_sequence};
            s.play_mode = i->play_mode;
            s.samples = i->samples;
            s.files = m.names_files ? i->files : std::vector<std::string>(i->files.size());
        }
        for (const auto& [from, ids] : m.links_from)
            for (uint32_t id : ids) {
                const auto& o = *fdp_link(m, id);
                fdp_add_link(n, from, o.lnkd.end_segment_id);
                n.links_from[from].back() = id;
                n.links.back().lnkd = o.lnkd;
                n.links.back().condition = o.condition;
            }
        for (const auto& t : m.themes) {
            for (size_t i = 0; i < t.thmd.start_sequence_ids.size(); ++i) {
                fdp_set_start_segment(n, t.thmd.start_sequence_ids[i], true);
                fdp_theme(n, t.thmd.theme_id)->start_conditions.back() = t.start_conditions[i];
            }
            for (uint32_t s : t.thmd.end_sequence_ids) fdp_set_end_segment(n, s, true);
        }
        for (const auto& s : m.scenes) {
            for (const auto& c : s.cue_instances) fdp_set_cue_theme(n, c.cue_id, c.theme_id);
            if (!n.scenes.empty()) n.scenes.back().scene_id = s.scene_id;
        }
        fdp_set_music(f, n);
        EXPECT_EQ(fev_write(f) == bytes, true);
        with_music += !m.segments.empty();

        // Every single object gone, and every third one again.
        const auto tree = fmod_tree(original);
        const auto check = [&](FdpMusic now, size_t objects) {
            FevFile g = original;
            fdp_set_music(g, std::move(now));
            const FevFile back = fev_parse(fev_write(g));
            const auto diff = fmod_diff(tree, fmod_tree(back));
            const auto gone = std::count_if(diff.begin(), diff.end(), [](const auto& d) { return d.type == FmodChange::Type::Removed; });
            EXPECT_GE(size_t(gone), objects);
            EXPECT_TRUE(fdp_music_problems(fdp_music_model(back)).empty());
            ++removed;
        };
        for (const auto& [id, name] : m.cues) { auto x = m; fdp_remove_cue(x, id); check(std::move(x), 1); }
        for (const auto& [id, name] : m.parameters) { auto x = m; fdp_remove_parameter(x, id); check(std::move(x), 1); }
        for (size_t i = 0; i < m.themes.size(); i += 3) { auto x = m; fdp_remove_theme(x, m.themes[i].thmd.theme_id); check(std::move(x), 1); }
        for (size_t i = 0; i < m.segments.size(); i += 3) { auto x = m; fdp_remove_segment(x, m.segments[i].sgmd.segment_id); check(std::move(x), 1); }
        for (size_t i = 0; i < m.links.size(); i += 5) {
            const auto& o = m.links[i];
            const uint32_t id = o.lnkd.link_id, from = fdp_link_start(m, id);
            const auto& list = m.links_from.at(from);
            const auto at = std::find(list.begin(), list.end(), id) - list.begin();
            auto x = m;
            fdp_remove_link(x, id);
            check(x, 1);
            fdp_add_link(x, from, o.lnkd.end_segment_id);
            x.links.back() = o;
            auto& back = x.links_from[from];
            back.back() = id;
            std::rotate(back.begin() + at, back.end() - 1, back.end());
            FevFile g = original;
            fdp_set_music(g, x);
            EXPECT_EQ(fev_write(g) == bytes, true) << "link " << id;
        }
    }
    std::cout << "  projects " << files.size() << ", with music " << with_music << ", objects removed " << removed << std::endl;
}
