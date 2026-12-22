#include "fmod/fdp/fdp_writer.h"
#include "fmod/fdp/fdp_music.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <variant>

namespace lu::assets {

namespace {

// ── Text helpers ─────────────────────────────────────────────────────────────

std::string xml_escape(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        default: o += c;
        }
    }
    return o;
}

// Shortest decimal that reads back as exactly this float.
std::string fstr(float v) {
    if (v == 0.0f) return "0";
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, res.ptr);
}

// Whether Designer writes this number back as it is: it saves 6 digits.
bool survives_save(float v) {
    char buf[32];
    snprintf(buf, sizeof buf, "%.6g", static_cast<double>(v));
    return std::strtof(buf, nullptr) == v;
}

std::string dstr(double v) {
    if (v == 0.0) return "0";
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, res.ptr);
}

// Designer stores linear gain in the FEV and dB in the project: gain = 10^(dB/20).
// Find the dB text whose conversion gives back exactly `gain` (as a float).
std::string db_from_gain(float gain) {
    if (gain == 1.0f) return "0";
    if (gain <= 0.0f) return "-80";
    double db = 20.0 * std::log10(static_cast<double>(gain));
    std::string s = dstr(db);
    for (int digits = 1; digits <= 17; ++digits) {
        char buf[64];
        snprintf(buf, sizeof buf, "%.*g", digits, db);
        double back = std::pow(10.0, std::strtod(buf, nullptr) / 20.0);
        if (static_cast<float>(back) == gain) return buf;
    }
    return s;
}

// The event's volume randomization: Designer stores 1 - 10^(dB/20).
std::string db_from_volume_randomization(float vr) {
    if (vr == 0.0f) return "0";
    double db = 20.0 * std::log10(1.0 - static_cast<double>(vr));
    for (int digits = 1; digits <= 17; ++digits) {
        char buf[64];
        snprintf(buf, sizeof buf, "%.*g", digits, db);
        double v = std::strtod(buf, nullptr);
        if (static_cast<float>(1.0 - std::pow(10.0, v / 20.0)) == vr) return buf;
        if (1.0f - static_cast<float>(std::pow(10.0, v / 20.0)) == vr) return buf;
    }
    return dstr(db);
}

std::string guid_str(const uint8_t g[16]) {
    char buf[40];
    snprintf(buf, sizeof buf,
             "{%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x}",
             g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6], g[8], g[9], g[10], g[11], g[12],
             g[13], g[14], g[15]);
    return buf;
}

// Deterministic GUID for objects whose GUID the FEV does not keep.
std::string guid_for(const std::string& kind, const std::string& path) {
    uint64_t h1 = 1469598103934665603ULL, h2 = 1099511628211ULL ^ 0x9e3779b97f4a7c15ULL;
    for (char c : kind + "\x1f" + path) {
        h1 = (h1 ^ static_cast<uint8_t>(c)) * 1099511628211ULL;
        h2 = (h2 ^ static_cast<uint8_t>(c)) * 0x100000001b3ULL + 0x632be59bd9b4e019ULL;
    }
    uint8_t g[16];
    std::memcpy(g, &h1, 8);
    std::memcpy(g + 8, &h2, 8);
    g[7] = static_cast<uint8_t>((g[7] & 0x0f) | 0x40);  // version 4 shape
    g[8] = static_cast<uint8_t>((g[8] & 0x3f) | 0x80);
    return guid_str(g);
}

struct Xml {
    std::ostringstream o;
    void open(const char* t) { o << '<' << t << ">\n"; }
    void close(const char* t) { o << "</" << t << ">\n"; }
    void tag(const char* t, const std::string& v) { o << '<' << t << '>' << xml_escape(v) << "</" << t << ">\n"; }
    void tag(const char* t, int v) { tag(t, std::to_string(v)); }
    void tagf(const char* t, float v) { tag(t, fstr(v)); }
    void line(const std::string& raw) { o << raw << '\n'; }
};

float f32_of(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

uint32_t u32_of(const uint8_t r[4]) {
    uint32_t v;
    std::memcpy(&v, r, 4);
    return v;
}

const char* max_playback_behavior_event(FevEventMaxPlaybackBehavior b) {
    switch (b) {
    case FevEventMaxPlaybackBehavior::STEAL_OLDEST: return "Steal_oldest";
    case FevEventMaxPlaybackBehavior::STEAL_NEWEST: return "Steal_newest";
    case FevEventMaxPlaybackBehavior::STEAL_QUIETEST: return "Steal_quietest";
    case FevEventMaxPlaybackBehavior::JUST_FAIL: return "Just_fail";
    case FevEventMaxPlaybackBehavior::JUST_FAIL_IF_QUIETEST: return "Just_fail_if_quietest";
    }
    return "Steal_oldest";
}

const char* max_playback_behavior_category(FevMaxPlaybackBehavior b) {
    switch (b) {
    case FevMaxPlaybackBehavior::STEAL_OLDEST: return "Steal_oldest";
    case FevMaxPlaybackBehavior::STEAL_NEWEST: return "Steal_newest";
    case FevMaxPlaybackBehavior::STEAL_QUIETEST: return "Steal_quietest";
    case FevMaxPlaybackBehavior::JUST_FAIL: return "Just_fail";
    case FevMaxPlaybackBehavior::JUST_FAIL_IF_QUIETEST: return "Just_fail_if_quietest";
    }
    return "Steal_oldest";
}

const char* play_mode_name(FevPlayMode m) {
    switch (m) {
    // Designer's "sequential" restarts the list when the event restarts (stored as 3);
    // "sequentialnoeventrestart" is the plain sequential mode (stored as 0).
    case FevPlayMode::SEQUENTIAL: return "sequentialnoeventrestart";
    case FevPlayMode::RANDOM: return "random";
    case FevPlayMode::RANDOM_NO_REPEAT: return "randomnorepeat";
    case FevPlayMode::SEQUENTIAL_EVENT_RESTART: return "sequential";
    case FevPlayMode::SHUFFLE: return "shuffle";
    case FevPlayMode::PROGRAMMER_SELECTED: return "programmerselected";
    case FevPlayMode::SHUFFLE_GLOBAL: return "shuffleglobal";
    case FevPlayMode::SEQUENTIAL_GLOBAL: return "sequentialglobal";
    }
    return "sequentialnoeventrestart";
}

// Envelope DSP target name, from the envelope's target bits (FevEffectEnvelope).
std::string envelope_dsp_name(const FevEffectEnvelope& env, const std::vector<FevEffectEnvelope>& layer_envs) {
    static const std::pair<uint32_t, const char*> names[] = {
        {0x0008, "Volume"}, {0x0010, "Pitch"}, {0x0020, "Pan"}, {0x0040, "Time offset"},
        {0x0080, "Surround pan"}, {0x0100, "3D Speaker spread"}, {0x0200, "Reverb Level"},
        {0x0400, "3D Pan Level"}, {0x0800, "Reverb Balance"}, {0x1000, "Spawn Intensity"},
        {0x2000, "Occlusion"},
    };
    for (const auto& [bit, name] : names) {
        if (env.envelope_flags & bit) return name;
    }
    if (env.envelope_flags & 0x00ff0000) return "Channel Mix";
    if (!env.name.empty()) return env.name;
    // A plugin effect's other parameters name the effect on their parent only.
    if (env.parent_envelope_index >= 0 &&
        static_cast<size_t>(env.parent_envelope_index) < layer_envs.size()) {
        return layer_envs[env.parent_envelope_index].name;
    }
    return "";
}

// ── Writer ───────────────────────────────────────────────────────────────────

struct Writer {
    const FevFile& fev;
    const FdpWriteOptions& opt;
    Xml x;
    FdpMusic music;
    std::vector<FdpMusicFile> music_files;
    FdpWriteReport* report;

    void note(const std::string& n) {
        if (report) report->changed.push_back(n);
    }

    void category(const FevEventCategory& c, const std::string& path) {
        x.open("eventcategory");
        x.tag("name", c.name);
        x.tag("guid", guid_for("eventcategory", path));
        x.tag("volume_db", db_from_gain(c.volume));
        x.tag("pitch", fstr(c.pitch * 4.0f));
        x.tag("maxplaybacks", c.max_streams);
        x.tag("maxplaybacks_behavior", max_playback_behavior_category(c.max_playback_behavior));
        x.tag("notes", "");
        x.tag("open", 0);
        for (const auto& sub : c.subcategories) category(sub, path + "/" + sub.name);
        x.close("eventcategory");
    }

    // Sound definitions are named by their full path ("/folder/name"); Designer
    // keeps them in a folder tree under "master".
    struct Folder {
        std::map<std::string, Folder> sub;
        std::vector<std::string> order;      // folder names in first-seen order
        std::vector<size_t> sounddefs;       // indices into fev.sound_definitions
    };

    void sounddef(size_t index) {
        const auto& sd = fev.sound_definitions[index];
        const auto& cfg = fev.sound_definition_configs.at(sd.config_index);
        x.open("sounddef");
        x.tag("name", sd_names[index]);
        x.tag("guid", guid_for("sounddef", sd_keys[index]));
        x.tag("type", play_mode_name(cfg.play_mode));
        x.tag("spawntime_min", static_cast<int>(cfg.spawn_time_min));
        x.tag("spawntime_max", static_cast<int>(cfg.spawn_time_max));
        x.tag("spawn_max", static_cast<int>(cfg.maximum_spawned_sounds));
        x.tag("mode", 0);
        x.tag("pitch", fstr(cfg.pitch * 4.0f));
        x.tag("pitch_randmethod", static_cast<int>(cfg.pitch_rand_method));
        x.tag("pitch_random_min", fstr(cfg.pitch_random_min * 4.0f));
        x.tag("pitch_random_max", fstr(cfg.pitch_random_max * 4.0f));
        x.tag("pitch_randomization", fstr(cfg.pitch_randomization * 4.0f));
        x.tag("pitch_recalculate", static_cast<int>(cfg.pitch_randomization_behavior));
        x.tag("volume_db", db_from_gain(cfg.volume));
        x.tag("volume_randmethod", static_cast<int>(cfg.volume_rand_method));
        x.tag("volume_random_min", db_from_gain(cfg.volume_random_min));
        x.tag("volume_random_max", db_from_gain(cfg.volume_random_max));
        x.tag("volume_randomization", db_from_gain(cfg.volume_randomization));
        x.tag("position_randomization", fstr(cfg.threed_position_randomization));
        x.tag("trigger_delay_min", static_cast<int>(cfg.trigger_delay_min));
        x.tag("trigger_delay_max", static_cast<int>(cfg.trigger_delay_max));
        x.tag("spawncount", static_cast<int>(cfg.spawn_count));
        x.tag("notes", "");
        for (const auto& wf : sd.waveforms) {
            if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params)) {
                x.open("waveform");
                x.tag("filename", wp->filename);
                x.tag("soundbankname", wp->bank_name);
                x.tag("weight", static_cast<int>(wf.weight));
                x.tag("percentagelocked", 0);
                x.close("waveform");
            } else if (const auto* op = std::get_if<FevOscillatorParams>(&wf.params)) {
                x.open("oscillator");
                x.tag("type", static_cast<int>(op->type));
                x.tag("frequency", fstr(op->frequency));
                x.tag("weight", static_cast<int>(wf.weight));
                x.tag("percentagelocked", 0);
                x.close("oscillator");
            } else if (wf.type == FevWaveformType::DONT_PLAY) {
                x.open("nullentry");
                x.tag("weight", static_cast<int>(wf.weight));
                x.tag("percentagelocked", 0);
                x.close("nullentry");
            } else if (wf.type == FevWaveformType::PROGRAMMER) {
                x.open("programmer");
                x.tag("weight", static_cast<int>(wf.weight));
                x.tag("percentagelocked", 0);
                x.close("programmer");
            }
        }
        x.close("sounddef");
    }

    void folder(const std::string& name, const Folder& f, const std::string& path) {
        x.open("sounddeffolder");
        x.tag("name", name);
        x.tag("guid", guid_for("sounddeffolder", path));
        x.tag("open", 0);
        for (const auto& sub : f.order) folder(sub, f.sub.at(sub), path + "/" + sub);
        for (size_t i : f.sounddefs) sounddef(i);
        x.close("sounddeffolder");
    }

    // Sound definition names as written. Older Designers built FEVs with two
    // definitions of one name; Designer 4.32 keeps such names as they are and still
    // ties each event sound to its own definition (live emotes.fev and
    // creatures_organic.fev, whose events play both namesakes, build back
    // byte-identical). Only the GUIDs must differ.
    std::vector<std::string> sd_names;
    std::vector<std::string> sd_keys;   // unique per definition, for its GUID

    void name_sounddefs() {
        std::map<std::string, int> seen;
        for (const auto& sd : fev.sound_definitions) {
            std::string key = sd.name;
            for (char& c : key) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            int n = ++seen[key];
            sd_names.push_back(sd.name);
            sd_keys.push_back(n == 1 ? sd.name : sd.name + "#" + std::to_string(n));
        }
    }

    // Whether the bank's FSB sample at the waveform's index carries the waveform's
    // file name (FSB names are the file name without extension, cut to 29 characters).
    bool own_sample(const FevWavetableParams& wp) const {
        auto it = opt.bank_samples.find(wp.bank_name);
        if (it == opt.bank_samples.end() || wp.bank_sample_index >= it->second.size()) return false;
        std::string stem = wp.filename;
        if (size_t sep = stem.find_last_of("/\\"); sep != std::string::npos) stem.erase(0, sep + 1);
        if (size_t dot = stem.find_last_of('.'); dot != std::string::npos) stem.erase(dot);
        std::string name = it->second[wp.bank_sample_index].name;
        stem = stem.substr(0, 29);
        name = name.substr(0, 29);
        auto low = [](std::string v) {
            for (char& c : v) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            return v;
        };
        return !stem.empty() && low(stem) == low(name);
    }

    // Designer 4.32 still writes sound definitions no event uses, but builds only
    // the audio of used ones into the banks (their waveforms keep a bank index of a
    // sample that is not theirs; seen throughout the 1.10.64 FEVs). Older Designers
    // built it all, so in a FEV of theirs a file only unused definitions play has
    // its own FSB sample, which a rebuild drops, and later samples move up. Whether
    // the sample is the file's own is told by its FSB name (the file name without
    // extension, cut to 29 characters); without the bank's FSB it cannot be told.
    void note_unused_audio() {
        std::vector<bool> used(fev.sound_definitions.size(), false);
        std::function<void(const std::vector<FevEventGroup>&)> walk = [&](const std::vector<FevEventGroup>& gs) {
            for (const auto& g : gs) {
                for (const auto& ev : g.events)
                    for (const auto& l : ev.layers)
                        for (const auto& si : l.sound_instances)
                            if (si.sound_definition_index < used.size()) used[si.sound_definition_index] = true;
                walk(g.subgroups);
            }
        };
        walk(fev.event_groups);
        std::set<std::string> played;
        for (size_t i = 0; i < used.size(); ++i)
            if (used[i])
                for (const auto& wf : fev.sound_definitions[i].waveforms)
                    if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params)) played.insert(wp->filename);
        size_t dropped = 0;
        std::set<std::string> seen;
        for (size_t i = 0; i < used.size(); ++i)
            if (!used[i])
                for (const auto& wf : fev.sound_definitions[i].waveforms)
                    if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params);
                        wp && !played.count(wp->filename) && own_sample(*wp) && seen.insert(wp->filename).second)
                        ++dropped;
        if (dropped) {
            note(std::to_string(dropped) + " waveform(s) are played only by sound definitions no event uses; "
                 "Designer 4.32 leaves them out of the banks, so later bank sample indices shift");
        }
        // FSB samples no sound definition and no music segment refers to: the project
        // the FEV was built from listed files in a bank that nothing played, which an
        // older Designer still built. Designer 4.32 leaves such files out (checked by
        // adding them to a bank's list and building), so they cannot be kept.
        size_t orphans = 0;
        for (const auto& [bank, hdrs] : opt.bank_samples) {
            std::vector<bool> ref(hdrs.size());
            for (const auto& sd : fev.sound_definitions)
                for (const auto& wf : sd.waveforms)
                    if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params);
                        wp && wp->bank_name == bank && wp->bank_sample_index < ref.size())
                        ref[wp->bank_sample_index] = true;
            for (const auto& mf : music_files)
                if (mf.bank_name == bank && mf.bank_sample_index < ref.size()) ref[mf.bank_sample_index] = true;
            orphans += static_cast<size_t>(std::count(ref.begin(), ref.end(), false));
        }
        if (orphans) {
            note(std::to_string(orphans) + " FSB sample(s) are not played by any sound definition or music "
                 "segment; Designer 4.32 builds only what is played, so later bank sample indices shift");
        }
    }

    // Designer 4.32 numbers a bank's samples in the byte order of their file paths,
    // with '\\' read as '/', whatever the order of the bank's list: every bank of the
    // 1.10.64 and 0.179.12 FEVs is in that order ("vehicles/car/..." before
    // "vehicles/car2/..."), rebuilding a FEV whose bank is not (an older Designer's)
    // sorts it, and made-up music file names under "music\\" sort among "music/" ones. A FEV in another order cannot be kept. Only samples
    // that are their waveform's own count (an unused definition's waveform keeps an
    // index that is not its own; see note_unused_audio).
    void note_bank_order() {
        std::map<std::string, std::map<uint32_t, std::string>> banks;   // bank -> index -> first path
        auto add = [&](const std::string& bank, uint32_t index, std::string file) {
            std::replace(file.begin(), file.end(), '\\', '/');
            auto& at = banks[bank];
            if (auto it = at.find(index); it == at.end() || file < it->second) at[index] = std::move(file);
        };
        for (const auto& sd : fev.sound_definitions)
            for (const auto& wf : sd.waveforms)
                if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params);
                    wp && (!opt.bank_samples.count(wp->bank_name) || own_sample(*wp)))
                    add(wp->bank_name, wp->bank_sample_index, wp->filename);
        for (const auto& mf : music_files) add(mf.bank_name, mf.bank_sample_index, mf.filename);
        for (const auto& [bank, files] : banks) {
            const std::string* last = nullptr;
            for (const auto& [index, file] : files) {
                if (last && file < *last) {
                    note("bank " + bank + " is not in file path order; Designer 4.32 numbers a bank's samples in "
                         "that order, so its bank sample indices change");
                    break;
                }
                last = &file;
            }
        }
    }

    void sounddefs() {
        note_unused_audio();
        note_bank_order();
        name_sounddefs();
        Folder root;
        for (size_t i = 0; i < fev.sound_definitions.size(); ++i) {
            const std::string& n = sd_names[i];
            Folder* f = &root;
            size_t start = (!n.empty() && n[0] == '/') ? 1 : 0;
            size_t slash;
            while ((slash = n.find('/', start)) != std::string::npos) {
                std::string part = n.substr(start, slash - start);
                if (!f->sub.count(part)) f->order.push_back(part);
                f = &f->sub[part];
                start = slash + 1;
            }
            f->sounddefs.push_back(i);
        }
        // Designer builds sound definitions in folder order (a folder's subfolders,
        // then its own). Older Designers kept another order, which a project cannot
        // express: the FEV then lists the same definitions in another order.
        std::vector<size_t> built;
        std::function<void(const Folder&)> walk = [&](const Folder& f) {
            for (const auto& sub : f.order) walk(f.sub.at(sub));
            built.insert(built.end(), f.sounddefs.begin(), f.sounddefs.end());
        };
        walk(root);
        for (size_t i = 0; i < built.size(); ++i) {
            if (built[i] != i) {
                note("sound definitions: the FEV's order (" + fev.sound_definitions[i].name +
                     " at " + std::to_string(i) + ") is not folder order; they will build in folder order");
                break;
            }
        }
        folder("master", root, "master");
    }

    std::string sounddef_name(uint16_t index) {
        return index < sd_names.size() ? sd_names[index] : "";
    }

    void sound_instance(const FevSoundInstance& s) {
        x.open("sound");
        x.tag("name", sounddef_name(s.sound_definition_index));
        x.tag("x", fstr(s.start_position));
        x.tag("width", fstr(s.length));
        x.tag("startmode", static_cast<int>(s.start_mode));
        // The stored word: loop mode in the low bits, 0x200 = autopitch follows the
        // layer's control parameter (Designer's <autopitchparameter>).
        uint32_t lm = static_cast<uint32_t>(s.loop_mode);
        x.tag("loopmode", static_cast<int>(lm & ~0x200u));
        x.tag("loopcount2", s.loop_count);
        x.tag("autopitchenabled", static_cast<int>(s.autopitch_enabled) == 1 ? 1 : 0);
        x.tag("autopitchparameter", (lm & 0x200u) ? 1 : 0);
        x.tag("autopitchreference", fstr(s.autopitch_reference));
        x.tag("autopitchatzero", fstr(s.autopitch_at_min));
        x.tag("finetune", fstr(s.fine_tune));
        x.tag("volume", fstr(s.volume));
        x.tag("fadeintype", static_cast<int>(s.fade_in_type));
        x.tag("fadeouttype", static_cast<int>(s.fade_out_type));
        x.close("sound");
    }

    void envelope(const FevLayer& l, size_t index, const FevEvent& ev) {
        const FevEffectEnvelope& env = l.effect_envelopes[index];
        x.open("envelope");
        char nm[16];
        snprintf(nm, sizeof nm, "env%03zu", index);
        x.tag("name", nm);
        x.tag("dsp_name", envelope_dsp_name(env, l.effect_envelopes));
        x.tag("dsp_paramindex", env.dsp_effect_index);
        x.tag("colour", "#80c040");
        if (env.parent_envelope_index >= 0) {
            snprintf(nm, sizeof nm, "env%03d", env.parent_envelope_index);
            x.tag("parentname", nm);
        }
        for (const auto& p : env.points) {
            if (report && (!survives_save(p.position) || !survives_save(p.value))) ++report->points_rounded_on_save;
            x.tag("point", fstr(p.position) + "," + fstr(p.value) + ",0," +
                               std::to_string(static_cast<uint32_t>(p.curve_shape)));
        }
        std::string param;
        if (env.control_parameter_index >= 0 &&
            static_cast<size_t>(env.control_parameter_index) < ev.parameters.size()) {
            param = ev.parameters[env.control_parameter_index].name;
        }
        x.tag("parametername", param);
        x.tag("controlparameter", param);
        x.tag("_PC_enable", 1);
        x.tag("mute", (env.envelope_flags & 1) ? 1 : 0);
        x.tag("visible", 1);
        x.tag("hidden", 0);
        x.tag("fromtemplate", "Unknown");
        x.tag("mappingmethod", static_cast<int>(env.enabled));
        // The Channel Mix target channel bits (0x30000 << 2 * channel) are the
        // envelope's <flags>; the low bits are derived from the other settings.
        x.tag("flags", static_cast<int>(env.envelope_flags & 0xffff0000u));
        x.tag("exflags", 0);
        x.close("envelope");
    }

    // Envelopes the project has but the FEV does not: ones switched off for PC
    // (<_PC_enable>0) are left out of the build yet still counted in their
    // parameter's envelope_count. Their content is gone; what is written here is a
    // flat Volume envelope on the same parameter, switched off, so the count holds.
    std::vector<std::vector<int>> disabled_envelopes_per_layer(const FevEvent& ev) {
        // An event whose layers are all switched off has none in the FEV: the
        // envelopes then go on one layer that is switched off too.
        std::vector<std::vector<int>> out(std::max<size_t>(ev.layers.size(), 1));
        size_t next = 0;
        for (size_t p = 0; p < ev.parameters.size(); ++p) {
            uint32_t present = 0;
            for (const auto& l : ev.layers)
                for (const auto& env : l.effect_envelopes)
                    if (env.control_parameter_index == static_cast<int32_t>(p)) ++present;
            for (uint32_t k = present; k < ev.parameters[p].envelope_count; ++k) {
                out[next % out.size()].push_back(static_cast<int>(p));
                ++next;
            }
        }
        return out;
    }

    void disabled_envelope(size_t index, const std::string& param) {
        x.open("envelope");
        char nm[16];
        snprintf(nm, sizeof nm, "env%03zu", index);
        x.tag("name", nm);
        x.tag("dsp_name", "Volume");
        x.tag("dsp_paramindex", 0);
        x.tag("colour", "#808080");
        x.tag("point", "0,1,0,1");
        x.tag("point", "1,1,0,1");
        x.tag("parametername", param);
        x.tag("controlparameter", param);
        x.tag("_PC_enable", 0);
        x.tag("mute", 0);
        x.tag("visible", 1);
        x.tag("hidden", 0);
        x.tag("fromtemplate", "Unknown");
        x.tag("mappingmethod", 0);
        x.tag("flags", 0);
        x.tag("exflags", 0);
        x.close("envelope");
    }

    void layer(const FevLayer& l, size_t index, const FevEvent& ev, bool simple,
               const std::vector<int>& disabled, bool enabled = true) {
        x.open("layer");
        char nm[16];
        snprintf(nm, sizeof nm, "layer%02zu", index);
        x.tag("name", nm);
        x.tag("height", 100);
        x.tag("envelope_nextid", static_cast<int>(l.effect_envelopes.size() + disabled.size()));
        x.tag("mute", 0);
        x.tag("solo", 0);
        x.tag("soundlock", 0);
        x.tag("envlock", 0);
        x.tag("priority", simple ? -1 : l.priority);
        if (!simple && l.control_parameter_index >= 0 &&
            static_cast<size_t>(l.control_parameter_index) < ev.parameters.size()) {
            x.tag("controlparameter", ev.parameters[l.control_parameter_index].name);
        }
        for (const auto& s : l.sound_instances) sound_instance(s);
        for (size_t i = 0; i < l.effect_envelopes.size(); ++i) envelope(l, i, ev);
        for (size_t k = 0; k < disabled.size(); ++k) {
            disabled_envelope(l.effect_envelopes.size() + k, ev.parameters[disabled[k]].name);
        }
        x.tag("_PC_enable", enabled ? 1 : 0);
        x.close("layer");
    }

    void parameter(const FevEventParameter& p, const std::string& event_path) {
        x.open("parameter");
        x.tag("name", p.name);
        x.tag("guid", guid_for("parameter", event_path + "/" + p.name));
        uint32_t f = u32_of(p.flags.raw);
        x.tag("primary", (f & 1) ? 1 : 0);
        x.tag("loopmode", (f & 4) ? 1 : (f & 8) ? 2 : 0);
        x.tag("rangeunits", "None");
        x.tagf("rangemin", p.minimum_value);
        x.tagf("rangemax", p.maximum_value);
        x.tag("rangespacing", "0.1");
        x.tag("keyoffonsilence", (f & 0x40) ? 1 : 0);
        x.tagf("velocity", p.velocity);
        x.tagf("seekspeed", p.seek_speed);
        for (float v : p.sustain_points) {
            x.open("sustainpoint");
            x.tag("enabled", 1);
            x.tag("value", fstr(v));
            x.close("sustainpoint");
        }
        x.close("parameter");
    }

    void event(const FevEvent& ev, const std::string& path) {
        bool simple = ev.event_type == FevEventType::SIMPLE;
        x.open("event");
        x.tag("name", ev.name);
        x.tag("guid", guid_str(ev.guid));
        x.tag("parameter_nextid", static_cast<int>(ev.parameters.size()));
        auto disabled = disabled_envelopes_per_layer(ev);
        bool off_layer = ev.layers.empty() && !disabled[0].empty();
        x.tag("layer_nextid", static_cast<int>(ev.layers.size() + (off_layer ? 1 : 0)));
        for (size_t i = 0; i < ev.layers.size(); ++i) layer(ev.layers[i], i, ev, simple, disabled[i]);
        if (off_layer) layer(FevLayer{}, 0, ev, simple, disabled[0], false);
        for (const auto& p : ev.parameters) parameter(p, path);
        x.tag("car_rpm", 0);
        x.tag("car_rpmsmooth", "0.075");
        x.tag("car_loadsmooth", "0.05");
        x.tag("car_loadscale", 6);
        x.tag("car_dialog", 0);
        x.tag("volume_db", db_from_gain(ev.volume));
        x.tag("pitch", fstr(ev.pitch * 4.0f));
        x.tag("pitch_units", "Octaves");
        x.tag("pitch_randomization", fstr(ev.pitch_randomization * 4.0f));
        uint32_t ef = u32_of(ev.event_flags.raw);
        x.tag("pitch_randomization_units", (ef & 0x80000000u) ? "Tones" : (ef & 0x40000000u) ? "Semitones" : "Octaves");
        x.tag("volume_randomization", db_from_volume_randomization(ev.volume_randomization));
        x.tag("priority", ev.priority);
        x.tag("maxplaybacks", static_cast<int>(ev.max_playbacks));
        x.tag("maxplaybacks_behavior", max_playback_behavior_event(ev.max_playbacks_behavior));
        x.tag("stealpriority", static_cast<int>(ev.steal_priority));
        uint32_t m = u32_of(ev.threed_flags.raw);
        x.tag("mode", (m & 0x10) ? "x_3d" : "x_2d");
        x.tag("ignoregeometry", (m & 0x40000000) ? "Yes" : "No");
        x.tag("rolloff", (m & 0x04000000) ? "Custom" : (m & 0x00200000) ? "Linear" : "Logarithmic");
        x.tag("mindistance", fstr(ev.threed_min_distance));
        float max_distance = ev.threed_max_distance;
        if ((m & 0x10) && max_distance < ev.threed_min_distance) {
            // Older Designers built 3D events with a max distance below the min one;
            // 4.32 refuses to ("'3D Min Distance' must be less than or equal to '3D
            // Max Distance' when 'Mode' is 3d").
            max_distance = ev.threed_min_distance;
            note(path + ": 3D max distance " + fstr(ev.threed_max_distance) + " is below the min distance " +
                 fstr(ev.threed_min_distance) + ", which Designer 4.32 cannot build; set to the min distance");
        }
        x.tag("maxdistance", fstr(max_distance));
        x.tag("headrelative", (m & 0x00040000) ? "Head_relative" : "World_relative");
        {
            // Designer 4.32 always sets one relative bit (head 0x40000 / world 0x80000)
            // and one rolloff bit (log 0x100000 / linear 0x200000 / custom 0x4000000);
            // some events older Designers built have neither.
            const uint32_t mask = 0x00040000 | 0x00080000 | 0x00100000 | 0x00200000 | 0x04000000;
            uint32_t want = ((m & 0x00040000) ? 0x00040000u : 0x00080000u) |
                            ((m & 0x04000000) ? 0x04000000u : (m & 0x00200000) ? 0x00200000u : 0x00100000u);
            if ((m & mask) != want) {
                char buf[96];
                snprintf(buf, sizeof buf, ": 3D flags 0x%08x will build as 0x%08x", m, (m & ~mask) | want);
                note(path + buf);
            }
        }
        x.tag("oneshot", (u32_of(ev.event_flags.raw) & 0x00080000) ? "Yes" : "No");
        x.tag("istemplate", "No");
        x.tag("usetemplate", "None");
        x.tag("notes", "None");
        x.tag("category", ev.category);
        x.tag("position_randomization", static_cast<int>(ev.threed_position_randomization));
        x.tagf("speaker_l", ev.speaker_l);
        x.tagf("speaker_c", ev.speaker_c);
        x.tagf("speaker_r", ev.speaker_r);
        x.tagf("speaker_ls", ev.speaker_ls);
        x.tagf("speaker_rs", ev.speaker_rs);
        x.tagf("speaker_lb", ev.speaker_lr);
        x.tagf("speaker_rb", ev.speaker_rr);
        x.tagf("speaker_lfe", ev.speaker_lfe);
        x.tag("speaker_config", 0);
        x.tag("speaker_pan_r", 1);
        x.tag("speaker_pan_theta", 0);
        x.tagf("cone_inside_angle", ev.threed_cone_inside_angle);
        x.tagf("cone_outside_angle", ev.threed_cone_outside_angle);
        x.tag("cone_outside_volumedb", db_from_gain(ev.threed_cone_outside_volume));
        x.tagf("doppler_scale", ev.threed_doppler_factor);
        x.tagf("reverbdrylevel_db", ev.reverb_dry_level);
        x.tagf("reverblevel_db", ev.reverb_wet_level);
        x.tagf("speaker_spread", ev.threed_speaker_spread);
        x.tagf("panlevel3d", ev.threed_pan_level);
        x.tag("fadein_time", ev.fade_in_time);
        x.tag("fadeout_time", ev.fade_out_time);
        x.tagf("spawn_intensity", ev.spawn_intensity);
        x.tagf("spawn_intensity_randomization", ev.spawn_intensity_randomization);
        for (const auto& up : ev.user_properties) user_property(up, path);
        x.close("event");
    }

    // <userproperty>: name, guid, description, then the value in data_int /
    // data_float / data_string (tag names from fmod_designercl.exe 4.32.09).
    void user_property(const FevUserProperty& up, const std::string& owner) {
        x.open("userproperty");
        x.tag("name", up.name);
        x.tag("guid", guid_for("userproperty", owner + "/" + up.name));
        x.tag("description", "");
        switch (up.type) {
        case FevUserPropertyType::INTEGER:
            x.tag("data_int", std::to_string(static_cast<int32_t>(std::get<uint32_t>(up.value))));
            break;
        case FevUserPropertyType::FLOAT:
            x.tag("data_float", fstr(std::get<float>(up.value)));
            break;
        case FevUserPropertyType::STRING:
            x.tag("data_string", std::get<std::string>(up.value));
            break;
        }
        x.close("userproperty");
    }

    void group(const FevEventGroup& g, const std::string& path) {
        x.open("eventgroup");
        x.tag("name", g.name);
        x.tag("guid", guid_for("eventgroup", path));
        x.tag("eventgroup_nextid", static_cast<int>(g.subgroups.size()));
        x.tag("event_nextid", static_cast<int>(g.events.size()));
        x.tag("open", 0);
        x.tag("notes", "");
        for (const auto& up : g.user_properties) user_property(up, path);
        for (const auto& sub : g.subgroups) group(sub, path + "/" + sub.name);
        for (const auto& ev : g.events) event(ev, path + "/" + ev.name);
        x.close("eventgroup");
    }

    const char* bank_type(FevBankLoadMode m) {
        switch (m) {
        case FevBankLoadMode::STREAM_FROM_DISK: return "Stream";
        case FevBankLoadMode::DECOMPRESS_INTO_MEMORY: return "DecompressedSample";
        case FevBankLoadMode::LOAD_INTO_MEMORY: return "Sample";
        }
        return "Sample";
    }

    // The bank's waveforms, in FSB sample order (FevWavetableParams::bank_sample_index).
    void bank_waveforms(const FevBank& b) {
        // Several files can share one FSB sample: Designer stores identical audio once.
        std::multimap<uint32_t, std::string> files;
        std::set<std::string> seen;
        for (const auto& sd : fev.sound_definitions)
            for (const auto& wf : sd.waveforms)
                if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params);
                    wp && wp->bank_name == b.name && seen.insert(wp->filename).second)
                    files.emplace(wp->bank_sample_index, wp->filename);
        for (const auto& mf : music_files)
            if (mf.bank_name == b.name && seen.insert(mf.filename).second)
                files.emplace(mf.bank_sample_index, mf.filename);
        const std::vector<FsbSampleHeader>* hdrs = nullptr;
        if (auto it = opt.bank_samples.find(b.name); it != opt.bank_samples.end()) hdrs = &it->second;
        const std::vector<int>* quality = nullptr;
        if (auto it = opt.sample_quality.find(b.name); it != opt.sample_quality.end()) quality = &it->second;
        for (const auto& [index, file] : files) {
            const FsbSampleHeader* h = (hdrs && index < hdrs->size()) ? &(*hdrs)[index] : nullptr;
            x.open("waveform");
            x.tag("filename", file);
            x.tag("guid", guid_for("waveform", file));
            x.tag("mindistance", h ? fstr(h->min_distance) : "1");
            x.tag("maxdistance", h ? fstr(h->max_distance) : "10000");
            x.tag("deffreq", h ? static_cast<int>(h->default_freq) : 44100);
            x.tag("defvol", h ? fstr(h->default_vol) : "1");
            x.tag("defpan", h ? std::to_string(h->default_pan) : "0");
            x.tag("defpri", h ? static_cast<int>(h->default_pri) : 128);
            x.tag("xmafiltering", 0);
            x.tag("channelmode", 0);
            x.tag("quality_crossplatform", 0);
            x.tag("quality", (quality && index < quality->size()) ? (*quality)[index] : -1);
            x.tag("optimisedratereduction", 100);
            x.tag("enableratereduction", 1);
            x.tag("notes", "");
            x.close("waveform");
        }
    }

    void soundbank(const FevBank& b) {
        FdpBankSettings s;
        if (auto it = opt.banks.find(b.name); it != opt.banks.end()) s = it->second;
        x.open("soundbank");
        x.tag("name", b.name);
        x.tag("guid", guid_for("soundbank", b.name));
        x.tag("load_into_rsx", 0);
        x.tag("disable_seeking", 0);
        x.tag("enable_syncpoints", 1);
        x.tag("hasbuiltwithsyncpoints", 0);
        x.tag("_PC_banktype", bank_type(b.load_mode));
        x.tag("notes", "");
        x.tag("rebuild", 1);
        bank_waveforms(b);
        x.tag("_PC_format", s.format);
        x.tag("_PC_quality", s.quality);
        x.tag("_PC_optimisesamplerate", s.optimise_sample_rate);
        x.tag("_PC_forcesoftware", s.force_software);
        x.tag("_PC_maxstreams", b.max_streams);
        x.close("soundbank");
    }

    // A reverb definition: Designer 4.32 keeps these _PC_ settings; the FEV's other
    // reverb fields (environment size and diffusion, echo, modulation, air
    // absorption, pans, flags) are constants it fills in.
    void reverbdef(const FevReverbDefinition& r) {
        x.open("reverbdef");
        x.tag("name", r.name);
        x.tag("guid", guid_for("reverbdef", r.name));
        x.tag("_PC_preset", 0);
        x.tag("_PC_instance", r.instance);
        x.tag("_PC_environment", r.environment);
        x.tag("_PC_room", r.room);
        x.tag("_PC_room_hf", r.room_hf);
        x.tagf("_PC_room_rolloff", r.room_rolloff_factor);
        x.tagf("_PC_decay_time", r.decay_time);
        x.tagf("_PC_decay_hf_ratio", r.decay_hf_ratio);
        x.tag("_PC_reflections", r.reflections);
        x.tagf("_PC_reflect_delay", r.reflections_delay);
        x.tag("_PC_reverb", r.reverb);
        x.tagf("_PC_reverb_delay", r.reverb_delay);
        x.tagf("_PC_diffusion", r.diffusion);
        x.tagf("_PC_density", r.density);
        x.tagf("_PC_hf_reference", r.hf_reference);
        x.tagf("_PC_room_lf", r.room_lf);
        x.tagf("_PC_lf_reference", r.lf_reference);
        x.tag("notes", "");
        x.close("reverbdef");
    }

    bool has_music() const {
        for (const auto& item : fev.music_data.items)
            for (const auto& chunk : item.chunks) {
                if (chunk.type != "comp") return true;
                const auto* body = std::get_if<std::vector<FevMusicDataItem>>(&chunk.body);
                if (body && !body->empty()) return true;
            }
        return !fev.music_data.unparsed.empty();
    }

    // ── Interactive music (<Composition>) ───────────────────────────────────

    void conditions(const std::vector<FdpMusicCondition>& cond) {
        if (cond.empty()) {
            x.line("<Condition/>");
            return;
        }
        x.open("Condition");
        for (const auto& c : cond) {
            if (c.is_parameter) {
                x.open("ParameterCondition");
                x.tag("Parameter", static_cast<int>(c.cprm.param_id));
                x.tag("Test", static_cast<int>(c.cprm.condition_type));
                x.tag("Negated", static_cast<int>(c.cprm.negated));
                x.tagf("FirstArgument", f32_of(c.cprm.value_1));
                x.tagf("SecondArgument", f32_of(c.cprm.value_2));
                x.close("ParameterCondition");
            } else {
                x.open("MusicStateCondition");
                x.tag("Test", static_cast<int>(c.cms.condition_type));
                x.tag("TargetTheme", static_cast<int>(c.cms.theme_id));
                x.tag("TargetCue", static_cast<int>(c.cms.cue_id));
                x.close("MusicStateCondition");
            }
        }
        x.close("Condition");
    }

    void transition_type(uint32_t flags) {
        x.open("TransitionType");
        x.tag("end", (flags & FEV_MUSIC_TRANSITION_AT_SEGMENT_END) ? 1 : 0);
        x.tag("bar", (flags & FEV_MUSIC_TRANSITION_ON_BAR) ? 1 : 0);
        x.tag("beat", (flags & FEV_MUSIC_TRANSITION_ON_BEAT) ? 1 : 0);
        x.close("TransitionType");
    }

    void factory(const char* tag, uint32_t next) {
        x.open(tag);
        x.tag("UID", static_cast<int>(next));
        x.close(tag);
    }

    // Segment names are not in a FEV. A segment is named after the file it plays (its
    // first, "(+N)" when it plays N more), as FMOD's own examples.fdp does; one without
    // files is "segment <id>". Designer allows a name twice; within one theme the id is
    // added to keep them apart.
    static std::map<uint32_t, std::string> segment_names(const FdpMusic& m) {
        std::map<uint32_t, std::string> names;
        std::map<std::pair<uint32_t, std::string>, int> uses;
        for (const auto& s : m.segments) {
            std::string n = "segment " + std::to_string(s.sgmd.segment_id);
            if (!s.files.empty()) {
                std::string stem = s.files[0].substr(s.files[0].find_last_of("/\\") + 1);
                if (auto dot = stem.rfind('.'); dot != std::string::npos && dot > 0) stem.resize(dot);
                if (!stem.empty()) n = stem;
                if (s.files.size() > 1) n += " (+" + std::to_string(s.files.size() - 1) + ")";
            }
            ++uses[{s.sgmd.theme_id, n}];
            names[s.sgmd.segment_id] = n;
        }
        for (const auto& s : m.segments) {
            auto& n = names[s.sgmd.segment_id];
            if (uses[{s.sgmd.theme_id, n}] > 1) n += " [" + std::to_string(s.sgmd.segment_id) + "]";
        }
        return names;
    }

    // Theme names are not in a FEV either; the cues that play a theme are. A theme is
    // named after its cue (its first, "(+N)" when N more play it), or "theme <id>" when
    // no cue does. Several themes of one cue get their ids added.
    static std::map<uint32_t, std::string> theme_names(const FdpMusic& m) {
        std::map<uint32_t, std::string> cue_names(m.cues.begin(), m.cues.end());
        std::map<uint32_t, std::vector<uint32_t>> cues_of;
        for (const auto& sc : m.scenes)
            for (const auto& ci : sc.cue_instances) {
                auto& c = cues_of[ci.condition_id];   // the sheet's (cue, theme) pair
                if (cue_names.count(ci.cue_id) && std::find(c.begin(), c.end(), ci.cue_id) == c.end())
                    c.push_back(ci.cue_id);
            }
        std::map<uint32_t, std::string> names;
        std::map<std::string, int> uses;
        for (const auto& t : m.themes) {
            const uint32_t id = t.thmd.theme_id;
            std::string n = "theme " + std::to_string(id);
            if (const auto& c = cues_of[id]; !c.empty()) {
                n = cue_names[c[0]];
                if (c.size() > 1) n += " (+" + std::to_string(c.size() - 1) + ")";
            }
            ++uses[n];
            names[id] = n;
        }
        for (auto& [id, n] : names)
            if (uses[n] > 1) n += " [" + std::to_string(id) + "]";
        return names;
    }

    struct Cell { int col = 0, row = 0; };

    // Where each segment goes in its theme's box: a theme reads left to right in the
    // order its music plays. Start segments are the first column, every other segment
    // is one column right of the first segment that leads to it, and each further
    // branch gets a row of its own. Segments no start segment leads to come below,
    // each chain from its own beginning.
    static std::map<uint32_t, Cell> segment_layout(const FdpMusic& m) {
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

        std::map<uint32_t, Cell> cells;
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

    // Names, notes, parameter start values, link weights and editor positions are not
    // in a FEV: segments are named after their files (segment_names), themes after
    // their cues (theme_names), timelines "timeline <id>", weights follow the stored order (Designer stores links
    // and start segments highest weight first), segments are laid out along their
    // links (segment_layout), themes in rows.
    void composition() {
        const auto& m = music;
        if (m.unnamed_files) {
            note("interactive music: the FEV keeps no names for its " + std::to_string(m.unnamed_files) +
                 " music file(s); each is named after the bank sample it was built into");
        }
        auto next_id = [](uint32_t max_id) { return max_id + 1; };

        // A link's start segment is the lfsd that lists it; its weight, its place there.
        std::map<uint32_t, std::pair<uint32_t, int>> link_start;   // link -> (segment, weight)
        for (const auto& [seg, ids] : m.links_from)
            for (size_t i = 0; i < ids.size(); ++i) link_start[ids[i]] = {seg, -static_cast<int>(i)};
        // A segment's <TransitionType> is what its links use by default: take the
        // flags most of its links have.
        std::map<uint32_t, uint32_t> seg_transition;
        {
            std::map<uint32_t, std::map<uint32_t, int>> votes;
            for (const auto& l : m.links)
                if (auto it = link_start.find(l.lnkd.link_id); it != link_start.end())
                    ++votes[it->second.first][l.lnkd.transition_flags];
            for (const auto& [seg, v] : votes) {
                auto best = std::max_element(v.begin(), v.end(),
                                             [](const auto& a, const auto& b) { return a.second < b.second; });
                seg_transition[seg] = best->first;
            }
        }
        auto transition_of = [&](uint32_t seg) {
            auto it = seg_transition.find(seg);
            return it == seg_transition.end() ? FEV_MUSIC_TRANSITION_AT_SEGMENT_END : it->second;
        };

        x.open("Composition");
        x.open("CompositionUI");
        x.open("SceneEditor");
        x.open("SceneEditorItemRepository");
        for (const auto& sc : m.scenes) {
            int i = 0;
            for (const auto& ci : sc.cue_instances) {
                x.line("<CueItem SceneID=\"" + std::to_string(sc.scene_id) + "\" CueID=\"" +
                       std::to_string(ci.cue_id) + "\">");
                x.tag("Position", "0, " + std::to_string(i++ * 40));
                x.close("CueItem");
            }
        }
        x.close("SceneEditorItemRepository");
        x.close("SceneEditor");
        x.open("ThemeEditor");
        x.open("ThemeEditorItemRepository");
        const auto cells = segment_layout(m);
        constexpr int kSegmentW = 160, kSegmentH = 60;   // room for a segment and its links
        std::map<uint32_t, Cell> extent;                 // theme -> last column and row used
        for (const auto& sg : m.segments) {
            const Cell& c = cells.at(sg.sgmd.segment_id);
            Cell& e = extent[sg.sgmd.theme_id];
            e.col = std::max(e.col, c.col);
            e.row = std::max(e.row, c.row);
        }
        // Themes fill rows from left to right, each as wide as its segments need.
        int tx = 0, ty = 0, row_height = 0;
        for (const auto& t : m.themes) {
            const Cell e = extent[t.thmd.theme_id];
            const int w = std::max(400, 140 + (e.col + 1) * kSegmentW), h = 200 + (e.row + 1) * kSegmentH;
            if (tx > 0 && tx + w > 3600) {
                tx = 0;
                ty += row_height;
                row_height = 0;
            }
            x.line("<ThemeItem ThemeID=\"" + std::to_string(t.thmd.theme_id) + "\">");
            x.tag("Position", std::to_string(tx) + ", " + std::to_string(ty));
            x.close("ThemeItem");
            tx += w;
            row_height = std::max(row_height, h);
        }
        // Segments sit inside their theme's box (positions relative to it).
        for (const auto& sg : m.segments) {
            const Cell& c = cells.at(sg.sgmd.segment_id);
            x.line("<SegmentItem SegmentID=\"" + std::to_string(sg.sgmd.segment_id) + "\">");
            x.tag("Theme", static_cast<int>(sg.sgmd.theme_id));
            x.tag("Position", std::to_string(40 + c.col * kSegmentW) + ", " + std::to_string(60 + c.row * kSegmentH));
            x.close("SegmentItem");
        }
        x.close("ThemeEditorItemRepository");
        x.close("ThemeEditor");
        x.close("CompositionUI");

        uint32_t max_cue = 0;
        for (const auto& [id, name] : m.cues) max_cue = std::max(max_cue, id);
        factory("CueFactory", next_id(max_cue));
        x.open("CueRepository");
        for (const auto& [id, name] : m.cues) {
            x.line("<Cue ID=\"" + std::to_string(id) + "\">");
            x.tag("Name", name);
            x.close("Cue");
        }
        x.close("CueRepository");

        uint32_t max_link = 0;
        for (const auto& l : m.links) max_link = std::max(max_link, l.lnkd.link_id);
        factory("ExtLinkFactory", next_id(max_link));
        x.open("ExtLinkRepository");
        for (const auto& l : m.links) {
            auto it = link_start.find(l.lnkd.link_id);
            uint32_t start = it == link_start.end() ? 0 : it->second.first;
            int weight = it == link_start.end() ? 0 : it->second.second;
            x.line("<ExtLink ID=\"" + std::to_string(l.lnkd.link_id) + "\" StartSegmentID=\"" +
                   std::to_string(start) + "\" EndSegmentID=\"" + std::to_string(l.lnkd.end_segment_id) + "\">");
            x.tag("Weight", weight);
            x.tag("UseDefaultTransitionType", l.lnkd.transition_flags == transition_of(start) ? 1 : 0);
            conditions(l.condition);
            transition_type(l.lnkd.transition_flags);
            x.close("ExtLink");
        }
        x.close("ExtLinkRepository");

        uint32_t max_seg = 0;
        for (const auto& s : m.segments) max_seg = std::max(max_seg, s.sgmd.segment_id);
        factory("ExtSegmentFactory", next_id(max_seg));

        x.open("MusicSettings");
        x.tagf("BaseVolume", m.has_settings ? m.settings.volume : 1.0f);
        x.tagf("BaseReverbLevel", m.has_settings ? m.settings.reverb : 1.0f);
        x.close("MusicSettings");

        uint32_t max_param = 0;
        for (const auto& [id, name] : m.parameters) max_param = std::max(max_param, id);
        factory("ParameterFactory", next_id(max_param));
        x.open("ParameterRepository");
        for (const auto& [id, name] : m.parameters) {
            x.line("<Parameter ID=\"" + std::to_string(id) + "\">");
            x.tag("Name", name);
            x.tag("Value", 0);
            x.close("Parameter");
        }
        x.close("ParameterRepository");

        x.open("SceneRepository");
        for (const auto& sc : m.scenes) {
            x.line("<Scene ID=\"" + std::to_string(sc.scene_id) + "\">");
            std::string sheet;
            for (const auto& ci : sc.cue_instances) {
                if (!sheet.empty()) sheet += ", ";
                sheet += std::to_string(ci.cue_id) + ", " + std::to_string(ci.condition_id);
            }
            x.tag("CueSheet", sheet);
            x.close("Scene");
        }
        x.close("SceneRepository");

        const auto names = segment_names(m);
        x.open("SegmentRepository");
        for (const auto& s : m.segments) {
            const auto& g = s.sgmd;
            x.line("<Segment ID=\"" + std::to_string(g.segment_id) + "\">");
            x.tag("Theme", static_cast<int>(g.theme_id));
            x.tag("Timeline", static_cast<int>(g.timeline_id));
            x.tag("Name", names.at(g.segment_id));
            x.tag("Notes", "");
            for (const auto& f : s.files) x.tag("Filename", f);
            x.tag("TimeSignature", std::to_string(g.time_signature_beats) + "/" +
                                       std::to_string(g.time_signature_beat_value));
            transition_type(transition_of(g.segment_id));
            x.tagf("BeatsPerMinute", g.beats_per_minute);
            x.tag("StepSequence", std::to_string(g.step_sequence));
            x.tag("SamplePlayMode", static_cast<int>(s.play_mode));
            x.close("Segment");
        }
        x.close("SegmentRepository");

        uint32_t max_theme = 0;
        for (const auto& t : m.themes) max_theme = std::max(max_theme, t.thmd.theme_id);
        factory("ThemeFactory", next_id(max_theme));
        const auto theme_name = theme_names(m);
        x.open("ThemeRepository");
        for (const auto& t : m.themes) {
            const auto& d = t.thmd;
            x.line("<Theme ID=\"" + std::to_string(d.theme_id) + "\">");
            x.tag("Name", theme_name.at(d.theme_id));
            x.tag("Notes", "");
            x.tag("StartMode", static_cast<int>(d.playback_method));
            x.tag("TransitionStyle", static_cast<int>(d.default_transition));
            x.tag("SyncStyle", static_cast<int>(d.quantization));
            if (t.start_conditions.size() != d.start_sequence_ids.size()) {
                throw FevError("fdp_write: theme " + std::to_string(d.theme_id) +
                               " has a different number of start segments and conditions");
            }
            for (size_t i = 0; i < d.start_sequence_ids.size(); ++i) {
                x.line("<StartSegment SegmentID=\"" + std::to_string(d.start_sequence_ids[i]) + "\">");
                x.tag("Weight", -static_cast<int>(i));
                conditions(t.start_conditions[i]);
                x.close("StartSegment");
            }
            std::string stops;
            for (uint32_t id : d.end_sequence_ids) {
                if (!stops.empty()) stops += ", ";
                stops += std::to_string(id);
            }
            if (!stops.empty()) x.tag("StopSegments", stops);
            x.tag("Timeout", static_cast<int>(d.transition_timeout));
            x.tag("CrossfadeLength", static_cast<int>(d.crossfade_duration));
            x.close("Theme");
        }
        x.close("ThemeRepository");

        uint32_t max_tl = 0;
        for (uint32_t id : m.timelines) max_tl = std::max(max_tl, id);
        factory("TimelineFactory", next_id(max_tl));
        x.open("TimelineRepository");
        for (uint32_t id : m.timelines) {
            x.line("<Timeline ID=\"" + std::to_string(id) + "\">");
            x.tag("Name", "timeline " + std::to_string(id));
            x.close("Timeline");
        }
        x.close("TimelineRepository");
        x.close("Composition");
    }

    std::string run() {
        x.open("project");
        x.tag("name", fev.project_name);
        x.tag("guid", guid_for("project", fev.project_name));
        x.tag("version", 4);
        x.tag("eventgroup_nextid", static_cast<int>(fev.event_groups.size()));
        x.tag("soundbank_nextid", static_cast<int>(fev.banks.size()));
        x.tag("sounddef_nextid", 0);
        x.tag("build_project", 1);
        x.tag("build_headerfile", 0);
        x.tag("build_banklists", 0);
        x.tag("build_programmerreport", 0);
        x.tag("build_applytemplate", 0);
        x.tag("currentbank", fev.banks.empty() ? "" : fev.banks[0].name);
        const std::vector<std::string> deflang{"default"};
        const auto& langs = opt.languages.empty() ? deflang : opt.languages;
        const std::string& primary =
            langs.at(opt.languages.empty() ? 0 : opt.primary_language);
        x.tag("currentlanguage", primary);
        x.tag("primarylanguage", primary);
        for (const auto& l : langs) x.tag("language", l);
        x.tag("templatefilename", "");
        x.tag("templatefileopen", 1);
        for (const auto& c : fev.root_category.subcategories) category(c, "master/" + c.name);
        sounddefs();
        for (const auto& g : fev.event_groups) group(g, g.name);
        for (const auto& b : fev.banks) soundbank(b);
        for (const auto& r : fev.reverb_definitions) reverbdef(r);
        x.tag("notes", "");
        x.tag("currentplatform", "PC");
        x.tag("_PC_encryptionkey", opt.encryption_key);
        x.tag("_PC_builddirectory", "");
        x.tag("_PC_audiosourcedirectory", "");
        x.tag("_PC_prebuildcommands", "");
        x.tag("_PC_postbuildcommands", "");
        // Interactive music: an FEV without any keeps an empty "comp" item, which
        // Designer writes when this is off (with it on it adds a default "sett").
        x.tag("_PC_buildinteractivemusic", has_music() ? "Yes" : "No");
        x.tag("presavecommands", "");
        x.tag("postsavecommands", "");
        x.tag("neweventusetemplate", 0);
        x.tag("neweventlasttemplatename", "");
        if (music.present) composition();
        x.close("project");
        return x.o.str();
    }
};

} // anonymous namespace

std::string fdp_write(const FevFile& fev, const FdpWriteOptions& options, FdpWriteReport* report) {
    if (fev.version > 0x00400000 || fev.is_riff) {
        throw FevError("fdp_write: needs a FEV1 of version 0x00400000 or older (use fev_downgrade_to_v40 first)");
    }
    if (report) *report = {};
    Writer w{fev, options, {}, fdp_music_model(fev), fdp_music_files(fev), report};
    return w.run();
}

} // namespace lu::assets
