#include <gtest/gtest.h>

#include "fmod/fdp/fdp_music.h"
#include "fmod/fdp/fdp_writer.h"
#include "fmod/fev/fev_edit.h"

#include <cmath>
#include <cstring>

using namespace lu::assets;

namespace {

// ── Music data builders ─────────────────────────────────────────────────────

FevMusicDataItem item(const std::string& type) {
    FevMusicDataItem it;
    FevMusicDataChunk c;
    c.type = type;
    it.chunks.push_back(std::move(c));
    return it;
}

template <typename T>
FevMusicDataItem leaf(const std::string& type, T body) {
    FevMusicDataItem it = item(type);
    it.chunks[0].body = std::move(body);
    return it;
}

FevMusicDataItem container(const std::string& type, std::vector<FevMusicDataItem> kids) {
    FevMusicDataItem it = item(type);
    it.chunks[0].body = std::move(kids);
    return it;
}

uint32_t bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

FevMusicDataItem segment(uint32_t id, uint32_t theme, float length, std::vector<FevMdSmp> samples) {
    FevMdSgmd g;
    g.segment_id = id;
    g.theme_id = theme;
    g.time_signature_beats = 4;
    g.time_signature_beat_value = 4;
    g.beats_per_minute = 120.0f;
    g.length_seconds = length;
    g.step_sequence = 84;
    FevMusicDataItem it = leaf("sgmd", g);
    std::vector<FevMusicDataItem> smps;
    smps.push_back(leaf("smph", FevMdSmph{FevSamplePlaybackMode::SHUFFLED, static_cast<uint32_t>(samples.size())}));
    for (auto& s : samples) smps.push_back(leaf("smp ", s));
    it.chunks[0].sgmd_nested_items.push_back(container("smps", std::move(smps)));
    return it;
}

// A FEV1 0x400000 with no events and a small interactive-music composition:
// two segments in theme 10 (segment 2 shares a file with segment 1), one parameter,
// one cue, one scene, one timeline, and two links out of segment 1 (the second with
// a negated parameter condition and on-bar transitions).
FevFile music_fev() {
    FevFile fev;
    fev.version = 0x00400000;
    fev.project_name = "MusicTest";
    fev.root_category.name = "master";
    FevBank bank;
    bank.name = "music_bank";
    bank.load_mode = FevBankLoadMode::STREAM_FROM_DISK;
    fev.banks.push_back(bank);

    std::vector<FevMusicDataItem> comp;
    comp.push_back(leaf("sett", FevMdSett{0.5f, 0.25f}));

    FevMdEntl cues;
    cues.ids = {5};
    cues.cue_names = {"Battle"};
    comp.push_back(container("cues", {leaf("entl", cues)}));

    FevMdEntl params;
    params.ids = {7};
    params.cue_names = {"Intensity"};
    comp.push_back(container("prms", {leaf("prmh", uint16_t{1}), leaf("prmd", uint32_t{7}), leaf("entl", params)}));

    FevMdLnkd l1;
    l1.link_id = 30;
    l1.end_segment_id = 1;
    FevMdLnkd l2;
    l2.link_id = 31;
    l2.end_segment_id = 2;
    l2.transition_flags = FEV_MUSIC_TRANSITION_ON_BAR;
    FevMdCprm cprm;
    cprm.condition_type = FevConditionType_Cprm::BETWEEN;
    cprm.negated = 1;
    cprm.param_id = 7;
    cprm.value_1 = bits(3.3f);
    cprm.value_2 = bits(6.6f);
    FevMdLfsd from1;
    from1.from_segment_id = 1;
    from1.link_ids = {31, 30};   // 31 has the higher weight
    comp.push_back(container("lnks", {
        leaf("lnkh", uint16_t{2}),
        container("lnk ", {leaf("lnkd", l1), container("cond", {})}),
        container("lnk ", {leaf("lnkd", l2), container("cond", {leaf("cprm", cprm)})}),
        leaf("lfsh", uint16_t{1}),
        leaf("lfsd", from1),
    }));

    comp.push_back(container("tlns", {leaf("tlnh", uint16_t{1}), leaf("tlnd", FevMdTlnd{3})}));

    FevMdStr names;
    names.names = {"music/a.wav", "music/b.wav"};
    FevMdSmpm map;
    map.entries = {{1, 0, 0}, {1, 1, 1}, {2, 0, 1}};
    comp.push_back(container("sgms", {
        leaf("sgmh", uint16_t{2}),
        segment(1, 10, 8.0f, {{"music_bank", 0}, {"music_bank", 1}}),
        segment(2, 10, 4.0f, {{"music_bank", 1}}),
        container("smpf", {leaf("str ", names), leaf("smpm", map)}),
    }));

    FevMdThmd thmd;
    thmd.theme_id = 10;
    thmd.playback_method = FevThemePlaybackMethod::CONCURRENT;
    thmd.default_transition = FevThemeDefaultTransition::CROSSFADE;
    thmd.quantization = FevThemeQuantization::ON_BAR;
    thmd.crossfade_duration = 1500;
    thmd.start_sequence_ids = {1};
    FevMdCms cms;
    cms.condition_type = FevConditionType_Cms::ON_CUE;
    cms.cue_id = 5;
    comp.push_back(container("thms", {
        leaf("thmh", uint16_t{1}),
        container("thm ", {leaf("thmd", thmd), container("cond", {leaf("cms ", cms)})}),
    }));

    FevMdScnd scene;
    scene.scene_id = 1;
    scene.cue_instances = {{5, 10}};
    comp.push_back(container("scns", {leaf("scnh", uint16_t{1}), leaf("scnd", scene)}));

    fev.music_data.items.push_back(container("comp", std::move(comp)));
    return fev;
}

bool has(const std::string& text, const std::string& what) {
    return text.find(what) != std::string::npos;
}

} // namespace

TEST(FdpMusic, ModelResolvesSegmentFilesThroughTheSampleMap) {
    FdpMusic m = fdp_music_model(music_fev());
    ASSERT_TRUE(m.present);
    ASSERT_EQ(m.segments.size(), 2u);
    EXPECT_EQ(m.segments[0].files, (std::vector<std::string>{"music/a.wav", "music/b.wav"}));
    EXPECT_EQ(m.segments[1].files, (std::vector<std::string>{"music/b.wav"}));
    EXPECT_EQ(m.segments[0].play_mode, FevSamplePlaybackMode::SHUFFLED);
    ASSERT_EQ(m.links.size(), 2u);
    ASSERT_EQ(m.links[1].condition.size(), 1u);
    EXPECT_TRUE(m.links[1].condition[0].is_parameter);
    EXPECT_EQ(m.links_from.at(1), (std::vector<uint32_t>{31, 30}));
    ASSERT_EQ(m.themes.size(), 1u);
    ASSERT_EQ(m.themes[0].start_conditions.size(), 1u);
}

TEST(FdpMusic, SharedFileTakesTheShortestSegmentLength) {
    auto files = fdp_music_files(music_fev());
    ASSERT_EQ(files.size(), 2u);
    EXPECT_EQ(files[0].filename, "music/a.wav");
    EXPECT_FLOAT_EQ(files[0].length_seconds, 8.0f);
    EXPECT_EQ(files[1].filename, "music/b.wav");
    EXPECT_EQ(files[1].bank_sample_index, 1u);
    EXPECT_FLOAT_EQ(files[1].length_seconds, 4.0f);   // also in the 4 s segment 2
}

TEST(FdpMusic, LongestFileStaysClearOfTheNextBeat) {
    // At its longest, a file must give the same length measured and as Designer notes it.
    for (double bpm : {60.0, 90.0, 97.5, 120.0, 124.0, 145.0, 174.0, 240.0})
        for (int beats : {1, 7, 112, 243, 500, 1333, 2600}) {
            FdpMusicFile f;
            f.beats_per_minute = static_cast<float>(bpm);
            f.length_seconds = static_cast<float>(beats * 60.0 / bpm);
            for (uint32_t rate : {22050u, 44100u, 48000u}) {
                const double seconds = std::floor(f.max_seconds() * rate) / rate;
                for (bool noted : {false, true})
                    EXPECT_NEAR(fdp_segment_seconds(seconds, bpm, noted), f.length_seconds, 1e-3)
                        << bpm << " bpm, " << beats << " beats, " << rate << " Hz, noted " << noted;
            }
        }
}

TEST(FdpWrite, CountsPointsDesignerWouldRound) {
    FevFile fev = music_fev();
    FevEvent e;
    e.event_type = FevEventType::COMPLEX;
    e.name = "Curve";
    FevEventParameter prm;
    prm.name = "(distance)";
    prm.maximum_value = 1.0f;
    prm.envelope_count = 1;
    e.parameters.push_back(prm);
    FevLayer layer;
    FevEffectEnvelope env;
    env.name = "Volume";
    env.control_parameter_index = 0;
    env.points = {{0.0f, 1.0f}, {0.10224215f, 0.5f}, {0.102242f, 0.5f}, {1.0f, 0.0f}};
    layer.effect_envelopes.push_back(env);
    e.layers.push_back(layer);
    FevEventGroup g;
    g.name = "Root";
    g.events.push_back(e);
    fev.event_groups.push_back(g);
    FdpWriteReport report;
    fdp_write(fev, {}, &report);
    EXPECT_EQ(report.points_rounded_on_save, 1u);
}

TEST(FdpMusic, FindsLengthsThatChangeWhenDesignerSaves) {
    // Nexus_Tower_Paradox_Drone as first exported: one sample under 56.25 s, which measures
    // as 112 beats but is noted as 56.25 and then rounds to 113.
    EXPECT_DOUBLE_EQ(fdp_segment_seconds(2699999 / 48000.0, 120, false), 56.0);
    EXPECT_DOUBLE_EQ(fdp_segment_seconds(2699999 / 48000.0, 120, true), 56.5);

    const auto fev = music_fev();  // segments of 8 s and 4 s; b.wav is in both
    const float bpm = fdp_music_model(fev).segments[0].sgmd.beats_per_minute;
    const double half = 30.0 / bpm;
    EXPECT_TRUE(fdp_music_length_problems(fev, {{"music/a.wav", 8.0}, {"music/b.wav", 4.0}}).empty());
    auto p = fdp_music_length_problems(fev, {{"music/a.wav", 8.0 + half - 1e-6}, {"music/b.wav", 4.0}});
    ASSERT_EQ(p.size(), 1u);
    EXPECT_NE(p[0].find("once the project is saved"), std::string::npos) << p[0];
    p = fdp_music_length_problems(fev, {{"music/a.wav", 8.0}, {"music/b.wav", 4.0 + half * 1.5}});
    ASSERT_EQ(p.size(), 1u);
    EXPECT_NE(p[0].find("segment 2"), std::string::npos) << p[0];
}

TEST(FdpMusic, UnnamedFilesSortWhereTheirSamplesSit) {
    // Older FEVs have no smpf: names are made up so that path order (Designer 4.32's
    // bank order) keeps each sample's index.
    FevFile fev = music_fev();
    auto& comp = std::get<std::vector<FevMusicDataItem>>(fev.music_data.items[0].chunks[0].body);
    auto& sgms = std::get<std::vector<FevMusicDataItem>>(comp[5].chunks[0].body);
    sgms.pop_back();   // the smpf
    FevSoundDefinition sd;
    FevWaveform wf;
    FevWavetableParams wp;
    wp.filename = "music/Intro.wav";
    wp.bank_name = "music_bank";
    wp.bank_sample_index = 0;
    wf.params = wp;
    sd.waveforms.push_back(wf);
    fev.sound_definitions.push_back(sd);
    FdpMusic m = fdp_music_model(fev);
    EXPECT_EQ(m.unnamed_files, 2u);
    EXPECT_EQ(m.segments[0].files, (std::vector<std::string>{"music/Intro.wav", "music/Intro_sample_0001.wav"}));
    EXPECT_EQ(m.segments[1].files, (std::vector<std::string>{"music/Intro_sample_0001.wav"}));
}

TEST(FdpMusic, BadSampleMapThrows) {
    FevFile fev = music_fev();
    auto& comp = std::get<std::vector<FevMusicDataItem>>(fev.music_data.items[0].chunks[0].body);
    auto& sgms = std::get<std::vector<FevMusicDataItem>>(comp[5].chunks[0].body);
    auto& smpf = std::get<std::vector<FevMusicDataItem>>(sgms[3].chunks[0].body);
    std::get<FevMdSmpm>(smpf[1].chunks[0].body).entries.push_back({2, 5, 0});   // segment 2 has one file
    EXPECT_THROW(fdp_music_model(fev), FevError);
}

TEST(FdpWrite, SegmentsRunAlongTheirLinks) {
    // A late-added intro (segment 9) starts the theme: 9 -> 4 -> {2 -> 4, 7}; segment 1
    // is linked from nowhere. 2 and 7 play the same file, 1 plays none.
    FevFile fev = music_fev();
    auto& comp = std::get<std::vector<FevMusicDataItem>>(fev.music_data.items[0].chunks[0].body);
    std::vector<FevMusicDataItem> lnks = {leaf("lnkh", uint16_t{4})};
    uint32_t id = 30;
    for (uint32_t end : {4u, 2u, 7u, 4u}) {
        FevMdLnkd l;
        l.link_id = id++;
        l.end_segment_id = end;
        lnks.push_back(container("lnk ", {leaf("lnkd", l), container("cond", {})}));
    }
    lnks.push_back(leaf("lfsh", uint16_t{3}));
    auto from = [&](uint32_t seg, std::vector<uint32_t> ids) {
        FevMdLfsd f;
        f.from_segment_id = seg;
        f.link_ids = std::move(ids);
        lnks.push_back(leaf("lfsd", f));
    };
    from(9, {30});
    from(4, {31, 32});
    from(2, {33});
    FevMdStr names;
    names.names = {"music/end.wav", "music/intro.wav", "music/loop.wav"};
    FevMdSmpm map;
    map.entries = {{2, 0, 0}, {4, 0, 2}, {7, 0, 0}, {9, 0, 1}};
    for (auto& item : comp) {
        auto& body = item.chunks[0].body;
        if (item.chunks[0].type == "lnks") body = lnks;
        if (item.chunks[0].type == "sgms")
            body = std::vector<FevMusicDataItem>{
                leaf("sgmh", uint16_t{5}),
                segment(1, 10, 4.0f, {}),
                segment(2, 10, 4.0f, {{"music_bank", 0}}),
                segment(4, 10, 4.0f, {{"music_bank", 2}}),
                segment(7, 10, 4.0f, {{"music_bank", 0}}),
                segment(9, 10, 4.0f, {{"music_bank", 1}}),
                container("smpf", {leaf("str ", names), leaf("smpm", map)}),
            };
        if (item.chunks[0].type == "thms") {
            auto& thm = std::get<std::vector<FevMusicDataItem>>(body)[1];
            auto& parts = std::get<std::vector<FevMusicDataItem>>(thm.chunks[0].body);
            std::get<FevMdThmd>(parts[0].chunks[0].body).start_sequence_ids = {9};
        }
    }
    std::string fdp = fdp_write(fev);
    auto at = [&](int seg, const std::string& pos) {
        return has(fdp, "<SegmentItem SegmentID=\"" + std::to_string(seg) + "\">\n<Theme>10</Theme>\n<Position>" + pos + "<");
    };
    EXPECT_TRUE(at(9, "40, 60"));
    EXPECT_TRUE(at(4, "200, 60"));
    EXPECT_TRUE(at(2, "360, 60"));
    EXPECT_TRUE(at(7, "360, 120"));
    EXPECT_TRUE(at(1, "40, 180"));
    EXPECT_TRUE(has(fdp, "<Name>intro</Name>"));
    EXPECT_TRUE(has(fdp, "<Name>end [2]</Name>"));
    EXPECT_TRUE(has(fdp, "<Name>end [7]</Name>"));
    EXPECT_TRUE(has(fdp, "<Name>segment 1</Name>"));
}

TEST(FdpWrite, CompositionCarriesTheMusicSettings) {
    std::string fdp = fdp_write(music_fev());
    EXPECT_TRUE(has(fdp, "<_PC_buildinteractivemusic>Yes</_PC_buildinteractivemusic>"));
    EXPECT_TRUE(has(fdp, "<BaseVolume>0.5</BaseVolume>"));
    EXPECT_TRUE(has(fdp, "<BaseReverbLevel>0.25</BaseReverbLevel>"));
    EXPECT_TRUE(has(fdp, "<Cue ID=\"5\">\n<Name>Battle</Name>"));
    EXPECT_TRUE(has(fdp, "<Parameter ID=\"7\">\n<Name>Intensity</Name>"));
    // Link 31 is listed first from segment 1, so it gets the higher weight.
    EXPECT_TRUE(has(fdp, "<ExtLink ID=\"31\" StartSegmentID=\"1\" EndSegmentID=\"2\">\n<Weight>0</Weight>"));
    EXPECT_TRUE(has(fdp, "<ExtLink ID=\"30\" StartSegmentID=\"1\" EndSegmentID=\"1\">\n<Weight>-1</Weight>"));
    EXPECT_TRUE(has(fdp, "<Test>5</Test>\n<Negated>1</Negated>\n<FirstArgument>3.3</FirstArgument>\n"
                         "<SecondArgument>6.6</SecondArgument>"));
    EXPECT_TRUE(has(fdp, "<end>0</end>\n<bar>1</bar>\n<beat>0</beat>"));
    EXPECT_TRUE(has(fdp, "<Filename>music/a.wav</Filename>\n<Filename>music/b.wav</Filename>"));
    EXPECT_TRUE(has(fdp, "<StepSequence>84</StepSequence>\n<SamplePlayMode>3</SamplePlayMode>"));
    EXPECT_TRUE(has(fdp, "<StartMode>1</StartMode>\n<TransitionStyle>2</TransitionStyle>\n<SyncStyle>1</SyncStyle>"));
    EXPECT_TRUE(has(fdp, "<StartSegment SegmentID=\"1\">\n<Weight>0</Weight>\n<Condition>\n<MusicStateCondition>\n"
                         "<Test>1</Test>\n<TargetTheme>0</TargetTheme>\n<TargetCue>5</TargetCue>"));
    EXPECT_FALSE(has(fdp, "<StopSegments>"));   // Designer leaves it out when empty
    EXPECT_TRUE(has(fdp, "<CueSheet>5, 10</CueSheet>"));
    EXPECT_TRUE(has(fdp, "<Timeline ID=\"3\">"));
    EXPECT_TRUE(has(fdp, "<SegmentItem SegmentID=\"2\">\n<Theme>10</Theme>"));
    // The theme is named after its cue, the segments after the files they play.
    EXPECT_TRUE(has(fdp, "<Theme ID=\"10\">\n<Name>Battle</Name>"));
    EXPECT_TRUE(has(fdp, "<Name>a (+1)</Name>"));
    EXPECT_TRUE(has(fdp, "<Name>b</Name>"));
    // The music files are in their bank, in FSB sample order.
    auto a = fdp.find("<filename>music/a.wav</filename>");
    auto b = fdp.find("<filename>music/b.wav</filename>");
    ASSERT_NE(a, std::string::npos);
    ASSERT_NE(b, std::string::npos);
    EXPECT_LT(a, b);
}

TEST(FdpWrite, NoMusicMeansNoComposition) {
    FevFile fev = music_fev();
    fev.music_data.items[0].chunks[0].body = std::vector<FevMusicDataItem>{};
    std::string fdp = fdp_write(fev);
    EXPECT_FALSE(has(fdp, "<Composition>"));
    EXPECT_TRUE(has(fdp, "<_PC_buildinteractivemusic>No</_PC_buildinteractivemusic>"));
}

TEST(FdpWrite, RefusesRiffAndNewerVersions) {
    FevFile fev = music_fev();
    fev.version = 0x00450000;
    EXPECT_THROW(fdp_write(fev), FevError);
}

TEST(FdpWrite, ReportsA3DMaxDistanceBelowTheMin) {
    FevFile fev = music_fev();
    FevEventGroup g;
    g.name = "g";
    FevEvent ev;
    ev.name = "e";
    ev.threed_flags.raw[0] = 0x10;           // 3D
    ev.threed_flags.raw[2] = 0x18;           // world relative, log rolloff
    ev.threed_min_distance = 50.0f;
    ev.threed_max_distance = 0.0f;
    ev.layers.emplace_back();
    g.events.push_back(ev);
    fev.event_groups.push_back(g);
    FdpWriteReport rep;
    std::string fdp = fdp_write(fev, {}, &rep);
    EXPECT_TRUE(has(fdp, "<mindistance>50</mindistance>\n<maxdistance>50</maxdistance>"));
    ASSERT_EQ(rep.changed.size(), 1u);
    EXPECT_TRUE(has(rep.changed[0], "g/e: 3D max distance 0"));
}

TEST(FdpWrite, ReverbDefinitionKeepsThePcSettings) {
    FevFile fev = music_fev();
    FevReverbDefinition r;
    r.name = "Cave";
    r.environment = 8;
    r.room = -1000;
    r.room_hf = -476;
    r.decay_time = 4.32f;
    r.reflections_delay = 0.02f;
    r.hf_reference = 5000.0f;
    fev.reverb_definitions.push_back(r);
    std::string fdp = fdp_write(fev);
    EXPECT_TRUE(has(fdp, "<reverbdef>\n<name>Cave</name>"));
    EXPECT_TRUE(has(fdp, "<_PC_environment>8</_PC_environment>\n<_PC_room>-1000</_PC_room>\n<_PC_room_hf>-476</_PC_room_hf>"));
    EXPECT_TRUE(has(fdp, "<_PC_decay_time>4.32</_PC_decay_time>"));
    EXPECT_TRUE(has(fdp, "<_PC_reflect_delay>0.02</_PC_reflect_delay>"));
}

TEST(FdpWrite, OscillatorsAndSpeakerLevels) {
    FevFile fev = music_fev();
    fev.sound_definition_configs.push_back(fev_new_definition_config(fev.version));
    fev.sound_definitions.push_back({"/tones", -1, 0, {fev_new_oscillator(FevOscillatorType::SAW_DOWN, 440), fev_new_programmer_sound()}});
    FevEventGroup g;
    g.name = "g";
    FevEvent e = fev_new_event("e", fev.version);
    fev_insert_parameter(e, 0, fev_new_parameter("p"));
    for (const auto& t : fev_effect_types())
        if (std::string(t.name) == "Speaker Level") fev_insert_effect(e, 0, 0, fev_new_effect(t, 0));
    g.events.push_back(e);
    fev.event_groups.push_back(g);
    const std::string fdp = fdp_write(fev);
    EXPECT_TRUE(has(fdp, "<oscillator>\n<type>Saw down</type>\n<frequency>440</frequency>"));
    EXPECT_TRUE(has(fdp, "<programmer>\n<weight>100</weight>"));
    EXPECT_TRUE(has(fdp, "<exflags>768</exflags>"));
    EXPECT_TRUE(has(fdp, "<exflags>12288</exflags>"));
}

TEST(FdpWrite, WritesTheProjectLanguages) {
    std::string def = fdp_write(music_fev());
    EXPECT_TRUE(has(def, "<primarylanguage>default</primarylanguage>"));
    EXPECT_TRUE(has(def, "<language>default</language>"));

    FdpWriteOptions opt;
    opt.languages = {"Danish", "Dutch", "English"};
    opt.primary_language = 2;
    std::string fdp = fdp_write(music_fev(), opt);
    EXPECT_TRUE(has(fdp, "<currentlanguage>English</currentlanguage>"));
    EXPECT_TRUE(has(fdp, "<primarylanguage>English</primarylanguage>"));
    EXPECT_TRUE(has(fdp, "<language>Danish</language>\n<language>Dutch</language>\n<language>English</language>"));
    EXPECT_FALSE(has(fdp, "<language>default</language>"));
}
