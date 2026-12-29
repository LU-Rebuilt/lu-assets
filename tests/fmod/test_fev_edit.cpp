// Creating, deleting and moving objects of FMOD projects. With LU_CLIENT_DIR or LU_FEV_DIR set,
// every project below them is also taken apart and built again from new objects: the result has
// to be the same file, byte for byte.

#include "fmod/diff/fmod_diff.h"
#include "fmod/fev/fev_edit.h"
#include "fmod/fev/fev_reader.h"
#include "fmod/fev/fev_writer.h"
#include "fmod/fsb/fsb_reader.h"
#include "fmod/fsb/fsb_swap.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <set>

using namespace lu::assets;

namespace {

uint32_t word(const uint8_t (&r)[4]) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = v << 8 | r[i];
    return v;
}
void set_word(uint8_t (&r)[4], uint32_t v) { for (int i = 0; i < 4; ++i) r[i] = uint8_t(v >> (8 * i)); }

std::array<uint8_t, 16> guid(const FevEvent& e) {
    std::array<uint8_t, 16> g;
    std::copy(std::begin(e.guid), std::end(e.guid), g.begin());
    return g;
}

const FevEffectType& effect_type(const std::string& name) {
    for (const auto& t : fev_effect_types())
        if (name == t.name) return t;
    throw std::runtime_error("no effect " + name);
}

struct Seen { size_t events = 0, simple = 0, layers = 0, parameters = 0, sounds = 0, definitions = 0, waveforms = 0, silences = 0, off = 0; std::map<std::string, size_t> effects; };

FevEventParameter again(const FevEventParameter& o) {
    auto p = fev_new_parameter(o.name);
    p.minimum_value = o.minimum_value;
    p.maximum_value = o.maximum_value;
    p.velocity = o.velocity;
    p.seek_speed = o.seek_speed;
    p.sustain_points = o.sustain_points;
    set_word(p.flags.raw, word(o.flags.raw) & 0x4e);  // Designer's settings
    return p;
}

FevSoundInstance again(const FevSoundInstance& o, uint16_t definition) {
    auto s = fev_new_sound(definition);
    s.start_position = o.start_position;
    s.length = o.length;
    s.start_mode = o.start_mode;
    s.loop_mode = o.loop_mode;
    s.loop_count = o.loop_count;
    if (o.autopitch_enabled == FevAutopitchEnabled::YES) s.autopitch_enabled = o.autopitch_enabled;
    s.autopitch_reference = o.autopitch_reference;
    s.autopitch_at_min = o.autopitch_at_min;
    s.fine_tune = o.fine_tune;
    s.volume = o.volume;
    s.fade_in_type = o.fade_in_type;
    s.fade_out_type = o.fade_out_type;
    return s;
}

// A new event with the settings of another one, made in the order a person would.
FevEvent again(const FevEvent& o, uint32_t version, Seen& seen) {
    const bool simple = o.event_type == FevEventType::SIMPLE;
    FevEvent e = simple ? fev_new_simple_event(o.name, o.layers[0].sound_instances[0].sound_definition_index, version) : fev_new_event(o.name, version);
    ++seen.events;
    seen.simple += simple;
    fev_set_guid(e, guid(o));
    e.volume = o.volume;
    e.pitch = o.pitch;
    e.pitch_randomization = o.pitch_randomization;
    e.volume_randomization = o.volume_randomization;
    e.priority = o.priority;
    e.max_playbacks = o.max_playbacks;
    e.max_playbacks_behavior = o.max_playbacks_behavior;
    set_word(e.threed_flags.raw, word(o.threed_flags.raw) & 0x443c0018);
    set_word(e.event_flags.raw, word(o.event_flags.raw) & 0xc0080000);
    e.threed_min_distance = o.threed_min_distance;
    e.threed_max_distance = o.threed_max_distance;
    e.auto_distance_filtering = o.auto_distance_filtering;
    e.distance_filter_centre_freq = o.distance_filter_centre_freq;
    e.speaker_l = o.speaker_l; e.speaker_r = o.speaker_r; e.speaker_c = o.speaker_c; e.speaker_lfe = o.speaker_lfe;
    e.speaker_lr = o.speaker_lr; e.speaker_rr = o.speaker_rr; e.speaker_ls = o.speaker_ls; e.speaker_rs = o.speaker_rs;
    e.threed_cone_inside_angle = o.threed_cone_inside_angle;
    e.threed_cone_outside_angle = o.threed_cone_outside_angle;
    e.threed_cone_outside_volume = o.threed_cone_outside_volume;
    e.threed_doppler_factor = o.threed_doppler_factor;
    e.fade_in_time = o.fade_in_time;
    e.fade_out_time = o.fade_out_time;
    e.category = o.category;
    if (simple) {
        e.layers[0].sound_instances[0] = again(o.layers[0].sound_instances[0], o.layers[0].sound_instances[0].sound_definition_index);
        fev_tidy_event(e);
        ++seen.sounds;
        return e;
    }
    fev_remove_layer(e, 0);
    for (size_t i = 0; i < o.parameters.size(); ++i, ++seen.parameters) fev_insert_parameter(e, i, again(o.parameters[i]));
    if (const int p = fev_primary(o); p >= 0) fev_set_primary(e, size_t(p));
    for (size_t i = 0; i < o.layers.size(); ++i, ++seen.layers) {
        const auto& from = o.layers[i];
        auto l = fev_new_layer(e);
        l.priority = from.priority;
        l.control_parameter_index = from.control_parameter_index;
        l.layer_flags[0] = from.layer_flags[0];
        for (const auto& s : from.sound_instances) l.sound_instances.push_back(again(s, s.sound_definition_index));
        seen.sounds += from.sound_instances.size();
        fev_insert_layer(e, i, l);
        for (size_t k = 0; k < from.effect_envelopes.size(); ++k) {
            const auto& v = from.effect_envelopes[k];
            if (v.parent_envelope_index >= 0) continue;
            const auto parts = fev_effect_envelopes(from, k);
            const std::string name = fev_effect_name(v, from.effect_envelopes);
            ++seen.effects[name];
            const auto& types = fev_effect_types();
            const auto type = std::find_if(types.begin(), types.end(), [&](const auto& t) { return name == t.name; });
            if (type == types.end()) { ADD_FAILURE() << "no type " << name; continue; }
            auto made = fev_new_effect(*type, v.control_parameter_index);
            EXPECT_EQ(made.size(), parts.size()) << name;
            for (size_t x = 0; x < std::min(made.size(), parts.size()); ++x) {
                made[x].points = from.effect_envelopes[parts[x]].points;
                made[x].control_parameter_index = from.effect_envelopes[parts[x]].control_parameter_index;
                if (from.effect_envelopes[parts[x]].envelope_flags & 1) made[x].envelope_flags |= 1;
            }
            fev_insert_effect(e, i, e.layers[i].effect_envelopes.size(), std::move(made));
        }
    }
    e.user_properties = o.user_properties;
    fev_tidy_event(e);
    // Curves switched off for the PC are counted in the file, but not in it.
    for (size_t i = 0; i < o.parameters.size(); ++i)
        if (o.parameters[i].envelope_count > e.parameters[i].envelope_count) {
            ++seen.off;
            e.parameters[i].envelope_count = o.parameters[i].envelope_count;
        }
    return e;
}

FevSoundDefinitionConfig again(const FevSoundDefinitionConfig& o, uint32_t version) {
    auto c = fev_new_definition_config(version);
    c.play_mode = o.play_mode;
    c.spawn_time_min = o.spawn_time_min;
    c.spawn_time_max = o.spawn_time_max;
    c.maximum_spawned_sounds = o.maximum_spawned_sounds;
    c.spawn_count = o.spawn_count;
    c.volume = o.volume;
    c.volume_randomization = o.volume_randomization;
    c.pitch = o.pitch;
    c.pitch_randomization = o.pitch_randomization;
    c.pitch_randomization_behavior = o.pitch_randomization_behavior;
    c.threed_position_randomization = o.threed_position_randomization;
    c.position_randomization_min = o.position_randomization_min;
    c.trigger_delay_min = o.trigger_delay_min;
    c.trigger_delay_max = o.trigger_delay_max;
    return c;
}

FevSoundDefinition again(const FevSoundDefinition& o, Seen& seen) {
    FevSoundDefinition d;
    d.name = o.name;
    ++seen.definitions;
    for (const auto& w : o.waveforms) {
        const auto* t = std::get_if<FevWavetableParams>(&w.params);
        ++(t ? seen.waveforms : seen.silences);
        d.waveforms.push_back(t ? fev_new_waveform(t->filename, t->bank_name, t->bank_sample_index, t->length_ms) : fev_new_silence());
        d.waveforms.back().weight = w.weight;
    }
    return d;
}

std::string folder(const std::string& name) { return name.substr(0, name.rfind('/') + 1); }

std::vector<FevEventGroup*> groups(FevFile& f) {
    std::vector<FevEventGroup*> all;
    std::function<void(std::vector<FevEventGroup>&)> walk = [&](auto& list) { for (auto& g : list) { all.push_back(&g); walk(g.subgroups); } };
    walk(f.event_groups);
    return all;
}

std::vector<std::filesystem::path> projects() {
    std::vector<std::filesystem::path> all;
    for (const char* name : {"LU_CLIENT_DIR", "LU_FEV_DIR"})
        if (const char* dir = std::getenv(name))
            for (const auto& f : std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied)) {
                std::string e = f.path().extension().string();
                for (char& c : e) c = char(std::tolower(uint8_t(c)));
                if (f.is_regular_file() && e == ".fev") all.push_back(f.path());
            }
    std::sort(all.begin(), all.end());
    return all;
}

std::vector<uint8_t> read(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// ── a project of its own ────────────────────────────────────────────────────

FevFile sample(uint32_t version = 0x00400000) {
    FevFile f;
    f.version = version;
    f.project_name = "Test";
    for (uint32_t t = 0; t <= 0x20; ++t) f.manifest.push_back({static_cast<FevManifestType>(t), 0});
    f.root_category.name = "master";
    f.root_category.subcategories.push_back(fev_new_category("SFX"));
    f.root_category.subcategories[0].subcategories.push_back(fev_new_category("Animals"));
    f.banks.push_back(fev_new_bank("Bank", FevBankLoadMode::LOAD_INTO_MEMORY, f));
    for (const char* name : {"/a/One", "/a/Two", "/c/Three", "/Four"})
        fev_insert_definition(f, {name, -1, 0, {fev_new_waveform(std::string("sounds/") + name[1] + ".wav", "Bank", uint32_t(f.sound_definitions.size()), 1000)}},
                              fev_new_definition_config(version));
    FevEventGroup g;
    g.name = "Group";
    for (uint16_t i = 0; i < 4; ++i) g.events.push_back(fev_new_simple_event("Event" + std::to_string(i), i, version));
    FevEvent e = fev_new_event("Track", version);
    fev_insert_parameter(e, 0, fev_new_parameter("(distance)"));
    fev_insert_parameter(e, 1, fev_new_parameter("speed"));
    e.layers[0].sound_instances.push_back(fev_new_sound(2));
    fev_insert_effect(e, 0, 0, fev_new_effect(effect_type("Occlusion"), 0));
    fev_insert_effect(e, 0, 2, fev_new_effect(effect_type("Volume"), 1));
    g.events.push_back(e);
    f.event_groups.push_back(g);
    fev_finish_edit(f, FevFile{});
    const auto counts = fev_manifest_counts(f);
    for (auto& m : f.manifest) m.value = counts.at(m.type);
    return f;
}

std::string plays(const FevFile& f, const FevSoundInstance& s) { return f.sound_definitions.at(s.sound_definition_index).name; }

} // namespace

TEST(FevEdit, CountsAreRight) {
    const auto before = sample();
    auto f = before;
    fev_insert_definition(f, {"/b/New", -1, 0, {fev_new_silence()}}, fev_new_definition_config(f.version));
    f.event_groups[0].events.push_back(fev_new_simple_event("New", 2, f.version));
    f.event_groups[0].events.push_back(f.event_groups[0].events[4]);
    f.event_groups[0].events.back().user_properties.push_back({"key", FevUserPropertyType::STRING, std::string("value")});
    fev_finish_edit(f, before);
    const auto counts = fev_manifest_counts(f);
    for (const auto& m : f.manifest) EXPECT_EQ(m.value, counts.at(m.type)) << int(m.type);
    EXPECT_EQ(fev_write(fev_parse(fev_write(f))), fev_write(f));
    EXPECT_EQ(f.sound_definition_configs.size(), 1u);  // all the same
}

TEST(FevEdit, DefinitionsGoWhereDesignerPutsThem) {
    const std::vector<std::string> names = {"/a/One", "/a/Two", "/c/Three", "/Four"};
    EXPECT_EQ(fev_definition_place(names, "/a/New"), 2u);
    EXPECT_EQ(fev_definition_place(names, "/b/New"), 2u);
    EXPECT_EQ(fev_definition_place(names, "/A/New"), 0u);
    EXPECT_EQ(fev_definition_place(names, "/d/New"), 3u);
    EXPECT_EQ(fev_definition_place(names, "/New"), 4u);
    EXPECT_EQ(fev_definition_place(names, "/a/x/New"), 0u);  // folders come before definitions
    EXPECT_EQ(fev_definition_place(names, "/b/x/New"), 2u);
    EXPECT_EQ(fev_definition_place({}, "/a/b/New"), 0u);
}

TEST(FevEdit, SoundsStillPlayTheSame) {
    auto f = sample();
    const auto check = [&] {
        const auto& ev = f.event_groups[0].events;
        const char* names[] = {"/a/One", "/a/Two", "/c/Three", "/Four"};
        for (size_t i = 0; i < 4; ++i) EXPECT_EQ(plays(f, ev[i].layers[0].sound_instances.at(0)), names[i]);
        EXPECT_EQ(plays(f, ev[4].layers[0].sound_instances.at(0)), "/c/Three");
    };
    const auto before = fev_write(f);
    const size_t at = fev_insert_definition(f, {"/b/New", -1, 0, {fev_new_silence()}}, fev_new_definition_config(f.version));
    EXPECT_EQ(at, 2u);
    check();
    fev_remove_definition(f, at);
    check();
    fev_finish_edit(f, fev_parse(before));
    EXPECT_EQ(fev_write(f), before);

    fev_rename_definitions(f, {{0, "/z/One"}, {3, "/a/Four"}});
    EXPECT_EQ(f.sound_definitions[0].name, "/a/Two");
    EXPECT_EQ(f.sound_definitions[1].name, "/a/Four");
    EXPECT_EQ(f.sound_definitions[3].name, "/z/One");
    EXPECT_EQ(plays(f, f.event_groups[0].events[0].layers[0].sound_instances[0]), "/z/One");
    EXPECT_EQ(plays(f, f.event_groups[0].events[3].layers[0].sound_instances[0]), "/a/Four");
}

TEST(FevEdit, RemovingAUsedDefinitionTakesItsSounds) {
    auto f = sample();
    fev_remove_definition(f, 2);
    const auto& ev = f.event_groups[0].events;
    EXPECT_EQ(ev[2].event_type, FevEventType::COMPLEX);  // no sound: not a simple one
    EXPECT_TRUE(ev[2].layers[0].sound_instances.empty());
    EXPECT_TRUE(ev[4].layers[0].sound_instances.empty());
    EXPECT_EQ(plays(f, ev[3].layers[0].sound_instances[0]), "/Four");
    EXPECT_EQ(fev_write(fev_parse(fev_write(f))), fev_write(f));
}

TEST(FevEdit, SimpleAndNot) {
    FevEvent e = fev_new_simple_event("x", 3, 0x400000);
    EXPECT_EQ(e.event_type, FevEventType::SIMPLE);
    EXPECT_EQ(e.layers[0].sound_instances[0].fade_out_length, 0);
    const FevEvent was = e;
    e.user_properties.push_back({"key", FevUserPropertyType::STRING, std::string("value")});
    fev_tidy_event(e);
    EXPECT_EQ(e.event_type, FevEventType::COMPLEX);
    EXPECT_EQ(e.layers[0].sound_instances[0].fade_out_length, -1);
    EXPECT_EQ(e.layers[0].layer_flags[0], 2);
    e.user_properties.clear();
    fev_tidy_event(e);
    EXPECT_EQ(e.event_type, FevEventType::SIMPLE);
    EXPECT_EQ(e.layers[0].layer_flags[0], was.layers[0].layer_flags[0]);
    EXPECT_EQ(e.layers[0].sound_instances[0].fade_out_length, 0);
}

TEST(FevEdit, SoundsOverEachOtherFade) {
    FevLayer l;
    for (const auto& [from, length] : {std::pair{0.0f, 0.541083f}, {0.496044f, 0.503956f}, {0.6f, 0.1f}}) {
        l.sound_instances.push_back(fev_new_sound(0));
        l.sound_instances.back().start_position = from;
        l.sound_instances.back().length = length;
    }
    fev_set_fades(l);
    const auto& s = l.sound_instances;
    EXPECT_EQ(s[0].fade_in_length, -1);
    EXPECT_EQ(s[0].fade_out_length, 0.0832386166f);  // as in the client's Submarine_Hit
    EXPECT_EQ(s[1].fade_in_length, 0.0893708989f);
    EXPECT_EQ(s[1].fade_out_length, -1);
    EXPECT_EQ(s[2].fade_in_length, -1);  // lies inside
    EXPECT_EQ(s[2].fade_out_length, -1);
}

TEST(FevEdit, ParametersKeepWhatFollowsThem) {
    auto f = sample();
    FevEvent& e = f.event_groups[0].events[4];
    EXPECT_EQ(e.parameters[0].envelope_count, 2u);
    EXPECT_EQ(e.parameters[1].envelope_count, 1u);
    fev_insert_parameter(e, 0, fev_new_parameter("new"));
    EXPECT_EQ(fev_primary(e), 1);
    EXPECT_EQ(e.layers[0].control_parameter_index, 1);
    EXPECT_EQ(e.layers[0].effect_envelopes[2].control_parameter_index, 2);
    fev_move_parameter(e, 1, 2);
    EXPECT_EQ(fev_primary(e), 2);
    EXPECT_EQ(e.layers[0].control_parameter_index, 2);
    EXPECT_EQ(e.layers[0].effect_envelopes[2].control_parameter_index, 1);
    fev_remove_parameter(e, 2);  // the distance, with the occlusion
    EXPECT_EQ(e.layers[0].effect_envelopes.size(), 1u);
    EXPECT_EQ(e.layers[0].control_parameter_index, 0);
    EXPECT_EQ(fev_primary(e), 0);
    EXPECT_EQ(e.parameters[1].envelope_count, 1u);
}

TEST(FevEdit, EffectsStayTogether) {
    auto f = sample();
    FevEvent& e = f.event_groups[0].events[4];
    auto& all = e.layers[0].effect_envelopes;
    fev_insert_effect(e, 0, 0, fev_new_effect(effect_type("FMOD Lowpass Simple"), 0));
    EXPECT_EQ(all[2].parent_envelope_index, 1);
    EXPECT_EQ(e.parameters[0].envelope_count, 3u);
    const auto taken = fev_take_effect(e, 0, 2);
    ASSERT_EQ(taken.size(), 2u);
    EXPECT_EQ(taken[1].parent_envelope_index, 0);
    ASSERT_EQ(all.size(), 2u);
    EXPECT_EQ(e.parameters[0].envelope_count, 1u);
    fev_insert_effect(e, 0, 2, taken);
    EXPECT_EQ(all[3].parent_envelope_index, 2);
    fev_set_effect_parameter(e, 0, 3, 1);
    EXPECT_EQ(e.parameters[0].envelope_count, 2u);
    EXPECT_EQ(e.parameters[1].envelope_count, 2u);
    fev_remove_layer(e, 0);
    EXPECT_EQ(e.parameters[0].envelope_count, 0u);
}

TEST(FevEdit, CategoriesAndSamples) {
    auto f = sample();
    f.event_groups[0].events[0].category = "SFX/Animals";
    f.event_groups[0].events[1].category = "SFX";
    f.event_groups[0].events[2].category = "SFX2";
    fev_replace_category(f, "SFX", "Sounds");
    EXPECT_EQ(f.event_groups[0].events[0].category, "Sounds/Animals");
    EXPECT_EQ(f.event_groups[0].events[1].category, "Sounds");
    EXPECT_EQ(f.event_groups[0].events[2].category, "SFX2");
    fev_sample_inserted(f, "bank", 1);
    EXPECT_EQ(std::get<FevWavetableParams>(f.sound_definitions[0].waveforms[0].params).bank_sample_index, 0u);
    EXPECT_EQ(std::get<FevWavetableParams>(f.sound_definitions[1].waveforms[0].params).bank_sample_index, 2u);
    fev_sample_removed(f, "BANK", 1);
    EXPECT_EQ(std::get<FevWavetableParams>(f.sound_definitions[1].waveforms[0].params).bank_sample_index, 1u);
    const std::vector<std::string> files = {"a/b.wav", "a\\d.wav", "", "b/a.wav"};
    EXPECT_EQ(fev_sample_place(files, "a/c.wav"), 1u);
    EXPECT_EQ(fev_sample_place(files, "a/e.wav"), 3u);
    EXPECT_EQ(fev_sample_place(files, "c.wav"), 4u);
}

TEST(FsbBuild, SamplesOfItsOwn) {
    std::vector<int16_t> tone(5000, 1000);
    std::vector<FsbSampleReplacement> samples;
    std::vector<std::string> files = {"x/a_name_that_is_longer_than_29_characters.wav", "x/b.wav"};
    for (const auto& f : files) {
        const auto s = fsb_sound_from_pcm16(tone, 1, 22050);
        samples.push_back({fsb_new_sample(f, s), s.audio});
    }
    const auto bytes = fsb_build(fsb_new_bank(), samples, fsb_bank_checksum(files));
    const auto fsb = fsb_parse(bytes);
    ASSERT_EQ(fsb.samples.size(), 2u);
    EXPECT_EQ(fsb.samples[0].name, "a_name_that_is_longer_than_29");
    EXPECT_EQ(fsb.bank_checksums, fsb_bank_checksum(files));
    EXPECT_EQ(fsb.header_reserved, fsb_header_md5(fsb));
    EXPECT_EQ(fsb.data_offset % 32, 0u);
    // Taken apart and built again.
    std::vector<FsbSampleReplacement> parts;
    for (size_t i = 0; i < 2; ++i) {
        const auto d = fsb_sample_data(fsb, bytes, i);
        parts.push_back({fsb.samples[i], {d.begin(), d.end()}});
    }
    EXPECT_EQ(fsb_build(fsb, parts, fsb.bank_checksums), bytes);
    EXPECT_EQ(fsb_parse(fsb_build(fsb_new_bank(), {}, fsb_bank_checksum({}))).samples.size(), 0u);
}

// ── the game's projects ─────────────────────────────────────────────────────

TEST(RealFevEdit, EverythingRebuiltIsTheSameFile) {
    const auto files = projects();
    if (files.empty()) GTEST_SKIP() << "LU_CLIENT_DIR or LU_FEV_DIR not set";
    Seen seen;
    size_t same = 0, moved = 0, counted = 0;
    for (const auto& path : files) {
        SCOPED_TRACE(path.filename().string());
        const auto bytes = read(path);
        const FevFile original = fev_parse(bytes);
        const auto counts = fev_manifest_counts(original);
        bool exact = true;
        for (const auto& m : original.manifest) exact &= m.value == counts.at(m.type);
        counted += exact;

        // Every event, deleted and created at its place. In a RIFF file the names stay in its table.
        FevFile f = original;
        for (auto* g : groups(f))
            for (size_t i = 0; i < g->events.size(); ++i) {
                const FevEvent o = g->events[i];
                g->events.erase(g->events.begin() + std::ptrdiff_t(i));
                g->events.insert(g->events.begin() + std::ptrdiff_t(i), again(o, f.version, seen));
            }
        fev_finish_edit(f, original);
        EXPECT_EQ(fev_write(f) == bytes, true) << "events";

        // Every sound definition, created folder by folder in turns: their order in the file
        // comes from where each is put.
        FevFile d = original;
        for (auto* g : groups(d))
            for (auto& e : g->events)
                for (auto& l : e.layers) l.sound_instances.clear();
        d.sound_definitions.clear();
        d.sound_definition_configs.clear();
        std::map<std::string, std::vector<size_t>> folders;
        for (size_t i = original.sound_definitions.size(); i-- > 0;) folders[folder(original.sound_definitions[i].name)].push_back(i);
        for (bool more = true; more;) {
            more = false;
            for (auto it = folders.rbegin(); it != folders.rend(); ++it) {
                if (it->second.empty()) continue;
                const auto& o = original.sound_definitions[it->second.back()];
                it->second.pop_back();
                fev_insert_definition(d, again(o, seen), again(original.sound_definition_configs[o.config_index], d.version));
                more = true;
            }
        }
        bool order = d.sound_definitions.size() == original.sound_definitions.size();
        for (size_t i = 0; order && i < d.sound_definitions.size(); ++i) order = d.sound_definitions[i].name == original.sound_definitions[i].name;
        if (!order) {
            ++moved;
            std::cout << "  other folder order: " << path.filename().string() << "\n";
            continue;
        }
        d.event_groups = original.event_groups;
        fev_finish_edit(d, original);
        EXPECT_EQ(fev_write(d) == bytes, true) << "sound definitions";
        ++same;
    }
    std::cout << "  projects " << files.size() << ", all definitions in Designer's order " << same << ", other folder order " << moved << ", manifests counted exactly "
              << counted << "\n  events " << seen.events << " (" << seen.simple << " simple), layers " << seen.layers << ", parameters " << seen.parameters
              << " (" << seen.off << " count curves that are off), sounds " << seen.sounds << ", definitions " << seen.definitions << ", waveforms " << seen.waveforms
              << ", silences " << seen.silences << "\n ";
    for (const auto& [name, n] : seen.effects) std::cout << " " << name << " " << n;
    std::cout << std::endl;
}

TEST(RealFevEdit, OneItemDeletedAndCreatedAgain) {
    const auto files = projects();
    if (files.empty()) GTEST_SKIP() << "LU_CLIENT_DIR or LU_FEV_DIR not set";
    size_t done = 0, guids = 0;
    for (const auto& path : files) {
        SCOPED_TRACE(path.filename().string());
        const auto bytes = read(path);
        const FevFile original = fev_parse(bytes);
        const auto tree = fmod_tree(original);
        Seen seen;
        // A few of each file; the step is no divisor of regular patterns.
        FevFile counting = original;
        const auto all = groups(counting);
        size_t events = 0;
        for (const auto* g : all) events += g->events.size();
        const size_t step = std::max<size_t>(events / 7, 1);
        size_t n = 0;
        for (size_t g = 0; g < all.size(); ++g)
            for (size_t i = 0; i < all[g]->events.size(); ++i) {
                if (n++ % step) continue;
                FevFile f = original;
                auto& list = groups(f)[g]->events;
                const FevEvent o = list[i];
                list.erase(list.begin() + std::ptrdiff_t(i));
                fev_finish_edit(f, original);
                const FevFile without = fev_parse(fev_write(f));
                const auto diff = fmod_diff(tree, fmod_tree(without));
                ASSERT_EQ(diff.size(), 1u) << o.name;
                EXPECT_EQ(diff[0].type, FmodChange::Type::Removed);
                f = without;
                auto& now = groups(f)[g]->events;
                now.insert(now.begin() + std::ptrdiff_t(i), again(o, f.version, seen));
                fev_finish_edit(f, without);
                EXPECT_EQ(fev_write(f) == bytes, true) << o.name;
                // With a GUID of its own nothing but that differs.
                fev_set_guid(groups(f)[g]->events[i], {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16});
                const auto other = fev_write(f);
                ASSERT_EQ(other.size(), bytes.size());
                size_t first = bytes.size(), last = 0;
                for (size_t b = 0; b < bytes.size(); ++b)
                    if (other[b] != bytes[b]) { first = std::min(first, b); last = b; }
                EXPECT_LT(last - first, 16u);
                ++guids;
                ++done;
            }
        // The last definition of a folder goes back to its place; the others were tried above.
        const size_t dstep = std::max<size_t>(original.sound_definitions.size() / 7, 1);
        for (size_t i = 0; i < original.sound_definitions.size(); i += dstep) {
            size_t at = i;
            while (at + 1 < original.sound_definitions.size() && folder(original.sound_definitions[at + 1].name) == folder(original.sound_definitions[i].name)) ++at;
            const auto& o = original.sound_definitions[at];
            std::vector<std::string> names;
            for (const auto& x : original.sound_definitions) names.push_back(x.name);
            const bool alone = std::count_if(names.begin(), names.end(), [&](const auto& x) { return folder(x) == folder(o.name); }) == 1;
            FevFile f = original;
            fev_remove_definition(f, at);
            fev_finish_edit(f, original);
            const FevFile without = fev_parse(fev_write(f));
            f = without;
            const size_t back = fev_insert_definition(f, again(o, seen), again(original.sound_definition_configs[o.config_index], f.version));
            if (alone && back != at) continue;  // a project whose folders are not by name
            EXPECT_EQ(back, at) << o.name;
            f.event_groups = original.event_groups;  // the sounds that played it
            fev_finish_edit(f, without);
            EXPECT_EQ(fev_write(f) == bytes, true) << o.name;
            ++done;
        }
    }
    std::cout << "  items deleted and created again " << done << ", of them events also with a new GUID " << guids << std::endl;
}

TEST(FevEdit, EffectTypes) {
    std::set<std::string> names;
    for (const auto& t : fev_effect_types()) {
        EXPECT_TRUE(names.insert(t.name).second) << t.name;
        const auto made = fev_new_effect(t, 0);
        ASSERT_EQ(made.size(), t.curves.size());
        for (size_t i = 0; i < made.size(); ++i) {
            // Everything new is recognized again.
            EXPECT_EQ(fev_effect_name(made[i], made), t.name);
            EXPECT_EQ(fev_effect_type(made[i], made), &t);
            EXPECT_EQ(fev_effect_curve(made[i], made), &t.curves[i]) << t.name << " " << i;
            const auto& c = t.curves[i];
            EXPECT_LT(c.minimum, c.maximum);
            EXPECT_TRUE(c.start >= 0 && c.start <= 1) << t.name << " " << c.name;
            for (const uint32_t mapping : {0u, 1u}) EXPECT_NEAR(c.stored(c.shown(0.3, mapping), mapping), 0.3, 1e-9);
        }
    }
    // By octaves: half way between 20 and 22000 Hz.
    EXPECT_NEAR(effect_type("FMOD ParamEQ").curves[0].shown(0.5, 1), 663.325, 1e-3);
    EXPECT_NEAR(effect_type("FMOD ParamEQ").curves[0].shown(0.5, 0), 11010, 1e-3);
    EXPECT_NEAR(effect_type("FMOD ParamEQ").curves[0].shown(effect_type("FMOD ParamEQ").curves[0].start, 1), 8000, 0.1);
    EXPECT_NEAR(effect_type("FMOD Echo").curves[0].shown(effect_type("FMOD Echo").curves[0].start, 0), 500, 0.01);
    // As FMOD starts the sound, to about two thousandths of a second.
    const auto& offset = effect_type("Time offset").curves[0];
    for (const auto& [value, seconds] : {std::pair{0.05, 0.114}, {0.1, 0.260}, {0.2, 0.689}, {0.3, 1.399}, {0.4, 2.571}, {0.5, 4.508}, {0.75, 16.817}, {1.0, 60.0}})
        EXPECT_NEAR(offset.shown(value, 0), seconds, 0.0021) << value;
    EXPECT_EQ(effect_type("Spawn Intensity").curves[0].shown(effect_type("Spawn Intensity").curves[0].start, 0), 1);
    // A plugin that FMOD does not have.
    auto other = fev_new_effect(effect_type("FMOD Echo"), 0);
    other[0].name = "Something else";
    EXPECT_FALSE(fev_effect_type(other[1], other));
    EXPECT_FALSE(fev_effect_curve(other[0], other));
    // One speaker of a Speaker Level has no name here.
    auto level = fev_new_effect(effect_type("Speaker Level"), 0);
    level[0].envelope_flags2 = 0x100;
    EXPECT_FALSE(fev_effect_curve(level[0], level));
}

TEST(FevEdit, WaveformsWithoutAFile) {
    const auto tone = fev_new_oscillator(FevOscillatorType::SAW_UP, 440);
    EXPECT_EQ(tone.type, FevWaveformType::OSCILLATOR);
    EXPECT_EQ(std::get<FevOscillatorParams>(tone.params).frequency, 440);
    EXPECT_EQ(fev_new_programmer_sound().type, FevWaveformType::PROGRAMMER);

    // An event whose sound comes from the game is no simple one, as long as it does.
    auto f = sample();
    ASSERT_EQ(f.event_groups[0].events[0].event_type, FevEventType::SIMPLE);
    auto before = f;
    f.sound_definitions[0].waveforms.push_back(fev_new_programmer_sound());
    fev_finish_edit(f, before);
    EXPECT_EQ(f.event_groups[0].events[0].event_type, FevEventType::COMPLEX);
    EXPECT_EQ(f.event_groups[0].events[1].event_type, FevEventType::SIMPLE);
    const auto counts = fev_manifest_counts(f);
    for (const auto& m : f.manifest) EXPECT_EQ(m.value, counts.at(m.type)) << int(m.type);
    before = f;
    f.sound_definitions[0].waveforms.pop_back();
    fev_finish_edit(f, before);
    EXPECT_EQ(f.event_groups[0].events[0].event_type, FevEventType::SIMPLE);
}

TEST(FevEdit, ReverbPresets) {
    const auto& all = fev_reverb_presets();
    ASSERT_EQ(all.size(), 27u);
    EXPECT_EQ(all[1].name, "Generic");
    EXPECT_EQ(all[1].environment, 0);
    EXPECT_EQ(all[26].environment, 25);
    auto r = fev_new_reverb("Mine", all[9]);
    EXPECT_EQ(r.name, "Mine");
    EXPECT_EQ(r.room_hf, 0);  // a cave
    r.room_lf = -321;
    r.lf_reference = 333;
    fev_tidy_reverb(r);
    EXPECT_EQ(r.room_lf_b, -321);
    EXPECT_EQ(r.lf_reference_b, 333);
}

TEST(RealFevEdit, BanksTakenApartAndBuiltAgain) {
    const auto files = projects();
    if (files.empty()) GTEST_SKIP() << "LU_CLIENT_DIR or LU_FEV_DIR not set";
    const auto lower = [](std::string s) {
        for (char& c : s) c = char(std::tolower(uint8_t(c)));
        return s;
    };
    size_t banks = 0, same = 0, named = 0, sums = 0, ordered = 0;
    for (const auto& path : files) {
        const FevFile fev = fev_parse(read(path));
        for (const auto& b : fev.banks) {
            std::filesystem::path file;
            for (const auto& f : std::filesystem::directory_iterator(path.parent_path()))
                if (lower(f.path().filename().string()) == lower(b.name) + ".fsb") file = f.path();
            if (file.empty()) continue;
            SCOPED_TRACE(file.filename().string());
            auto bytes = read(file);
            if (bytes.size() < 4 || std::memcmp(bytes.data(), "FSB", 3) != 0) fsb_decrypt_any(bytes);
            const FsbFile fsb = fsb_parse(bytes);
            std::vector<FsbSampleReplacement> samples;
            std::vector<std::string> names;
            for (size_t i = 0; i < fsb.samples.size(); ++i) {
                const auto d = fsb_sample_data(fsb, bytes, i);
                samples.push_back({fsb.samples[i], {d.begin(), d.end()}});
                names.push_back(fsb.samples[i].name);
            }
            const auto built = fsb_build(fsb, samples, fsb.bank_checksums);
            ++banks;
            same += built == bytes;
            const auto sources = fev_bank_sources(fev, b.name, names);
            if (std::find(sources.begin(), sources.end(), std::string()) != sources.end()) continue;
            ++named;
            sums += fsb_bank_checksum(sources) == fsb.bank_checksums;
            bool order = true;
            for (size_t i = 0; i < sources.size(); ++i) {
                auto others = sources;
                others.erase(others.begin() + std::ptrdiff_t(i));
                order &= fev_sample_place(others, sources[i]) == i;
                if (sources.size() > 300 && i % 7) i += 5;
            }
            ordered += order;
        }
    }
    EXPECT_EQ(same, banks);
    std::cout << "  banks " << banks << ", built again byte for byte " << same << "; with all files named " << named << ", checksum right " << sums
              << ", samples in file order " << ordered << std::endl;
}
