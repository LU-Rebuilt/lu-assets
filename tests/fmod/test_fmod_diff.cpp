#include "fmod/diff/fmod_diff.h"
#include "fmod/fev/fev_convert.h"

#include <gtest/gtest.h>

using namespace lu::assets;

namespace {

FevFile small_fev() {
    FevFile f;
    f.version = 0x00400000;
    f.project_name = "Test";
    f.sound_definition_configs.emplace_back();
    FevSoundDefinition d;
    d.name = "/hit";
    d.waveforms.push_back({FevWaveformType::WAVETABLE, 100, FevWavetableParams{"hit.wav", "Bank", 0, 500}});
    f.sound_definitions.push_back(d);
    FevEventGroup g;
    g.name = "Combat";
    for (const char* name : {"Swing", "Hit"}) {
        FevEvent e;
        e.name = name;
        e.volume = 1.0f;
        g.events.push_back(e);
    }
    f.event_groups.push_back(g);
    return f;
}

std::string project(const std::string& segment_name, const std::string& bpm, const std::string& length,
                    const std::string& extra = "") {
    return "<project><name>P</name><open>0</open>" + extra +
           "<Composition><SegmentRepository><Segment ID=\"5\"><Name>" + segment_name +
           "</Name><Filename>a.aif</Filename><BeatsPerMinute>" + bpm +
           "</BeatsPerMinute></Segment></SegmentRepository><ThemeRepository><Theme ID=\"2\"><Name>T</Name>"
           "<StartSegment SegmentID=\"5\"><Weight>1</Weight></StartSegment></Theme></ThemeRepository>"
           "<ExtLinkRepository><ExtLink ID=\"9\" StartSegmentID=\"5\" EndSegmentID=\"5\"><Weight>1</Weight></ExtLink>"
           "</ExtLinkRepository><SharedFile><FileRef Path=\"a.aif\"><Timestamp>1</Timestamp><Length>" + length +
           "</Length></FileRef></SharedFile></Composition></project>";
}

std::vector<FmodChange> diff_projects(const std::string& a, const std::string& b) {
    return fmod_diff(fmod_tree_from_project(a), fmod_tree_from_project(b));
}

}  // namespace

TEST(FmodDiff, SameFevHasNoChanges) {
    EXPECT_TRUE(fmod_diff(fmod_tree(small_fev()), fmod_tree(small_fev())).empty());
}

TEST(FmodDiff, NamesTheEventAndSetting) {
    auto b = small_fev();
    b.event_groups[0].events[1].volume = 0.5f;
    b.sound_definition_configs[0].spawn_time_max = 20;
    const auto d = fmod_diff(fmod_tree(small_fev()), fmod_tree(b));
    ASSERT_EQ(d.size(), 2u);
    EXPECT_EQ(d[0].object, "event group Combat / event Hit");
    EXPECT_EQ(d[0].field, "volume");
    EXPECT_EQ(d[0].before, "1");
    EXPECT_EQ(d[0].after, "0.5");
    EXPECT_EQ(d[1].object, "sound definition /hit");
    EXPECT_EQ(d[1].field, "spawn time max");
}

TEST(FmodDiff, ComparesAcrossFmodVersions) {
    // The same project from Designer 4.36: play modes are numbered differently, and curve
    // points sit in a shared table.
    auto a = small_fev(), b = small_fev();
    FevLayer layer;
    FevEffectEnvelope e;
    e.name = "Volume";
    e.points = {{0.0f, 1.0f, FevCurveShape::LINEAR}};
    layer.effect_envelopes.push_back(e);
    a.event_groups[0].events[0].layers.push_back(layer);
    layer.effect_envelopes[0].point_indices = {12};
    b.event_groups[0].events[0].layers.push_back(layer);
    b.version = 0x00450000;
    b.event_groups[0].events[0].distance_filter_centre_freq = 1500.0f;
    a.sound_definition_configs[0].play_mode = FevPlayMode::RANDOM;
    b.sound_definition_configs[0].play_mode =
        static_cast<FevPlayMode>(fev_play_mode_to_v41(FevPlayMode::RANDOM));
    auto d = fmod_diff(fmod_tree(a), fmod_tree(b));
    ASSERT_EQ(d.size(), 1u);
    EXPECT_EQ(d[0].field, "format version");

    b.sound_definition_configs[0].play_mode =
        static_cast<FevPlayMode>(fev_play_mode_to_v41(FevPlayMode::SHUFFLE));
    d = fmod_diff(fmod_tree(a), fmod_tree(b));
    ASSERT_EQ(d.size(), 2u);
    EXPECT_EQ(d[1].before, "random");
    EXPECT_EQ(d[1].after, "shuffle");
}

TEST(FmodDiff, MatchesNamesThatOnlyChangedCase) {
    auto b = small_fev();
    b.sound_definitions[0].name = "/HIT";
    b.sound_definition_configs[0].spawn_time_max = 20;
    const auto d = fmod_diff(fmod_tree(small_fev()), fmod_tree(b));
    ASSERT_EQ(d.size(), 2u);
    EXPECT_EQ(d[0].object, "sound definition /hit");
    EXPECT_EQ(d[0].field, "spelling");
    EXPECT_EQ(d[0].after, "/HIT");
    EXPECT_EQ(d[1].field, "spawn time max");
}

TEST(FmodDiff, AddedRemovedAndReordered) {
    auto b = small_fev();
    std::swap(b.event_groups[0].events[0], b.event_groups[0].events[1]);
    b.sound_definitions.clear();
    b.event_groups[0].events.push_back(b.event_groups[0].events[0]);
    b.event_groups[0].events.back().name = "New";
    const auto d = fmod_diff(fmod_tree(small_fev()), fmod_tree(b));
    ASSERT_EQ(d.size(), 3u);
    EXPECT_EQ(d[0].type, FmodChange::Type::Added);
    EXPECT_EQ(d[0].object, "event group Combat / event New");
    EXPECT_EQ(d[1].type, FmodChange::Type::Reordered);
    EXPECT_EQ(d[2].type, FmodChange::Type::Removed);
    EXPECT_EQ(d[2].object, "sound definition /hit");
}

TEST(FmodDiff, RenamedSegmentIsEditorOnly) {
    // The link still points at the same segment: only the name differs.
    const auto d = diff_projects(project("Old", "120", "10"), project("New", "120", "10"));
    ASSERT_EQ(d.size(), 1u);
    EXPECT_EQ(d[0].field, "Name");
    EXPECT_TRUE(d[0].editor_only);
}

TEST(FmodDiff, TempoIsNotEditorOnly) {
    const auto d = diff_projects(project("S", "120", "10"), project("S", "121", "10"));
    ASSERT_EQ(d.size(), 1u);
    EXPECT_EQ(d[0].object, "segment S (5)");
    EXPECT_EQ(d[0].field, "BeatsPerMinute");
    EXPECT_FALSE(d[0].editor_only);
}

TEST(FmodDiff, OtherPlatformsAndDefaultsAreQuiet) {
    const std::string saved = "<eventgroup><name>G</name><event><name>E</name><_XBOX_enabled>1</_XBOX_enabled>"
                              "<_PC_enabled>1</_PC_enabled></event></eventgroup>";
    const std::string bare = "<eventgroup><name>G</name><event><name>E</name></event></eventgroup>";
    const auto d = diff_projects(project("S", "120", "10", bare), project("S", "120", "10", saved));
    ASSERT_EQ(d.size(), 1u);
    EXPECT_EQ(d[0].field, "_XBOX_enabled");
    EXPECT_TRUE(d[0].editor_only);
}

TEST(FmodDiff, SettingsOfANewerDesignerAreMarked) {
    auto events = [](const std::string& a, const std::string& b) {
        return project("S", "120", "10", "<eventgroup><name>G</name><event><name>A</name>" + a +
                                             "</event><event><name>B</name>" + b + "</event></eventgroup>");
    };
    auto d = diff_projects(events("", ""), events("<newsetting>0</newsetting>", "<newsetting>0</newsetting>"));
    ASSERT_EQ(d.size(), 2u);
    for (const auto& c : d) {
        EXPECT_TRUE(c.filled_in);
        EXPECT_TRUE(c.editor_only);
    }
    // Different values: someone set them.
    d = diff_projects(events("", ""), events("<newsetting>0</newsetting>", "<newsetting>3</newsetting>"));
    ASSERT_EQ(d.size(), 2u);
    EXPECT_FALSE(d[1].editor_only);
}

TEST(FmodDiff, TheFirstUseOfASettingIsAChange) {
    auto events = [](const std::string& a) {
        return project("S", "120", "10", "<eventgroup><name>G</name><event><name>A</name>" + a +
                                             "</event><event><name>B</name></event><event><name>C</name></event></eventgroup>");
    };
    for (const char* set : {"<_PC_enabled>0</_PC_enabled>", "<pitch_randomization_units>Semitones</pitch_randomization_units>"}) {
        const auto d = diff_projects(events(""), events(set));
        ASSERT_EQ(d.size(), 1u) << set;
        EXPECT_FALSE(d[0].editor_only) << set;
        EXPECT_FALSE(d[0].filled_in) << set;
    }

    auto x = small_fev(), y = small_fev();
    for (auto* f : {&x, &y}) f->event_groups[0].events.resize(1);
    FevUserProperty prop;
    prop.name = "loud";
    y.event_groups[0].events[0].user_properties.push_back(prop);
    const auto d = fmod_diff(fmod_tree(x), fmod_tree(y));
    ASSERT_FALSE(d.empty());
    for (const auto& c : d) EXPECT_FALSE(c.editor_only);
}

TEST(FmodDiff, MarksWhatDesignerOnlyRounded) {
    auto rounding = [](float a, float b) {
        auto x = small_fev(), y = small_fev();
        x.event_groups[0].events[0].volume = a;
        y.event_groups[0].events[0].volume = b;
        const auto d = fmod_diff(fmod_tree(x), fmod_tree(y));
        return d.size() == 1 && d[0].rounding;
    };
    EXPECT_TRUE(rounding(0.10224215f, 0.102242f));   // as in the UI project's curves
    EXPECT_FALSE(rounding(0.10224215f, 0.102243f));
    EXPECT_FALSE(rounding(0.10224215f, 0.10224208f));  // neither is the rounded one
    EXPECT_FALSE(rounding(56.0f, 56.5f));
}

TEST(FmodDiff, WarnsAboutLengthsBetweenTwoBeats) {
    const auto r = fmod_length_risks(project("S", "120", "56.25"));
    ASSERT_EQ(r.size(), 1u);
    EXPECT_EQ(r[0].file, "a.aif");
    EXPECT_DOUBLE_EQ(r[0].shorter, 56.0);
    EXPECT_DOUBLE_EQ(r[0].longer, 56.5);
    EXPECT_TRUE(fmod_length_risks(project("S", "120", "56.24")).empty());
}

TEST(FmodDiff, RejectsOtherFiles) {
    EXPECT_THROW(fmod_tree_from_project("not xml"), FevError);
    EXPECT_THROW(fmod_tree_from_project("<other/>"), FevError);
}

TEST(FevDowngrade, GlobalSegmentModesAreNotKeptWithoutAWord) {
    auto fev = small_fev();
    fev.version = 0x00450000;
    FevMusicDataChunk mode{"smph", FevMdSmph{FevSamplePlaybackMode::SHUFFLED_GLOBAL, 1}, {}};
    FevMusicDataChunk files{"smps", std::vector<FevMusicDataItem>{{0, {mode}}}, {}};
    FevMdSgmd segment;
    segment.segment_id = 394;
    FevMusicDataChunk sgmd{"sgmd", segment, {{0, {files}}}};
    fev.music_data.items = {{0, {sgmd}}};
    EXPECT_THROW(fev_downgrade_to_v40(fev), FevError);

    auto mode_of = [](const FevFile& f) {
        const auto& inner = f.music_data.items[0].chunks[0].sgmd_nested_items[0].chunks[0];
        return std::get<FevMdSmph>(std::get<std::vector<FevMusicDataItem>>(inner.body)[0].chunks[0].body).playback_mode;
    };
    FevDowngradeOptions options;
    options.allow_lossy = true;
    FevDowngradeReport report;
    EXPECT_EQ(mode_of(fev_downgrade_to_v40(fev, options, &report)), FevSamplePlaybackMode::SHUFFLED);
    ASSERT_EQ(report.lossy.size(), 1u);
    EXPECT_NE(report.lossy[0].find("394"), std::string::npos);

    options = {};
    options.keep_global_segment_modes = true;
    EXPECT_EQ(mode_of(fev_downgrade_to_v40(fev, options)), FevSamplePlaybackMode::SHUFFLED_GLOBAL);
}
