#include "fmod/fev/fev_edit.h"

#include "fmod/fdp/fdp_music.h"
#include "fmod/fev/fev_convert.h"
#include "fmod/fsb/fsb_writer.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace lu::assets {

namespace {

uint32_t stored(const std::string& s) { return s.empty() ? 0 : static_cast<uint32_t>(s.size() + 1); }

void set_word(uint8_t (&raw)[4], uint32_t v) {
    for (int i = 0; i < 4; ++i) raw[i] = static_cast<uint8_t>(v >> (8 * i));
}

bool same_name(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

template <class Groups, class F>
void each_group(Groups& groups, const F& f) {
    for (auto& g : groups) {
        f(g);
        each_group(g.subgroups, f);
    }
}

template <class Fev, class F>
void each_event(Fev& fev, const F& f) {
    each_group(fev.event_groups, [&](auto& g) { for (auto& e : g.events) f(e); });
}

template <class Fev, class F>
void each_sound(Fev& fev, const F& f) {
    each_event(fev, [&](auto& e) {
        for (auto& l : e.layers)
            for (auto& s : l.sound_instances) f(s);
    });
}

template <class Items, class F>
void each_music_sample(Items& items, const F& f) {
    for (auto& i : items)
        for (auto& c : i.chunks) {
            if (auto* s = std::get_if<FevMdSmp>(&c.body)) f(*s);
            if (auto* below = std::get_if<std::vector<FevMusicDataItem>>(&c.body)) each_music_sample(*below, f);
            each_music_sample(c.sgmd_nested_items, f);
        }
}

// Whether the settings are in the order of first use, each once.
bool configs_in_order(const FevFile& fev) {
    uint32_t next = 0;
    for (const auto& d : fev.sound_definitions) {
        if (d.config_index > next) return false;
        if (d.config_index == next) ++next;
    }
    if (next != fev.sound_definition_configs.size()) return false;
    for (size_t i = 0; i < next; ++i)
        for (size_t k = 0; k < i; ++k)
            if (fev.sound_definition_configs[i] == fev.sound_definition_configs[k]) return false;
    return true;
}

struct Tables {
    FevFile& fev;
    std::map<std::string, int32_t> strings;
    std::map<std::array<uint32_t, 3>, uint32_t> points;

    static std::array<uint32_t, 3> key(const FevEffectEnvelopePoint& p) {
        std::array<uint32_t, 3> k;
        std::memcpy(&k[0], &p.position, 4);
        std::memcpy(&k[1], &p.value, 4);
        k[2] = static_cast<uint32_t>(p.curve_shape);
        return k;
    }

    explicit Tables(FevFile& f) : fev(f) {
        for (size_t i = 0; i < f.riff.strr_strings.size(); ++i) strings.emplace(f.riff.strr_strings[i], static_cast<int32_t>(i));
        for (size_t i = 0; i < f.riff.eprp_points.size(); ++i) points.emplace(key(f.riff.eprp_points[i]), static_cast<uint32_t>(i));
    }

    void name(const std::string& text, int32_t& index) {
        auto& r = fev.riff;
        if (index >= 0 && static_cast<size_t>(index) < r.strr_strings.size() && r.strr_strings[static_cast<size_t>(index)] == text) return;
        const auto [it, added] = strings.emplace(text, static_cast<int32_t>(r.strr_strings.size()));
        if (added) {
            r.strr_strings.push_back(text);
            r.strr_offsets.push_back(static_cast<uint32_t>(r.strr_pool.size()));
            r.strr_pool.insert(r.strr_pool.end(), text.begin(), text.end());
            r.strr_pool.push_back(0);
        }
        index = it->second;
    }

    void curve(FevEffectEnvelope& e) {
        auto& r = fev.riff;
        e.point_indices.resize(e.points.size(), UINT32_MAX);
        for (size_t i = 0; i < e.points.size(); ++i) {
            auto& at = e.point_indices[i];
            if (at < r.eprp_points.size() && key(r.eprp_points[at]) == key(e.points[i])) continue;
            const auto [it, added] = points.emplace(key(e.points[i]), static_cast<uint32_t>(r.eprp_points.size()));
            if (added) r.eprp_points.push_back(e.points[i]);
            at = it->second;
        }
    }
};

// The two sizes in the header. RIFF files do not have the names in them, which are in a table.
std::pair<uint32_t, uint32_t> pool_sizes(const FevFile& fev) {
    uint32_t a = 0, b = 0;
    fev_compute_name_pool_sizes(fev, a, b);
    if (fev.is_riff)
        for (const auto& d : fev.sound_definitions) {
            const auto name = static_cast<uint32_t>((d.name.size() + 4) & ~size_t(3));
            a -= name;
            b -= name;
        }
    return {a, b};
}

} // namespace

std::map<FevManifestType, uint32_t> fev_manifest_counts(const FevFile& fev) {
    using T = FevManifestType;
    std::map<T, uint32_t> m;
    for (uint32_t t = 0; t <= 0x20; ++t) m[static_cast<T>(t)] = 0;
    m[T::PROJECT_VERSION_OR_FLAG] = 1;
    m[T::PROJECT_NAME_SIZE] = stored(fev.project_name);
    m[T::BANK_COUNT] = static_cast<uint32_t>(fev.banks.size());
    for (const auto& b : fev.banks) m[T::BANK_NAMES_TOTAL_SIZE] += stored(b.name);
    const std::function<void(const FevEventCategory&)> category = [&](const FevEventCategory& c) {
        ++m[T::EVENT_CATEGORY_COUNT];
        m[T::EVENT_CATEGORY_NAMES_TOTAL_SIZE] += stored(c.name);
        for (const auto& s : c.subcategories) category(s);
    };
    category(fev.root_category);
    const auto properties = [&](const std::vector<FevUserProperty>& list) {
        for (const auto& p : list) {
            ++m[T::USER_PROPERTY_COUNT];
            m[T::USER_PROPERTY_NAMES_TOTAL_SIZE] += stored(p.name);
            if (const auto* s = std::get_if<std::string>(&p.value)) m[T::USER_PROPERTY_STRING_VALUES_TOTAL_SIZE] += stored(*s);
        }
    };
    each_group(fev.event_groups, [&](const FevEventGroup& g) {
        ++m[T::EVENT_GROUP_COUNT];
        m[T::EVENT_GROUP_NAMES_TOTAL_SIZE] += stored(g.name);
        properties(g.user_properties);
    });
    each_event(fev, [&](const FevEvent& e) {
        const bool simple = e.event_type == FevEventType::SIMPLE;
        ++m[simple ? T::SIMPLE_EVENT_COUNT : T::COMPLEX_EVENT_COUNT];
        m[T::EVENT_NAMES_TOTAL_SIZE] += stored(e.name);
        m[T::EVENT_INSTANCE_CATEGORY_NAMES_TOTAL_SIZE] += stored(e.category);
        properties(e.user_properties);
        for (const auto& p : e.parameters) {
            ++m[T::EVENT_PARAMETER_COUNT];
            m[T::EVENT_PARAMETER_NAMES_TOTAL_SIZE] += stored(p.name);
            m[T::SUSTAIN_POINT_COUNT] += static_cast<uint32_t>(p.sustain_points.size());
        }
        for (const auto& l : e.layers) {
            if (!simple) ++m[T::LAYER_COUNT];
            m[T::SOUND_INSTANCE_COUNT] += static_cast<uint32_t>(l.sound_instances.size());
            for (const auto& v : l.effect_envelopes) {
                ++m[T::EFFECT_ENVELOPE_COUNT];
                m[T::ENVELOPE_POINT_COUNT] += static_cast<uint32_t>(v.points.size());
                // A RIFF file counts Designer's name of every envelope, though it has only the
                // plugin effects' names.
                m[T::EFFECT_ENVELOPE_NAMES_TOTAL_SIZE] += stored(fev.is_riff ? fev_effect_name(v, l.effect_envelopes) : v.name);
            }
        }
    });
    m[T::REVERB_DEFINITION_COUNT] = static_cast<uint32_t>(fev.reverb_definitions.size());
    for (const auto& r : fev.reverb_definitions) m[T::REVERB_DEFINITION_NAMES_TOTAL_SIZE] += stored(r.name);
    for (const auto& d : fev.sound_definitions) {
        ++m[T::SOUND_DEFINITION_COUNT];
        m[T::SOUND_DEFINITION_NAMES_TOTAL_SIZE] += stored(d.name);
        for (const auto& w : d.waveforms) {
            ++m[static_cast<T>(static_cast<uint32_t>(T::WAVEFORM_WAVETABLE_COUNT) + static_cast<uint32_t>(w.type))];
            if (const auto* t = std::get_if<FevWavetableParams>(&w.params)) {
                m[T::WAVETABLE_FILE_NAMES_TOTAL_SIZE] += stored(t->filename);
                if (!fev.is_riff) m[T::WAVETABLE_BANK_NAMES_TOTAL_SIZE] += stored(t->bank_name);  // numbers there
            }
        }
    }
    return m;
}

void fev_finish_edit(FevFile& fev, const FevFile& before) {
    if (configs_in_order(before)) {
        std::vector<FevSoundDefinitionConfig> used;
        std::map<uint32_t, uint32_t> now;  // the many definitions with the same number need no search
        for (auto& d : fev.sound_definitions) {
            if (d.config_index >= fev.sound_definition_configs.size()) throw FevError("a sound definition has no settings");
            const auto [it, added] = now.emplace(d.config_index, 0);
            if (added) {
                const auto& c = fev.sound_definition_configs[d.config_index];
                const auto same = std::find(used.begin(), used.end(), c);
                it->second = static_cast<uint32_t>(same - used.begin());
                if (same == used.end()) used.push_back(c);
            }
            d.config_index = it->second;
        }
        fev.sound_definition_configs = std::move(used);
    }
    if (fev.version >= 0x410000)
        for (auto& d : fev.sound_definitions)
            for (auto& w : d.waveforms)
                if (auto* t = std::get_if<FevWavetableParams>(&w.params)) {
                    if (t->bank_index >= 0 && static_cast<size_t>(t->bank_index) < fev.banks.size() && fev.banks[static_cast<size_t>(t->bank_index)].name == t->bank_name) continue;
                    const auto it = std::find_if(fev.banks.begin(), fev.banks.end(), [&](const FevBank& b) { return same_name(b.name, t->bank_name); });
                    if (it == fev.banks.end()) throw FevError("a waveform is in a bank the project does not have: " + t->bank_name);
                    t->bank_index = static_cast<int32_t>(it - fev.banks.begin());
                }
    if (fev.is_riff) {
        Tables tables(fev);
        each_group(fev.event_groups, [&](FevEventGroup& g) { tables.name(g.name, g.name_strr_index); });
        each_event(fev, [&](FevEvent& e) {
            tables.name(e.name, e.name_strr_index);
            for (auto& p : e.parameters) tables.name(p.name, p.name_strr_index);
            for (auto& l : e.layers)
                for (auto& v : l.effect_envelopes) tables.curve(v);
        });
        for (auto& d : fev.sound_definitions) tables.name(d.name, d.name_strr_index);
    }
    const auto was = fev_manifest_counts(before), now = fev_manifest_counts(fev);
    for (auto& entry : fev.manifest)
        if (const auto it = now.find(entry.type); it != now.end()) entry.value += it->second - was.at(entry.type);
    const auto pools_were = pool_sizes(before), pools = pool_sizes(fev);
    fev.sound_def_names_pool_size += pools.first - pools_were.first;
    fev.waveform_names_pool_size += pools.second - pools_were.second;
}

// ── events ──────────────────────────────────────────────────────────────────

void fev_set_guid(FevEvent& event, std::array<uint8_t, 16> random) {
    random[7] = static_cast<uint8_t>((random[7] & 0x0f) | 0x40);
    random[8] = static_cast<uint8_t>((random[8] & 0x3f) | 0x80);
    std::copy(random.begin(), random.end(), event.guid);
}

namespace {

FevEvent new_event(const std::string& name, uint32_t version) {
    FevEvent e;
    e.name = name;
    // Untouched events of Designer's example project have all of this. The manual names the
    // defaults of volume, pitch, priority and 3D position.
    e.volume = 1;
    e.priority = 128;
    e.max_playbacks = 1;
    e.max_playbacks_behavior = FevEventMaxPlaybackBehavior::STEAL_OLDEST;
    e.steal_priority = 10000;
    set_word(e.threed_flags.raw, 0x00180008);  // 2D, logarithmic, world relative
    e.threed_flags.mode_2d = e.threed_flags.rolloff_logarithmic = e.threed_flags.position_world_relative = true;
    e.threed_min_distance = 1;
    e.threed_max_distance = 10000;
    e.speaker_l = e.speaker_r = 1;
    e.threed_cone_inside_angle = e.threed_cone_outside_angle = 360;
    e.threed_cone_outside_volume = 1;
    e.threed_doppler_factor = 1;
    e.threed_pan_level = 1;
    e.spawn_intensity = 1;
    e.category = "master";
    e.category_instance_count = 1;  // in all files
    if (version >= 0x450000) e.distance_filter_centre_freq = 1500;
    return e;
}

} // namespace

FevEvent fev_new_event(const std::string& name, uint32_t version) {
    FevEvent e = new_event(name, version);
    e.event_type = FevEventType::COMPLEX;
    e.layers.push_back(fev_new_layer(e));  // the manual: a single layer is created with it
    return e;
}

FevEvent fev_new_simple_event(const std::string& name, uint16_t definition, uint32_t version) {
    FevEvent e = new_event(name, version);
    e.event_type = FevEventType::COMPLEX;
    e.layers.push_back(fev_new_layer(e));
    e.layers[0].sound_instances.push_back(fev_new_sound(definition));
    fev_tidy_event(e);
    return e;
}

FevSoundInstance fev_new_sound(uint16_t definition) {
    FevSoundInstance s;
    s.sound_definition_index = definition;
    s.length = 1;
    // One shot is what most sounds of the client have; the other values all of them.
    s.loop_mode = FevSoundLoopMode::ONESHOT;
    s.autopitch_enabled = static_cast<FevAutopitchEnabled>(0);
    s.volume = 1;
    s.fade_in_length = s.fade_out_length = -1;
    s.fade_in_type = s.fade_out_type = 2;
    return s;
}

void fev_tidy_event(FevEvent& e) {
    const auto default_layer = [](const FevLayer& l) { return l.priority == -1 && l.control_parameter_index == -1 && (l.layer_flags[0] & 2); };
    const bool was = e.event_type == FevEventType::SIMPLE;
    bool simple = e.layers.size() == 1 && e.layers[0].sound_instances.size() == 1 && e.layers[0].effect_envelopes.empty() &&
                  e.parameters.empty() && e.user_properties.empty() && (was || default_layer(e.layers[0]));
    if (simple) {
        const auto& s = e.layers[0].sound_instances[0];
        simple = s.start_position == 0 && s.length == 1;
    }
    if (simple) e.layers[0].sound_instances[0].fade_in_length = e.layers[0].sound_instances[0].fade_out_length = 0;
    else for (auto& l : e.layers) fev_set_fades(l);
    if (simple == was) return;
    e.event_type = simple ? FevEventType::SIMPLE : FevEventType::COMPLEX;
    // A simple event has no layer to store these for.
    for (auto& l : e.layers) {
        const FevLayer empty;
        if (simple) {
            std::copy(std::begin(empty.layer_flags), std::end(empty.layer_flags), l.layer_flags);
        } else {
            l.layer_flags[0] |= 2;
            l.priority = -1;
            l.control_parameter_index = static_cast<int16_t>(fev_primary(e));
        }
    }
}

void fev_set_fades(FevLayer& layer) {
    // Designer counts with the numbers as its project has them, in 6 digits: the shortest text
    // that gives the stored number back.
    const auto as_written = [](float v) {
        char text[64];
        const auto end = std::to_chars(text, text + sizeof text - 1, v).ptr;
        *end = 0;
        return std::strtod(text, nullptr);
    };
    struct Span { double from, to; };
    std::vector<Span> spans;
    for (const auto& s : layer.sound_instances) spans.push_back({as_written(s.start_position), as_written(s.start_position) + as_written(s.length)});
    for (size_t i = 0; i < spans.size(); ++i) {
        auto& sound = layer.sound_instances[i];
        const Span s = spans[i];
        const double length = as_written(sound.length);
        sound.fade_in_length = sound.fade_out_length = -1;
        for (const Span& o : spans) {
            if (o.from < s.from && o.to > s.from && o.to < s.to) sound.fade_in_length = static_cast<float>((o.to - s.from) / length);
            if (o.from > s.from && o.from < s.to && o.to > s.to) sound.fade_out_length = static_cast<float>((s.to - o.from) / length);
        }
    }
}

FevEventParameter fev_new_parameter(const std::string& name) {
    FevEventParameter p;
    p.name = name;
    p.maximum_value = 1;        // Designer's example project
    p.flags.oneshot = true;
    set_word(p.flags.raw, 2);
    return p;
}

FevLayer fev_new_layer(const FevEvent& event) {
    FevLayer l;
    l.layer_flags[0] = 2;
    l.control_parameter_index = static_cast<int16_t>(fev_primary(event));  // the manual: "Primary parameter"
    return l;
}

int fev_primary(const FevEvent& e) {
    for (size_t i = 0; i < e.parameters.size(); ++i)
        if (e.parameters[i].flags.raw[0] & 1) return static_cast<int>(i);
    return -1;
}

void fev_set_primary(FevEvent& e, size_t parameter) {
    for (size_t i = 0; i < e.parameters.size(); ++i) {
        auto& f = e.parameters[i].flags;
        f.primary = i == parameter;
        f.raw[0] = static_cast<uint8_t>((f.raw[0] & ~1) | (f.primary ? 1 : 0));
    }
}

namespace {

// Gives every parameter number of the event a new value.
void renumber_parameters(FevEvent& e, const std::function<int(int)>& to) {
    for (auto& l : e.layers) {
        if (l.control_parameter_index >= 0) l.control_parameter_index = static_cast<int16_t>(to(l.control_parameter_index));
        for (auto& v : l.effect_envelopes)
            if (v.control_parameter_index >= 0) v.control_parameter_index = to(v.control_parameter_index);
    }
}

void count_envelope(FevEvent& e, const FevEffectEnvelope& v, int by) {
    const int p = v.control_parameter_index;
    if (p < 0 || static_cast<size_t>(p) >= e.parameters.size()) return;
    auto& n = e.parameters[static_cast<size_t>(p)].envelope_count;
    if (by > 0 || n > 0) n += static_cast<uint32_t>(by);
}

} // namespace

void fev_insert_parameter(FevEvent& e, size_t at, FevEventParameter p) {
    p.envelope_count = 0;
    renumber_parameters(e, [&](int i) { return i >= static_cast<int>(at) ? i + 1 : i; });
    const bool first = e.parameters.empty();
    const bool primary = (p.flags.raw[0] & 1) || first;
    e.parameters.insert(e.parameters.begin() + static_cast<std::ptrdiff_t>(at), std::move(p));
    if (primary) fev_set_primary(e, at);
    // An event without a parameter had layers without one.
    if (first)
        for (auto& l : e.layers) l.control_parameter_index = 0;
}

void fev_remove_parameter(FevEvent& e, size_t at) {
    const int gone = static_cast<int>(at);
    for (size_t l = 0; l < e.layers.size(); ++l)
        for (size_t i = e.layers[l].effect_envelopes.size(); i-- > 0;)
            if (i < e.layers[l].effect_envelopes.size() && e.layers[l].effect_envelopes[i].control_parameter_index == gone) fev_take_effect(e, l, i);
    const bool primary = e.parameters.at(at).flags.raw[0] & 1;
    e.parameters.erase(e.parameters.begin() + gone);
    if (primary && !e.parameters.empty()) fev_set_primary(e, 0);
    const int now = fev_primary(e);
    renumber_parameters(e, [&](int i) { return i == gone ? now : i > gone ? i - 1 : i; });
}

void fev_move_parameter(FevEvent& e, size_t from, size_t to) {
    const int a = static_cast<int>(from), b = static_cast<int>(to);
    auto p = std::move(e.parameters.at(from));
    e.parameters.erase(e.parameters.begin() + a);
    e.parameters.insert(e.parameters.begin() + b, std::move(p));
    renumber_parameters(e, [&](int i) {
        if (i == a) return b;
        if (a < b && i > a && i <= b) return i - 1;
        if (b < a && i >= b && i < a) return i + 1;
        return i;
    });
}

void fev_insert_layer(FevEvent& e, size_t at, FevLayer layer) {
    for (const auto& v : layer.effect_envelopes) count_envelope(e, v, 1);
    e.layers.insert(e.layers.begin() + static_cast<std::ptrdiff_t>(at), std::move(layer));
}

void fev_remove_layer(FevEvent& e, size_t at) {
    for (const auto& v : e.layers.at(at).effect_envelopes) count_envelope(e, v, -1);
    e.layers.erase(e.layers.begin() + static_cast<std::ptrdiff_t>(at));
}

// ── effects ─────────────────────────────────────────────────────────────────

const std::vector<FevEffectType>& fev_effect_types() {
    // Where a new curve starts leaves the sound as it is. Designer's example project starts its
    // volume and lowpass curves at 1 too; pitch 0.5 is "no change" and pan 0.5 the middle.
    static const std::vector<FevEffectType> types = {
        {"Volume", 0xc, 0, {{"Volume", 1.0f}}},
        {"Pitch", 0x14, 0, {{"Pitch", 0.5f}}},
        {"Pan", 0x24, 0, {{"Pan", 0.5f}}},
        {"3D Pan Level", 0x404, 0, {{"3D Pan Level", 1.0f}}},
        {"Occlusion", 0x2004, 0, {{"Direct", 0.0f}, {"Reverb", 0.0f}}},
        {"FMOD Lowpass Simple", 0x4, 1, {{"Cutoff frequency", 1.0f}}},
        {"FMOD Highpass", 0x4, 1, {{"Cutoff frequency", 0.0f}, {"Resonance", 0.0f}}},
    };
    return types;
}

std::string fev_effect_name(const FevEffectEnvelope& v, const std::vector<FevEffectEnvelope>& layer) {
    static constexpr std::pair<uint32_t, const char*> names[] = {
        {0x0008, "Volume"}, {0x0010, "Pitch"}, {0x0020, "Pan"}, {0x0040, "Time offset"},
        {0x0080, "Surround pan"}, {0x0100, "3D Speaker spread"}, {0x0200, "Reverb Level"},
        {0x0400, "3D Pan Level"}, {0x0800, "Reverb Balance"}, {0x1000, "Spawn Intensity"},
        {0x2000, "Occlusion"},
    };
    for (const auto& [bit, name] : names)
        if (v.envelope_flags & bit) return name;
    if (v.envelope_flags & 0x00ff0000) return "Channel Mix";
    if (!v.name.empty()) return v.name;
    // A plugin effect's other parameters name the effect on their parent only.
    if (v.parent_envelope_index >= 0 && static_cast<size_t>(v.parent_envelope_index) < layer.size())
        return layer[static_cast<size_t>(v.parent_envelope_index)].name;
    return "";
}

std::vector<size_t> fev_effect_envelopes(const FevLayer& l, size_t envelope) {
    const auto& all = l.effect_envelopes;
    const auto root = [&](size_t i) {
        for (size_t steps = 0; steps < all.size() && all.at(i).parent_envelope_index >= 0 &&
                               static_cast<size_t>(all[i].parent_envelope_index) < all.size(); ++steps)
            i = static_cast<size_t>(all[i].parent_envelope_index);
        return i;
    };
    const size_t first = root(envelope);
    std::vector<size_t> out{first};
    for (size_t i = 0; i < all.size(); ++i)
        if (i != first && root(i) == first) out.push_back(i);
    return out;
}

std::vector<FevEffectEnvelope> fev_new_effect(const FevEffectType& type, int parameter) {
    std::vector<FevEffectEnvelope> out;
    for (size_t i = 0; i < type.curves.size(); ++i) {
        FevEffectEnvelope v;
        v.parent_envelope_index = i ? 0 : -1;
        const bool plugin = !(type.flags & ~4u);
        if (!i && plugin) v.name = type.name;
        v.dsp_effect_index = static_cast<int32_t>(i);
        v.envelope_flags = type.flags;
        // The one Highpass in the files has it on its first curve only.
        v.enabled = i ? 0 : type.mapping;
        v.control_parameter_index = parameter;
        // The manual: a new curve has one point, at the left end. "Flat ended" is the shape of
        // most points in the files.
        v.points.push_back({0.0f, type.curves[i].second, FevCurveShape::FLAT_ENDED});
        out.push_back(std::move(v));
    }
    return out;
}

void fev_insert_effect(FevEvent& e, size_t layer, size_t at, std::vector<FevEffectEnvelope> envelopes) {
    auto& all = e.layers.at(layer).effect_envelopes;
    const int first = static_cast<int>(at), n = static_cast<int>(envelopes.size());
    for (auto& v : all)
        if (v.parent_envelope_index >= first) v.parent_envelope_index += n;
    for (auto& v : envelopes) {
        if (v.parent_envelope_index >= 0) v.parent_envelope_index += first;
        count_envelope(e, v, 1);
    }
    all.insert(all.begin() + first, std::make_move_iterator(envelopes.begin()), std::make_move_iterator(envelopes.end()));
}

std::vector<FevEffectEnvelope> fev_take_effect(FevEvent& e, size_t layer, size_t envelope) {
    auto& l = e.layers.at(layer);
    auto places = fev_effect_envelopes(l, envelope);
    std::sort(places.begin(), places.end());
    std::vector<int> now(l.effect_envelopes.size(), -1), inside(l.effect_envelopes.size(), -1);
    std::vector<FevEffectEnvelope> rest, taken;
    for (size_t i = 0; i < l.effect_envelopes.size(); ++i) {
        const bool mine = std::binary_search(places.begin(), places.end(), i);
        auto& to = mine ? taken : rest;
        (mine ? inside : now)[i] = static_cast<int>(to.size());
        to.push_back(l.effect_envelopes[i]);
    }
    const auto renumber = [](std::vector<FevEffectEnvelope>& list, const std::vector<int>& to) {
        for (auto& v : list)
            if (v.parent_envelope_index >= 0 && static_cast<size_t>(v.parent_envelope_index) < to.size())
                v.parent_envelope_index = to[static_cast<size_t>(v.parent_envelope_index)];
    };
    renumber(rest, now);
    renumber(taken, inside);
    for (const auto& v : taken) count_envelope(e, v, -1);
    l.effect_envelopes = std::move(rest);
    return taken;
}

void fev_set_effect_parameter(FevEvent& e, size_t layer, size_t envelope, int parameter) {
    auto& v = e.layers.at(layer).effect_envelopes.at(envelope);
    count_envelope(e, v, -1);
    v.control_parameter_index = parameter;
    count_envelope(e, v, 1);
}

// ── sound definitions ───────────────────────────────────────────────────────

namespace {

// "/a/b/name" -> "/a/b/"; the folder of a name without one is "/".
std::string folder_of(const std::string& name) {
    const size_t slash = name.rfind('/');
    if (slash == std::string::npos) return "/";
    const std::string f = name.substr(0, slash + 1);
    return f[0] == '/' ? f : "/" + f;
}

} // namespace

size_t fev_definition_place(std::span<const std::string> names, const std::string& name) {
    const std::string folder = folder_of(name);
    std::vector<std::string> folders;
    folders.reserve(names.size());
    for (const auto& n : names) folders.push_back(folder_of(n));
    // Behind the last one of its folder, or of the folders in it.
    size_t own = names.size(), below = names.size();
    for (size_t i = 0; i < names.size(); ++i) {
        if (folders[i] == folder) own = i;
        if (folders[i].starts_with(folder)) below = i;
    }
    if (own < names.size()) return own + 1;
    if (below < names.size()) return below + 1;
    if (folder == "/") return names.size();
    // A new folder: among those beside it by name, which come before the definitions beside it.
    const std::string parent = folder_of(folder.substr(0, folder.size() - 1));
    size_t end = names.size();
    bool any = false;
    for (size_t i = 0; i < names.size(); ++i) {
        if (!folders[i].starts_with(parent)) continue;
        any = true;
        if (folders[i] == parent || folders[i].substr(0, folders[i].find('/', parent.size()) + 1) > folder) return i;
        end = i + 1;
    }
    // The folder around it may be new too: then it goes where that one goes.
    return any || parent == "/" ? end : fev_definition_place(names, parent + "x");
}

FevSoundDefinitionConfig fev_new_definition_config(uint32_t version) {
    FevSoundDefinitionConfig c;
    // The settings of an untouched sound definition in Designer's example project, and of 3,499
    // of the client's 5,333. The manual calls "random, no repeat" the default, which 1,273 have:
    // that is Designer 2010's window. With one waveform they are the same.
    c.play_mode = FevPlayMode::SEQUENTIAL_EVENT_RESTART;
    if (version >= 0x410000) c.play_mode = static_cast<FevPlayMode>(fev_play_mode_to_v41(c.play_mode));
    c.maximum_spawned_sounds = 1;
    c.volume = 1;
    c.volume_rand_method = c.pitch_rand_method = 1;
    c.volume_random_min = c.volume_random_max = c.volume_randomization = 1;
    return c;
}

FevWaveform fev_new_waveform(const std::string& file, const std::string& bank, uint32_t sample, uint32_t length_ms) {
    FevWaveform w;
    w.weight = 100;  // the example project, and most in the client
    FevWavetableParams p;
    p.filename = file;
    p.bank_name = bank;
    p.bank_sample_index = sample;
    p.length_ms = length_ms;
    w.params = std::move(p);
    return w;
}

FevWaveform fev_new_silence() {
    FevWaveform w;
    w.type = FevWaveformType::DONT_PLAY;
    w.weight = 100;
    w.params = std::monostate{};
    return w;
}

size_t fev_insert_definition(FevFile& fev, FevSoundDefinition d, const FevSoundDefinitionConfig& config) {
    if (fev.sound_definitions.size() >= 0xffff) throw FevError("the project has as many sound definitions as the format can number");
    std::vector<std::string> names;
    for (const auto& x : fev.sound_definitions) names.push_back(x.name);
    const size_t at = fev_definition_place(names, d.name);
    d.config_index = static_cast<uint32_t>(fev.sound_definition_configs.size());
    fev.sound_definition_configs.push_back(config);
    fev.sound_definitions.insert(fev.sound_definitions.begin() + static_cast<std::ptrdiff_t>(at), std::move(d));
    each_sound(fev, [&](FevSoundInstance& s) { if (s.sound_definition_index >= at) ++s.sound_definition_index; });
    return at;
}

void fev_remove_definition(FevFile& fev, size_t at) {
    fev.sound_definitions.erase(fev.sound_definitions.begin() + static_cast<std::ptrdiff_t>(at));
    each_event(fev, [&](FevEvent& e) {
        size_t gone = 0;
        for (auto& l : e.layers) {
            gone += std::erase_if(l.sound_instances, [&](const FevSoundInstance& s) { return s.sound_definition_index == at; });
            for (auto& s : l.sound_instances)
                if (s.sound_definition_index > at) --s.sound_definition_index;
        }
        if (gone) fev_tidy_event(e);
    });
}

void fev_rename_definitions(FevFile& fev, const std::map<size_t, std::string>& renamed) {
    std::vector<size_t> order;
    std::vector<std::string> names;
    std::vector<std::pair<size_t, std::string>> moved;
    for (size_t i = 0; i < fev.sound_definitions.size(); ++i) {
        const auto it = renamed.find(i);
        const std::string& was = fev.sound_definitions[i].name;
        if (it != renamed.end() && folder_of(it->second) != folder_of(was)) {
            moved.emplace_back(i, it->second);
            continue;
        }
        order.push_back(i);
        names.push_back(it != renamed.end() ? it->second : was);
    }
    for (const auto& [i, name] : moved) {
        const auto at = static_cast<std::ptrdiff_t>(fev_definition_place(names, name));
        order.insert(order.begin() + at, i);
        names.insert(names.begin() + at, name);
    }
    std::vector<uint16_t> now(order.size());
    std::vector<FevSoundDefinition> list;
    for (size_t k = 0; k < order.size(); ++k) {
        now[order[k]] = static_cast<uint16_t>(k);
        list.push_back(std::move(fev.sound_definitions[order[k]]));
        list.back().name = names[k];
    }
    fev.sound_definitions = std::move(list);
    each_sound(fev, [&](FevSoundInstance& s) { if (s.sound_definition_index < now.size()) s.sound_definition_index = now[s.sound_definition_index]; });
}

std::vector<size_t> fev_definition_uses(const FevFile& fev) {
    std::vector<size_t> n(fev.sound_definitions.size());
    each_sound(fev, [&](const FevSoundInstance& s) { if (s.sound_definition_index < n.size()) ++n[s.sound_definition_index]; });
    return n;
}

// ── categories ──────────────────────────────────────────────────────────────

FevEventCategory fev_new_category(const std::string& name) {
    FevEventCategory c;
    c.name = name;
    c.max_streams = 0;  // no limit: all categories of the client
    return c;
}

void fev_replace_category(FevFile& fev, const std::string& from, const std::string& to) {
    each_event(fev, [&](FevEvent& e) {
        if (e.category == from) e.category = to;
        else if (e.category.starts_with(from + "/")) e.category = to + e.category.substr(from.size());
    });
}

// ── banks ───────────────────────────────────────────────────────────────────

FevBank fev_new_bank(const std::string& name, FevBankLoadMode mode, const FevFile& fev) {
    FevBank b;
    b.name = name;
    b.load_mode = mode;
    b.max_streams = 10;  // the manual, and all banks of the client
    const auto sum = fsb_bank_checksum({});
    b.fsb_checksum[0] = sum[0];
    b.fsb_checksum[1] = sum[1];
    if (fev.is_riff) b.lang_checksums.assign(fev.riff_bank_lang_count, {sum[0], sum[1], 0});
    return b;
}

std::vector<std::string> fev_bank_sources(const FevFile& fev, const std::string& bank, std::span<const std::string> names) {
    std::vector<std::string> out(names.size());
    for (const auto& d : fev.sound_definitions)
        for (const auto& w : d.waveforms) {
            const auto* t = std::get_if<FevWavetableParams>(&w.params);
            if (!t || t->bank_sample_index >= names.size() || !out[t->bank_sample_index].empty() || !same_name(t->bank_name, bank)) continue;
            FsbSampleHeader h;
            h.name = names[t->bank_sample_index];
            if (fsb_sample_built_from(h, t->filename)) out[t->bank_sample_index] = t->filename;
        }
    if (fev.music_data.unparsed.empty())
        for (const auto& f : fdp_music_files(fev))
            if (f.bank_sample_index < out.size() && out[f.bank_sample_index].empty() && same_name(f.bank_name, bank)) out[f.bank_sample_index] = f.filename;
    return out;
}

size_t fev_sample_place(std::span<const std::string> sources, const std::string& file) {
    const auto path = [](std::string s) {
        std::replace(s.begin(), s.end(), '\\', '/');
        return s;
    };
    const std::string mine = path(file);
    size_t at = 0;
    for (size_t i = 0; i < sources.size(); ++i)
        if (sources[i].empty() || path(sources[i]) <= mine) at = i + 1;
        else break;
    return at;
}

namespace {

void renumber_samples(FevFile& fev, const std::string& bank, const std::function<uint32_t(uint32_t)>& to) {
    for (auto& d : fev.sound_definitions)
        for (auto& w : d.waveforms)
            if (auto* t = std::get_if<FevWavetableParams>(&w.params); t && same_name(t->bank_name, bank)) t->bank_sample_index = to(t->bank_sample_index);
    each_music_sample(fev.music_data.items, [&](FevMdSmp& s) { if (same_name(s.bank_name, bank)) s.index = to(s.index); });
}

} // namespace

void fev_sample_inserted(FevFile& fev, const std::string& bank, uint32_t at) {
    renumber_samples(fev, bank, [=](uint32_t i) { return i >= at ? i + 1 : i; });
}

void fev_sample_removed(FevFile& fev, const std::string& bank, uint32_t at) {
    renumber_samples(fev, bank, [=](uint32_t i) { return i > at ? i - 1 : i; });
}

void fev_set_bank_checksum(FevFile& fev, const std::string& bank, std::array<uint32_t, 2> sum) {
    for (auto& b : fev.banks)
        if (same_name(b.name, bank)) {
            b.fsb_checksum[0] = sum[0];
            b.fsb_checksum[1] = sum[1];
            for (auto& l : b.lang_checksums) {
                l.ck0 = sum[0];
                l.ck1 = sum[1];
            }
        }
}

} // namespace lu::assets
