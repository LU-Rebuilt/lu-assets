#include "fmod/diff/fmod_diff.h"
#include "fmod/fev/fev_edit.h"
#include "fmod/fev/fev_game_check.h"
#include "fmod/fdp/fdp_music.h"

#include <pugixml.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <type_traits>

namespace lu::assets {

namespace {

// ── a .fev as a tree ────────────────────────────────────────────────────────

std::string text(const std::string& v) { return v; }
std::string text(const char* v) { return v; }
std::string text(bool v) { return v ? "yes" : "no"; }
std::string text(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.9g", static_cast<double>(v));
    // The shortest text that reads back as the same number.
    for (int digits = 6; digits < 9; ++digits) {
        char s[32];
        std::snprintf(s, sizeof s, "%.*g", digits, static_cast<double>(v));
        if (std::strtof(s, nullptr) == v) return s;
    }
    return b;
}
template <class T>
    requires(std::is_integral_v<T> || std::is_enum_v<T>)
std::string text(T v) {
    return std::to_string(static_cast<long long>(v));
}
std::string hex(const uint8_t* p, size_t n) {
    std::string s;
    char b[4];
    for (size_t i = 0; i < n; ++i) {
        std::snprintf(b, sizeof b, "%02x", p[i]);
        s += b;
    }
    return s;
}
template <class E>
std::string choice(E v, std::initializer_list<const char*> names, long long first = 0) {
    const long long i = static_cast<long long>(v) - first;
    if (i >= 0 && i < static_cast<long long>(names.size())) return names.begin()[i];
    return std::to_string(static_cast<long long>(v));
}

struct Builder {
    FmodNode n;
    Builder(std::string kind, std::string name, std::string key = {}) {
        n.kind = std::move(kind);
        n.key = key.empty() ? name : std::move(key);
        n.name = std::move(name);
    }
    template <class T>
    Builder& f(const char* name, const T& v) {
        n.fields.push_back({name, text(v), false});
        return *this;
    }
    // A reference: shown by name, compared by ID, as a .fev's segments and themes are named
    // after their files and cues.
    Builder& ref(const char* name, const std::string& v, const std::string& ids) {
        n.fields.push_back({name, v, false, false, ids.empty() ? "none" : ids});
        return *this;
    }
    Builder& add(FmodNode child) {
        n.children.push_back(std::move(child));
        return *this;
    }
};

void user_properties(Builder& b, const std::vector<FevUserProperty>& props) {
    for (const auto& p : props) {
        const std::string value = std::visit([](const auto& v) { return text(v); }, p.value);
        b.n.fields.push_back({"user property " + p.name, value, false});
    }
}

FmodNode category(const FevEventCategory& c) {
    Builder b("category", c.name);
    b.f("volume", c.volume).f("pitch", c.pitch).f("max playbacks", c.max_streams)
     .f("max playbacks behaviour", choice(c.max_playback_behavior,
        {"steal oldest", "steal newest", "steal quietest", "just fail", "just fail if quietest"}));
    for (const auto& s : c.subcategories) b.add(category(s));
    return b.n;
}

FmodNode envelope(const FevEffectEnvelope& e, size_t index, const FevEvent& ev, const FevLayer& layer) {
    // The effect, and which of its curves this is.
    const auto* type = fev_effect_type(e, layer.effect_envelopes);
    const auto* curve = fev_effect_curve(e, layer.effect_envelopes);
    std::string name = type ? type->name : e.name.empty() ? "effect " + std::to_string(index) : e.name;
    if (curve && type->curves.size() > 1) name += std::string(": ") + curve->name;
    Builder b("effect", name, e.name.empty() ? "effect " + std::to_string(index) : e.name);
    if (curve && curve->octaves) b.f("scale", e.enabled == 1 ? "by octaves" : "even");
    const auto p = static_cast<size_t>(e.control_parameter_index);
    b.f("effect index", e.dsp_effect_index).f("flags", e.envelope_flags).f("flags 2", e.envelope_flags2)
     .f("parent effect", e.parent_envelope_index).f("enabled", e.enabled)
     .f("parameter", e.control_parameter_index >= 0 && p < ev.parameters.size()
                         ? ev.parameters[p].name : text(e.control_parameter_index));
    std::string points;
    for (const auto& pt : e.points)
        points += (points.empty() ? "" : ", ") + text(pt.position) + "=" + text(pt.value) +
                  " (curve " + text(pt.curve_shape) + ")";
    // e.point_indices only says where a 4.36 file keeps these points.
    b.f("points", points);
    return b.n;
}

FmodNode event(const FevEvent& e, const FevFile& fev) {
    Builder b("event", e.name);
    b.f("type", e.event_type == FevEventType::SIMPLE ? "simple" : "complex")
     .f("GUID", fev_guid_text(e.guid)).f("category", e.category)
     .f("volume", e.volume).f("pitch", e.pitch)
     .f("volume randomization", e.volume_randomization).f("pitch randomization", e.pitch_randomization)
     .f("priority", e.priority).f("max playbacks", e.max_playbacks).f("max instances", e.max_instances)
     .f("max playbacks behaviour", choice(e.max_playbacks_behavior,
        {"steal oldest", "steal newest", "steal quietest", "just fail", "just fail if quietest"}, 1))
     .f("steal priority", e.steal_priority)
     .f("mode flags", hex(e.threed_flags.raw, 4)).f("event flags", hex(e.event_flags.raw, 4))
     .f("mode", e.threed_flags.mode_3d ? "3D" : "2D").f("oneshot", e.event_flags.oneshot)
     .f("3D min distance", e.threed_min_distance).f("3D max distance", e.threed_max_distance)
     .f("3D doppler factor", e.threed_doppler_factor).f("3D speaker spread", e.threed_speaker_spread)
     .f("3D pan level", e.threed_pan_level).f("3D position randomization", e.threed_position_randomization)
     .f("3D position randomization min", e.position_randomization_min)
     .f("cone inside angle", e.threed_cone_inside_angle).f("cone outside angle", e.threed_cone_outside_angle)
     .f("cone outside volume", e.threed_cone_outside_volume)
     .f("speaker L", e.speaker_l).f("speaker R", e.speaker_r).f("speaker C", e.speaker_c)
     .f("speaker LFE", e.speaker_lfe).f("speaker LR", e.speaker_lr).f("speaker RR", e.speaker_rr)
     .f("speaker LS", e.speaker_ls).f("speaker RS", e.speaker_rs)
     .f("reverb dry level", e.reverb_dry_level).f("reverb wet level", e.reverb_wet_level)
     .f("fade in (ms)", e.fade_in_time).f("fade out (ms)", e.fade_out_time)
     .f("fade in flag", e.fade_in_time_flag).f("fade out flag", e.fade_out_time_flag)
     .f("spawn intensity", e.spawn_intensity)
     .f("spawn intensity randomization", e.spawn_intensity_randomization)
     .f("auto distance filtering", e.auto_distance_filtering)
     .f("simple event word", e.simple_event_word).f("category count", e.category_instance_count);
    // 4.32 files have no such setting. "auto distance filtering" tells whether it is used.
    if (fev.version >= 0x00410000)
        b.n.fields.push_back({"distance filter frequency", text(e.distance_filter_centre_freq), false, true});
    user_properties(b, e.user_properties);
    for (const auto& p : e.parameters) {
        Builder q("parameter", p.name);
        q.f("minimum", p.minimum_value).f("maximum", p.maximum_value).f("velocity", p.velocity)
         .f("seek speed", p.seek_speed).f("flags", hex(p.flags.raw, 4)).f("envelopes", p.envelope_count);
        std::string sustain;
        for (float s : p.sustain_points) sustain += (sustain.empty() ? "" : ", ") + text(s);
        q.f("sustain points", sustain);
        b.add(q.n);
    }
    for (size_t li = 0; li < e.layers.size(); ++li) {
        const FevLayer& l = e.layers[li];
        Builder q("layer", std::to_string(li + 1));
        const auto cp = static_cast<size_t>(l.control_parameter_index);
        q.f("priority", l.priority).f("flags", hex(l.layer_flags, 2))
         .f("parameter", l.control_parameter_index >= 0 && cp < e.parameters.size()
                             ? e.parameters[cp].name : text(l.control_parameter_index));
        for (const auto& s : l.sound_instances) {
            Builder i("sound", s.sound_definition_index < fev.sound_definitions.size()
                                   ? fev.sound_definitions[s.sound_definition_index].name
                                   : text(s.sound_definition_index));
            i.f("start", s.start_position).f("length", s.length)
             .f("start mode", choice(s.start_mode, {"immediate", "wait for previous"}))
             .f("loop mode", choice(s.loop_mode, {"loop and cutoff", "oneshot", "loop and play to end"}))
             .f("loop count", s.loop_count).f("autopitch", s.autopitch_enabled == FevAutopitchEnabled::YES)
             .f("autopitch parameter", s.autopitch_parameter).f("autopitch reference", s.autopitch_reference)
             .f("autopitch at min", s.autopitch_at_min).f("fine tune", s.fine_tune).f("volume", s.volume)
             .f("fade in length", s.fade_in_length).f("fade out length", s.fade_out_length)
             .f("fade in type", s.fade_in_type).f("fade out type", s.fade_out_type);
            q.add(i.n);
        }
        for (size_t i = 0; i < l.effect_envelopes.size(); ++i) q.add(envelope(l.effect_envelopes[i], i, e, l));
        b.add(q.n);
    }
    return b.n;
}

FmodNode group(const FevEventGroup& g, const FevFile& fev) {
    Builder b("event group", g.name);
    user_properties(b, g.user_properties);
    for (const auto& s : g.subgroups) b.add(group(s, fev));
    for (const auto& e : g.events) b.add(event(e, fev));
    return b.n;
}

FmodNode sound_definition(const FevSoundDefinition& d, const FevFile& fev) {
    Builder b("sound definition", d.name);
    if (d.config_index < fev.sound_definition_configs.size()) {
        const auto& c = fev.sound_definition_configs[d.config_index];
        // Newer files number the play modes differently, and have some 4.32 lacks.
        FevPlayMode mode = c.play_mode;
        const bool known = fev.version < 0x00410000 ||
                           fev_play_mode_from_v41(static_cast<uint32_t>(c.play_mode), mode);
        b.f("play mode", !known ? "newer mode " + text(c.play_mode) : choice(mode, {"sequential", "random", "random, no repeat",
             "sequential, event restart", "shuffle", "programmer selected", "shuffle, global", "sequential, global"}))
         .f("spawn time min", c.spawn_time_min).f("spawn time max", c.spawn_time_max)
         .f("max spawned sounds", c.maximum_spawned_sounds).f("spawn count", c.spawn_count)
         .f("volume", c.volume).f("volume randomization method", c.volume_rand_method)
         .f("volume random min", c.volume_random_min).f("volume random max", c.volume_random_max)
         .f("volume randomization", c.volume_randomization)
         .f("pitch", c.pitch).f("pitch randomization method", c.pitch_rand_method)
         .f("pitch random min", c.pitch_random_min).f("pitch random max", c.pitch_random_max)
         .f("pitch randomization", c.pitch_randomization)
         .f("pitch randomization behaviour", choice(c.pitch_randomization_behavior,
             {"every spawn", "when triggered by parameter", "when the event starts"}))
         .f("3D position randomization", c.threed_position_randomization)
         .f("3D position randomization min", c.position_randomization_min)
         .f("trigger delay min", c.trigger_delay_min).f("trigger delay max", c.trigger_delay_max);
    }
    for (const auto& w : d.waveforms) {
        if (const auto* t = std::get_if<FevWavetableParams>(&w.params)) {
            Builder q("waveform", t->filename);
            q.f("bank", t->bank_name).f("place in bank", t->bank_sample_index)
             .f("length (ms)", t->length_ms).f("weight", w.weight);
            b.add(q.n);
        } else if (const auto* o = std::get_if<FevOscillatorParams>(&w.params)) {
            Builder q("waveform", "oscillator");
            q.f("shape", choice(o->type, {"sine", "square", "saw up", "saw down", "triangle", "noise"})).f("frequency", o->frequency).f("weight", w.weight);
            b.add(q.n);
        } else {
            Builder q("waveform", w.type == FevWaveformType::DONT_PLAY ? "don't play" : "programmer sound");
            b.add(q.f("weight", w.weight).n);
        }
    }
    return b.n;
}

FmodNode reverb(const FevReverbDefinition& r) {
    Builder b("reverb", r.name);
    b.f("room", r.room).f("room HF", r.room_hf).f("room rolloff", r.room_rolloff_factor)
     .f("decay time", r.decay_time).f("decay HF ratio", r.decay_hf_ratio).f("reflections", r.reflections)
     .f("reflections delay", r.reflections_delay).f("reverb", r.reverb).f("reverb delay", r.reverb_delay)
     .f("diffusion", r.diffusion).f("density", r.density).f("HF reference", r.hf_reference)
     .f("room LF", r.room_lf).f("LF reference", r.lf_reference).f("instance", r.instance)
     .f("environment", r.environment).f("environment size", r.env_size)
     .f("environment diffusion", r.env_diffusion).f("room LF (2)", r.room_lf_b)
     .f("decay LF ratio", r.decay_lf_ratio).f("echo time", r.echo_time).f("echo depth", r.echo_depth)
     .f("modulation time", r.modulation_time).f("modulation depth", r.modulation_depth)
     .f("air absorption HF", r.air_absorption_hf).f("LF reference (2)", r.lf_reference_b).f("flags", r.flags);
    for (int i = 0; i < 3; ++i) {
        b.n.fields.push_back({"reflections pan " + std::to_string(i), text(r.reflections_pan[i]), false});
        b.n.fields.push_back({"reverb pan " + std::to_string(i), text(r.reverb_pan[i]), false});
    }
    return b.n;
}

void music(FmodNode& root, const FevFile& fev) {
    if (!fev.music_data.unparsed.empty()) return;  // fmod_tree says so
    const FdpMusic m = fdp_music_model(fev);
    if (!m.present) return;

    std::map<uint32_t, std::string> cues, params, segments, themes;
    auto with_id = [](const std::string& s, uint32_t id) { return s + " (" + std::to_string(id) + ")"; };
    for (const auto& [id, name] : m.cues) cues[id] = name;
    for (const auto& [id, name] : m.parameters) params[id] = name;
    for (const auto& s : m.segments) {
        std::string file = s.files.empty() ? "no file" : s.files[0];
        file = file.substr(file.find_last_of("/\\") + 1);
        segments[s.sgmd.segment_id] = with_id(file.substr(0, file.rfind('.')), s.sgmd.segment_id);
    }
    // A theme has no name in a .fev: use the cues that play it.
    for (const auto& s : m.scenes)
        for (const auto& c : s.cue_instances)
            if (cues.count(c.cue_id)) {
                auto& t = themes[c.theme_id];
                t += (t.empty() ? "" : ", ") + cues[c.cue_id];
            }
    auto name_of = [](const std::map<uint32_t, std::string>& names, uint32_t id) {
        const auto it = names.find(id);
        return it == names.end() ? std::to_string(id) : it->second;
    };
    auto theme_name = [&](uint32_t id) { return with_id(name_of(themes, id), id); };
    auto condition = [&](const std::vector<FdpMusicCondition>& list, std::string* ids) {
        std::string s;
        for (const auto& c : list) {
            if (!s.empty()) s += " and ";
            if (ids)
                for (uint32_t v : {uint32_t(c.is_parameter), uint32_t(c.cprm.negated), uint32_t(c.cprm.condition_type),
                                   c.cprm.param_id, c.cprm.value_1, c.cprm.value_2,
                                   uint32_t(c.cms.condition_type), c.cms.theme_id, c.cms.cue_id})
                    *ids += " " + text(v);
            if (c.is_parameter) {
                s += (c.cprm.negated ? "not " : "") + name_of(params, c.cprm.param_id) + " " +
                     choice(c.cprm.condition_type, {"=", ">", ">=", "<", "<=", "between", "between (inclusive)"}) +
                     " " + text(std::bit_cast<float>(c.cprm.value_1));
                if (c.cprm.condition_type >= FevConditionType_Cprm::BETWEEN) s += " and " + text(std::bit_cast<float>(c.cprm.value_2));
            } else {
                s += c.cms.condition_type == FevConditionType_Cms::NO_THEME ? std::string("no theme")
                     : c.cms.condition_type == FevConditionType_Cms::ON_THEME
                         ? "on theme " + theme_name(c.cms.theme_id) : "on cue " + name_of(cues, c.cms.cue_id);
            }
        }
        return s.empty() ? std::string("none") : s;
    };

    Builder b("interactive", "music");
    if (m.has_settings) b.f("volume", m.settings.volume).f("reverb", m.settings.reverb);
    for (const auto& [id, name] : m.cues) b.add(Builder("cue", with_id(name, id), text(id)).f("name", name).n);
    for (const auto& [id, name] : m.parameters)
        b.add(Builder("music parameter", with_id(name, id), text(id)).f("name", name).n);
    for (const auto& t : m.themes) {
        const auto& h = t.thmd;
        Builder q("theme", theme_name(h.theme_id), text(h.theme_id));
        q.f("playback", choice(h.playback_method, {"sequenced", "concurrent"}))
         .f("transition", choice(h.default_transition, {"never", "queued", "crossfade"}))
         .f("sync", choice(h.quantization, {"free", "on bar", "on beat"}))
         .f("timeout", h.transition_timeout).f("crossfade (ms)", h.crossfade_duration);
        std::string starts, ends, start_ids, end_ids;
        for (size_t i = 0; i < h.start_sequence_ids.size(); ++i) {
            starts += (i ? "; " : "") + name_of(segments, h.start_sequence_ids[i]);
            start_ids += "; " + text(h.start_sequence_ids[i]);
            if (i < t.start_conditions.size() && !t.start_conditions[i].empty())
                starts += " if " + condition(t.start_conditions[i], &start_ids);
        }
        for (uint32_t id : h.end_sequence_ids) {
            ends += (ends.empty() ? "" : "; ") + name_of(segments, id);
            end_ids += " " + text(id);
        }
        b.add(q.ref("start segments", starts, start_ids).ref("end segments", ends, end_ids).n);
    }
    for (const auto& s : m.segments) {
        const auto& h = s.sgmd;
        Builder q("segment", segments[h.segment_id], text(h.segment_id));
        q.f("length (seconds)", h.length_seconds).f("tempo (BPM)", h.beats_per_minute)
         .f("time signature", text(h.time_signature_beats) + "/" + text(h.time_signature_beat_value))
         .ref("theme", theme_name(h.theme_id), text(h.theme_id)).f("timeline", h.timeline_id).f("step sequence", h.step_sequence)
         .f("play mode", choice(s.play_mode, {"sequential", "random", "random, no repeat", "shuffled", "sequential (global)",
                                                 "random, no repeat (global)", "shuffled (global)"}));
        for (size_t i = 0; i < s.samples.size(); ++i) {
            Builder w("file", i < s.files.size() ? s.files[i] : "file " + std::to_string(i + 1));
            q.add(w.f("bank", s.samples[i].bank_name).f("place in bank", s.samples[i].index).n);
        }
        b.add(q.n);
    }
    std::map<uint32_t, uint32_t> from;
    std::map<uint32_t, size_t> rank;
    for (const auto& [segment, links] : m.links_from)
        for (size_t i = 0; i < links.size(); ++i) { from[links[i]] = segment; rank[links[i]] = i + 1; }
    for (const auto& l : m.links) {
        const uint32_t id = l.lnkd.link_id;
        Builder q("link", name_of(segments, from[id]) + " -> " + name_of(segments, l.lnkd.end_segment_id) +
                              ", link " + text(id), text(id));
        std::string condition_ids;
        const std::string shown = condition(l.condition, &condition_ids);
        q.ref("from", name_of(segments, from[id]), text(from[id]))
         .ref("to", name_of(segments, l.lnkd.end_segment_id), text(l.lnkd.end_segment_id))
         .f("order", rank[id]).ref("condition", shown, condition_ids)
         .f("own transition", l.lnkd.has_transition_behavior)
         .f("on beat", (l.lnkd.transition_flags & FEV_MUSIC_TRANSITION_ON_BEAT) != 0)
         .f("on bar", (l.lnkd.transition_flags & FEV_MUSIC_TRANSITION_ON_BAR) != 0)
         .f("at segment end", (l.lnkd.transition_flags & FEV_MUSIC_TRANSITION_AT_SEGMENT_END) != 0);
        b.add(q.n);
    }
    for (uint32_t id : m.timelines) b.add(Builder("timeline", text(id)).n);
    for (const auto& s : m.scenes) {
        Builder q("scene", text(s.scene_id));
        for (const auto& c : s.cue_instances)
            q.add(Builder("cue", name_of(cues, c.cue_id), text(c.cue_id)).ref("plays theme", theme_name(c.theme_id), text(c.theme_id)).n);
        b.add(q.n);
    }
    root.children.push_back(std::move(b.n));
}

// ── a .fdp as a tree ────────────────────────────────────────────────────────

bool has_elements(pugi::xml_node e) {
    return e.find_child([](pugi::xml_node c) { return c.type() == pugi::node_element; });
}

// Settings Designer keeps for its own windows and bookkeeping, or for other platforms.
bool editor_tag(const std::string& tag, const std::string& parent) {
    static const std::set<std::string> tags = {
        "open", "notes", "Notes", "Position", "Timestamp", "rebuild", "height", "currentbank",
        "currentlanguage", "currentplatform", "templatefilename", "templatefileopen", "UID",
        "neweventusetemplate", "neweventlasttemplatename", "usetemplate", "presavecommands",
        "postsavecommands", "AuditionConsoleControlRepository", "CompositionUI", "SharedFile",
        "hasbuiltwithsyncpoints", "soundlock", "envlock", "speaker_config", "speaker_pan_r",
        "speaker_pan_theta", "pitch_units", "colour", "color",
        "default_soundbank_props"};
    if (tags.count(tag)) return true;
    if (tag == "guid" || tag == "GUID") return parent != "event";  // only an event's reaches the .fev
    if (tag.starts_with("TEMPLATE_PROP_") || tag.starts_with("car_") || tag.starts_with("build_")) return true;
    if (tag.ends_with("_nextid")) return true;
    // Platforms: LU's audio is built for PC.
    if (tag.starts_with("_") && !tag.starts_with("_PC_")) return true;
    return false;
}

struct ProjectNames {
    std::map<std::string, std::string> segments, themes, cues, parameters;

    std::string value(const std::string& tag, const std::string& v) const {
        const std::map<std::string, std::string>* names = nullptr;
        if (tag == "StopSegments" || tag.ends_with("SegmentID")) names = &segments;
        else if (tag == "Theme" || tag == "TargetTheme" || tag == "ThemeID") names = &themes;
        else if (tag == "TargetCue" || tag == "CueID") names = &cues;
        else if (tag == "Parameter") names = &parameters;
        if (!names) return v;
        const auto it = names->find(v);
        return it == names->end() ? v : it->second + " (" + v + ")";
    }
};

std::string label_of(pugi::xml_node e) {
    for (const char* tag : {"name", "Name", "filename"})
        if (auto c = e.child(tag); c && !has_elements(c)) return c.child_value();
    return {};
}

void read_element(FmodNode& into, pugi::xml_node e, const std::string& prefix, const ProjectNames& names,
                  bool editor);

FmodNode project_object(pugi::xml_node e, const ProjectNames& names, bool editor) {
    static const std::map<std::string, std::string> kinds = {
        {"eventgroup", "event group"}, {"eventcategory", "category"}, {"soundbank", "bank"},
        {"sounddef", "sound definition"}, {"sounddeffolder", "sound definition folder"},
        {"Segment", "segment"}, {"Theme", "theme"}, {"Cue", "cue"}, {"ExtLink", "link"},
        {"StartSegment", "start segment"}, {"Scene", "scene"}, {"Timeline", "timeline"},
        {"Parameter", "music parameter"}, {"FileRef", "noted file"}};
    FmodNode n;
    const std::string tag = e.name();
    n.kind = kinds.count(tag) ? kinds.at(tag) : tag;
    n.editor_only = editor;
    n.name = label_of(e);
    n.key = n.name;
    std::string ids, raw;
    for (auto a : e.attributes()) {
        const std::string an = a.name();
        if (an == "Type" || an == "Xpos" || an == "Ypos") continue;
        const std::string shown = names.value(an, a.value());
        ids += (ids.empty() ? "" : " -> ") + (an == "ID" ? std::string(a.value()) : shown);
        raw += std::string(" ") + a.value();
    }
    if (auto id = e.attribute("ID")) {
        n.key = id.value();
        if (tag == "ExtLink")
            n.name = names.value("SegmentID", e.attribute("StartSegmentID").value()) + " -> " +
                     names.value("SegmentID", e.attribute("EndSegmentID").value()) + ", link " + id.value();
        else
            n.name = n.name.empty() ? std::string(id.value()) : n.name + " (" + id.value() + ")";
    } else if (!ids.empty()) {
        n.name = ids;
        n.key = raw;
    }
    for (auto a : e.attributes())
        n.fields.push_back({a.name(), names.value(a.name(), a.value()), false, false, a.value()});
    read_element(n, e, "", names, editor);
    return n;
}

void read_element(FmodNode& into, pugi::xml_node e, const std::string& prefix, const ProjectNames& names,
                  bool editor) {
    std::map<std::string, int> count;
    for (auto c : e.children())
        if (c.type() == pugi::node_element) ++count[c.name()];
    std::map<std::string, size_t> field_at;
    for (auto c : e.children()) {
        if (c.type() != pugi::node_element) continue;
        const std::string tag = c.name();
        // A .fev has no names for segments, themes and timelines.
        const std::string parent = e.name();
        const bool unnamed = tag == "Name" && (parent == "Segment" || parent == "Theme" || parent == "Timeline");
        const bool quiet = editor || unnamed || editor_tag(tag, parent);
        // Designer adds this to every event when it saves; 1 is the default.
        if (tag == "_PC_enabled" && std::string(c.child_value()) == "1") continue;
        const bool leaf = !has_elements(c) && !c.first_attribute();
        if (tag == "CueSheet") {  // "cue, theme, cue, theme, ..."
            std::vector<std::string> ids(1);
            for (const char* p = c.child_value(); *p; ++p) {
                if (*p == ',') ids.emplace_back();
                else if (*p != ' ') ids.back() += *p;
            }
            for (size_t i = 0; i + 1 < ids.size(); i += 2) {
                FmodNode cue;
                cue.kind = "cue";
                cue.key = ids[i];
                cue.name = names.value("CueID", ids[i]);
                cue.fields.push_back({"plays theme", names.value("ThemeID", ids[i + 1]), quiet, false, ids[i + 1]});
                into.children.push_back(std::move(cue));
            }
            continue;
        }
        if (leaf) {
            const std::string v = names.value(tag, c.child_value());
            if (const auto it = field_at.find(tag); it != field_at.end()) {
                into.fields[it->second].value += "; " + v;  // a list, such as a segment's files
                into.fields[it->second].same_as += std::string("; ") + c.child_value();
            } else {
                field_at[tag] = into.fields.size();
                into.fields.push_back({prefix + tag, v, quiet, false, c.child_value()});
            }
        } else if (c.first_attribute() || !label_of(c).empty() || count[tag] > 1) {
            into.children.push_back(project_object(c, names, quiet));
        } else {
            read_element(into, c, tag.ends_with("Repository") || tag == "Composition" ? prefix : prefix + tag + "/",
                         names, quiet);
        }
    }
}

pugi::xml_node load_project(pugi::xml_document& doc, std::string_view xml) {
    const auto r = doc.load_buffer(xml.data(), xml.size());
    const auto root = doc.child("project");
    if (!r || !root) throw FevError("not an FMOD Designer project");
    return root;
}

// Whether two values differ only in numbers, and only past their 6th digit, one of the two
// being the rounded one.
bool same_to_6_digits(const std::string& a, const std::string& b) {
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    size_t i = 0, j = 0;
    bool rounded = false;
    while (i < a.size() && j < b.size()) {
        if (!digit(a[i]) || !digit(b[j])) {
            if (a[i++] != b[j++]) return false;
            continue;
        }
        char *end_a = nullptr, *end_b = nullptr;
        const double x = std::strtod(a.c_str() + i, &end_a), y = std::strtod(b.c_str() + j, &end_b);
        if (x != y) {
            char tx[32], ty[32];
            std::snprintf(tx, sizeof tx, "%.6g", x);
            std::snprintf(ty, sizeof ty, "%.6g", y);
            if (std::strcmp(tx, ty) != 0 || (std::strtod(tx, nullptr) != x && std::strtod(ty, nullptr) != y)) return false;
            rounded = true;
        }
        i = static_cast<size_t>(end_a - a.c_str());
        j = static_cast<size_t>(end_b - b.c_str());
    }
    return rounded && i == a.size() && j == b.size();
}

// ── comparing ───────────────────────────────────────────────────────────────

void compare(const FmodNode& a, const FmodNode& b, const std::string& path, std::vector<FmodChange>& out) {
    using Type = FmodChange::Type;
    auto fields = [](const FmodNode& n) {
        std::map<std::string, const FmodField*> m;
        for (const auto& f : n.fields) m.emplace(f.name, &f);
        return m;
    };
    const auto fa = fields(a), fb = fields(b);
    for (const auto& f : a.fields) {
        const auto it = fb.find(f.name);
        const bool quiet = a.editor_only || f.editor_only;
        if (it == fb.end() && f.optional) continue;
        if (it == fb.end()) out.push_back({Type::Removed, path, f.name, f.value, "", quiet, a.kind});
        else if (f.same_as.empty() || it->second->same_as.empty() ? it->second->value != f.value
                                                                  : it->second->same_as != f.same_as)
            out.push_back({Type::Changed, path, f.name, f.value, it->second->value, quiet});
    }
    for (const auto& f : b.fields)
        if (!fa.count(f.name) && !f.optional) out.push_back({Type::Added, path, f.name, "", f.value, b.editor_only || f.editor_only, b.kind});

    // Match children by kind and key; repeats are matched in order.
    using Key = std::pair<std::pair<std::string, std::string>, int>;
    auto keys = [](const FmodNode& n) {
        std::map<std::pair<std::string, std::string>, int> seen;
        std::vector<Key> v;
        for (const auto& c : n.children) {
            const auto k = std::pair(c.kind, c.key);
            v.push_back({k, seen[k]++});
        }
        return v;
    };
    const auto ka = keys(a);
    auto kb = keys(b);
    std::map<Key, size_t> in_a, in_b;
    for (size_t i = 0; i < ka.size(); ++i) in_a[ka[i]] = i;
    for (size_t i = 0; i < kb.size(); ++i) in_b[kb[i]] = i;

    // What is left over may only have changed between upper and lower case.
    auto lower = [](Key k) {
        for (char& c : k.first.second)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return k;
    };
    std::map<Key, size_t> left_in_b;
    for (size_t i = 0; i < kb.size(); ++i)
        if (!in_a.count(kb[i])) left_in_b.emplace(lower(kb[i]), i);
    std::set<size_t> recased;
    for (const Key& k : ka) {
        if (in_b.count(k)) continue;
        const auto it = left_in_b.find(lower(k));
        if (it == left_in_b.end()) continue;
        in_b.erase(kb[it->second]);
        kb[it->second] = k;
        in_b[k] = it->second;
        recased.insert(it->second);
        left_in_b.erase(it);
    }
    auto child_path = [&](const FmodNode& c) {
        return (path.empty() ? "" : path + " / ") + c.kind + " " + c.name;
    };
    for (size_t i = 0; i < ka.size(); ++i) {
        const FmodNode& c = a.children[i];
        const auto it = in_b.find(ka[i]);
        if (it == in_b.end()) out.push_back({Type::Removed, child_path(c), "", "", "", c.editor_only});
        else {
            const FmodNode& d = b.children[it->second];
            if (recased.count(it->second))
                out.push_back({Type::Changed, child_path(c), "spelling", c.name, d.name, c.editor_only, c.kind});
            compare(c, d, child_path(c), out);
        }
    }
    for (size_t i = 0; i < kb.size(); ++i)
        if (!in_a.count(kb[i])) out.push_back({Type::Added, child_path(b.children[i]), "", "", "", b.children[i].editor_only});

    // The order of what both have, by kind.
    std::map<std::string, std::vector<size_t>> order;
    std::set<std::string> quiet;
    for (size_t i = 0; i < ka.size(); ++i)
        if (const auto it = in_b.find(ka[i]); it != in_b.end()) {
            order[a.children[i].kind].push_back(it->second);
            // A project's own order of cues, segments and so on is not built: the .fev has
            // them by ID. A project's nodes are the ones whose fields carry same_as.
            const auto& c = a.children[i];
            const bool by_id = !c.fields.empty() && c.fields[0].name == "ID" && !c.fields[0].same_as.empty();
            if (c.editor_only || by_id) quiet.insert(c.kind);
        }
    for (const auto& [kind, places] : order)
        if (!std::is_sorted(places.begin(), places.end()))
            out.push_back({Type::Reordered, path, "order of " + kind + " entries", "", "", quiet.count(kind) > 0});
}

} // namespace

FmodNode fmod_tree(const FevFile& fev) {
    Builder b("project", fev.project_name);
    char version[16];
    std::snprintf(version, sizeof version, "0x%08x", fev.version);
    b.f("project name", fev.project_name)
     .f("format version", std::string(version) + (fev.version == 0x00400000 ? " (FMOD 4.32)"
                                                  : fev.version == 0x00450000 ? " (FMOD 4.36)" : ""));
    for (const auto& k : fev.banks) {
        Builder q("bank", k.name);
        q.f("load mode", k.load_mode == FevBankLoadMode::STREAM_FROM_DISK ? "stream from disk"
                         : k.load_mode == FevBankLoadMode::DECOMPRESS_INTO_MEMORY ? "decompress into memory"
                         : k.load_mode == FevBankLoadMode::LOAD_INTO_MEMORY ? "load into memory"
                                                                            : text(k.load_mode).c_str())
         .f("max streams", k.max_streams)
         .f("checksum (its list of samples)", hex(reinterpret_cast<const uint8_t*>(k.fsb_checksum), 8));
        b.add(q.n);
    }
    b.add(category(fev.root_category));
    for (const auto& g : fev.event_groups) b.add(group(g, fev));
    for (const auto& d : fev.sound_definitions) b.add(sound_definition(d, fev));
    for (const auto& r : fev.reverb_definitions) b.add(reverb(r));
    if (!fev.music_data.unparsed.empty())
        b.f("music data", "could not be read: " + fev.music_data.parse_error);
    music(b.n, fev);
    return b.n;
}

FmodNode fmod_tree_from_project(std::string_view xml) {
    pugi::xml_document doc;
    const auto root = load_project(doc, xml);
    ProjectNames names;
    const auto comp = root.child("Composition");
    auto collect = [&](const char* repository, const char* tag, std::map<std::string, std::string>& into) {
        for (auto e : comp.child(repository).children(tag)) into[e.attribute("ID").value()] = e.child_value("Name");
    };
    collect("SegmentRepository", "Segment", names.segments);
    collect("ThemeRepository", "Theme", names.themes);
    collect("CueRepository", "Cue", names.cues);
    collect("ParameterRepository", "Parameter", names.parameters);
    FmodNode n;
    n.kind = "project";
    n.name = n.key = label_of(root);
    read_element(n, root, "", names, false);
    return n;
}

std::vector<FmodChange> fmod_diff(const FmodNode& before, const FmodNode& after) {
    std::vector<FmodChange> all;
    compare(before, after, "", all);

    // Which values each setting has, by kind of object.
    using Setting = std::pair<std::string, std::string>;
    using Values = std::map<Setting, std::map<std::string, size_t>>;
    std::map<std::string, size_t> objects_before, objects_after;
    auto collect = [](const auto& self, const FmodNode& n, Values& into, std::map<std::string, size_t>& objects) -> void {
        ++objects[n.kind];
        for (const auto& f : n.fields) ++into[{n.kind, f.name}][f.value];
        for (const auto& c : n.children) self(self, c, into, objects);
    };
    Values in_before, in_after;
    collect(collect, before, in_before, objects_before);
    collect(collect, after, in_after, objects_after);

    // Two .fev files of one version have the same settings, so what only one has was set by hand.
    auto version = [](const FmodNode& n) {
        for (const auto& f : n.fields)
            if (f.name == "format version") return f.value;
        return std::string();
    };
    const bool same_version = !version(before).empty() && version(before) == version(after);

    std::vector<FmodChange> out;
    for (auto& c : all) {
        const Setting s{c.kind, c.field};
        const bool added = c.type == FmodChange::Type::Added;
        if (!same_version && !c.field.empty() && (added || c.type == FmodChange::Type::Removed) &&
            !(added ? in_before : in_after).count(s)) {
            const auto& values = (added ? in_after : in_before)[s];
            size_t total = 0;
            for (const auto& [value, n] : values) total += n;
            const size_t same = values.at(added ? c.after : c.before);
            // A Designer version writes its settings on the objects in general; on a few, someone did.
            const size_t objects = (added ? objects_after : objects_before)[c.kind];
            if (same * 2 > total && total * 2 > objects) c.editor_only = c.filled_in = true;
        }
        c.rounding = c.type == FmodChange::Type::Changed && same_to_6_digits(c.before, c.after);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<FmodLengthRisk> fmod_length_risks(std::string_view xml) {
    pugi::xml_document doc;
    const auto comp = load_project(doc, xml).child("Composition");
    std::map<std::string, std::string> noted;
    for (auto f : comp.child("SharedFile").children("FileRef"))
        noted[f.attribute("Path").value()] = f.child_value("Length");
    std::vector<FmodLengthRisk> out;
    for (auto s : comp.child("SegmentRepository").children("Segment")) {
        const double bpm = std::atof(s.child_value("BeatsPerMinute"));
        if (bpm <= 0) continue;
        // The longest file decides.
        std::string file, length;
        double seconds = 0;
        for (auto f : s.children("Filename")) {
            const auto it = noted.find(f.child_value());
            if (it != noted.end() && std::atof(it->second.c_str()) > seconds) {
                file = it->first;
                length = it->second;
                seconds = std::atof(length.c_str());
            }
        }
        if (seconds <= 0) continue;
        // Half a unit in the 6th digit, in beats.
        const double digit = std::pow(10.0, std::floor(std::log10(seconds)) - 5) / 2;
        const double beats = seconds * bpm / 60, whole = std::floor(beats);
        if (std::abs(beats - whole - 0.5) > digit * bpm / 60 * 1.01) continue;
        out.push_back({s.child_value("Name") + std::string(" (") + s.attribute("ID").value() + ")", file, length,
                       whole * 60 / bpm, (whole + 1) * 60 / bpm});
    }
    return out;
}

} // namespace lu::assets
