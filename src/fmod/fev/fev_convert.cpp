#include "fmod/fev/fev_convert.h"

#include <functional>
#include <variant>

namespace lu::assets {

void fev_compute_name_pool_sizes(const FevFile& fev, uint32_t& sound_def_pool,
                                 uint32_t& waveform_pool) {
    uint32_t a = 0, b = 0;
    for (const auto& sd : fev.sound_definitions) {
        uint32_t name = static_cast<uint32_t>((sd.name.size() + 4) & ~size_t(3));
        uint32_t n = static_cast<uint32_t>(sd.waveforms.size());
        a += 24 * n + name;
        b += 32 * n + name;
    }
    sound_def_pool = a;
    waveform_pool = b;
}

namespace {

struct Downgrader {
    const FevDowngradeOptions& opt;
    FevDowngradeReport& rep;

    void lossy(const std::string& what) {
        if (!opt.allow_lossy) {
            throw FevError("FEV downgrade: " + what +
                           " (version 0x00400000 cannot express it; allow_lossy drops it)");
        }
        rep.lossy.push_back(what);
    }

    void envelope(FevEffectEnvelope& env) {
        env.point_indices.clear();  // points are already resolved from EPRP
    }

    void event(FevEvent& ev, const std::string& path) {
        ev.name_strr_index = -1;
        if (ev.auto_distance_filtering != 0) {
            lossy("event '" + path + "' uses auto distance filtering (centre " +
                  std::to_string(ev.distance_filter_centre_freq) + " Hz)");
        }
        if (ev.position_randomization_min != 0) {
            lossy("event '" + path + "' has a 3D position randomization minimum of " +
                  std::to_string(ev.position_randomization_min));
        }
        ev.auto_distance_filtering = 0;
        ev.distance_filter_centre_freq = 0.0f;
        ev.position_randomization_min = 0;
        for (auto& p : ev.parameters) p.name_strr_index = -1;
        for (auto& layer : ev.layers) {
            for (auto& env : layer.effect_envelopes) envelope(env);
        }
    }

    void music(std::vector<FevMusicDataItem>& items, uint32_t segment = 0) {
        for (auto& item : items) {
            for (auto& chunk : item.chunks) {
                if (auto* s = std::get_if<FevMdSgmd>(&chunk.body)) segment = s->segment_id;
                if (auto* h = std::get_if<FevMdSmph>(&chunk.body)) {
                    using Mode = FevSamplePlaybackMode;
                    const Mode old = h->playback_mode;
                    if (old == Mode::SEQUENTIAL_GLOBAL) h->playback_mode = Mode::SEQUENTIAL;
                    if (old == Mode::RANDOM_WITHOUT_REPEAT_GLOBAL) h->playback_mode = Mode::RANDOM_WITHOUT_REPEAT;
                    if (old == Mode::SHUFFLED_GLOBAL) h->playback_mode = Mode::SHUFFLED;
                    if (old > Mode::SHUFFLED_GLOBAL) throw FevError("FEV downgrade: music segment " + std::to_string(segment) + " has an unknown play mode");
                    if (old != h->playback_mode)
                        lossy("music segment " + std::to_string(segment) + " has a global play mode, which 4.32 does not play "
                              "(written as the same mode without \"global\")");
                }
                if (auto* inner = std::get_if<std::vector<FevMusicDataItem>>(&chunk.body)) music(*inner, segment);
                music(chunk.sgmd_nested_items, segment);
            }
        }
    }

    void group(FevEventGroup& g, const std::string& parent) {
        g.name_strr_index = -1;
        std::string path = parent.empty() ? g.name : parent + "/" + g.name;
        for (auto& sub : g.subgroups) group(sub, path);
        for (auto& ev : g.events) event(ev, path + "/" + ev.name);
    }
};

} // anonymous namespace

FevFile fev_downgrade_to_v40(const FevFile& in, const FevDowngradeOptions& options,
                             FevDowngradeReport* report) {
    FevDowngradeReport local;
    FevDowngradeReport& rep = report ? *report : local;
    Downgrader d{options, rep};

    if (in.version == FEV_VERSION_LU_1_10_64 && !in.is_riff) return in;
    if (in.version < 0x00410000 || in.version > 0x00450000) {
        throw FevError("FEV downgrade: version " + std::to_string(in.version) +
                       " is outside 0x00410000-0x00450000");
    }

    FevFile out = in;
    out.version = FEV_VERSION_LU_1_10_64;
    out.is_riff = false;
    out.riff = FevRiffData{};
    out.riff_bank_lang_count = 1;

    // Banks: one checksum each, from the chosen language.
    for (auto& bank : out.banks) {
        if (bank.lang_checksums.empty()) continue;
        if (options.language >= bank.lang_checksums.size()) {
            throw FevError("FEV downgrade: bank '" + bank.name + "' has no language " +
                           std::to_string(options.language));
        }
        const auto& chosen = bank.lang_checksums[options.language];
        for (size_t l = 0; l < bank.lang_checksums.size(); ++l) {
            const auto& ck = bank.lang_checksums[l];
            if (ck.ck0 != chosen.ck0 || ck.ck1 != chosen.ck1) {
                d.lossy("bank '" + bank.name + "' has a different checksum for language " +
                        std::to_string(l) + " (language " + std::to_string(options.language) +
                        " is used)");
                break;
            }
        }
        for (size_t l = 0; l < bank.lang_checksums.size(); ++l) {
            if (bank.lang_checksums[l].suffix_index != 0) {
                d.lossy("bank '" + bank.name + "' language " + std::to_string(l) +
                        " has its own file name suffix");
            }
        }
        bank.fsb_checksum[0] = chosen.ck0;
        bank.fsb_checksum[1] = chosen.ck1;
        bank.lang_checksums.clear();
    }
    if (in.riff.lang_count > 1) {
        rep.notes.push_back("language " + std::to_string(options.language) + " of " +
                            std::to_string(in.riff.lang_count) + " used for bank checksums");
    }

    for (auto& g : out.event_groups) d.group(g, "");
    if (!options.keep_global_segment_modes) d.music(out.music_data.items);

    for (size_t i = 0; i < out.sound_definition_configs.size(); ++i) {
        auto& cfg = out.sound_definition_configs[i];
        FevPlayMode old;
        uint32_t packed = static_cast<uint32_t>(cfg.play_mode);
        if (!fev_play_mode_from_v41(packed, old)) {
            d.lossy("sound definition config " + std::to_string(i) + " has play mode word " +
                    std::to_string(packed) + ", which has no 0x00400000 play mode (written as sequential)");
            old = FevPlayMode::SEQUENTIAL;
        }
        cfg.play_mode = old;
        if (cfg.position_randomization_min != 0.0f) {
            d.lossy("sound definition config " + std::to_string(i) +
                    " has a 3D position randomization minimum of " +
                    std::to_string(cfg.position_randomization_min));
        }
        cfg.position_randomization_min = 0.0f;
    }

    // Reverb fields the 4.44 runtime discards and Designer 4.44 writes as 0; Designer
    // 4.32 always writes these values (see FevReverbDefinition).
    for (auto& rv : out.reverb_definitions) {
        if (rv.env_size == 0.0f) rv.env_size = 7.5f;
        if (rv.echo_time == 0.0f) rv.echo_time = 0.25f;
        if (rv.air_absorption_hf == 0.0f) rv.air_absorption_hf = -5.0f;
    }

    for (auto& sd : out.sound_definitions) {
        sd.name_strr_index = -1;
        for (auto& wf : sd.waveforms) {
            if (auto* wp = std::get_if<FevWavetableParams>(&wf.params)) wp->bank_index = -1;
        }
    }

    // Header pool sizes and the manifest entries for strings that are now inline.
    fev_compute_name_pool_sizes(out, out.sound_def_names_pool_size, out.waveform_names_pool_size);
    uint32_t envelope_names = 0;
    std::function<void(const FevEventGroup&)> count_env = [&](const FevEventGroup& g) {
        for (const auto& sub : g.subgroups) count_env(sub);
        for (const auto& ev : g.events)
            for (const auto& layer : ev.layers)
                for (const auto& env : layer.effect_envelopes)
                    if (!env.name.empty()) envelope_names += static_cast<uint32_t>(env.name.size() + 1);
    };
    for (const auto& g : out.event_groups) count_env(g);
    uint32_t bank_names = 0;
    for (const auto& sd : out.sound_definitions)
        for (const auto& wf : sd.waveforms)
            if (auto* wp = std::get_if<FevWavetableParams>(&wf.params); wp && !wp->bank_name.empty())
                bank_names += static_cast<uint32_t>(wp->bank_name.size() + 1);
    for (auto& m : out.manifest) {
        if (static_cast<uint32_t>(m.type) == 0x1a) m.value = envelope_names;
        if (static_cast<uint32_t>(m.type) == 0x1f) m.value = bank_names;
    }
    return out;
}

} // namespace lu::assets
