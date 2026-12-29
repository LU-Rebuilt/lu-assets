#include "fmod/fdp/fdp_music.h"

#include <cstdlib>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <functional>
#include <iterator>
#include <map>

namespace lu::assets {

namespace {

using Items = std::vector<FevMusicDataItem>;

[[noreturn]] void bad(const std::string& what) {
    throw FevError("music data: " + what);
}

const Items& children(const FevMusicDataChunk& c) {
    const auto* v = std::get_if<Items>(&c.body);
    if (!v) bad("'" + c.type + "' is not a container");
    return *v;
}

template <typename T>
const T& body(const FevMusicDataChunk& c) {
    const auto* v = std::get_if<T>(&c.body);
    if (!v) bad("'" + c.type + "' has an unexpected body");
    return *v;
}

// Every chunk of a list of items, in order.
void each(const Items& items, const std::function<void(const FevMusicDataChunk&)>& fn) {
    for (const auto& item : items)
        for (const auto& c : item.chunks) fn(c);
}

std::vector<FdpMusicCondition> condition(const FevMusicDataChunk& cond) {
    if (cond.type != "cond") bad("expected 'cond', got '" + cond.type + "'");
    std::vector<FdpMusicCondition> out;
    each(children(cond), [&](const FevMusicDataChunk& c) {
        FdpMusicCondition k;
        if (c.type == "cms ") {
            k.cms = body<FevMdCms>(c);
        } else if (c.type == "cprm") {
            k.is_parameter = true;
            k.cprm = body<FevMdCprm>(c);
        } else {
            bad("unexpected '" + c.type + "' in a condition");
        }
        out.push_back(k);
    });
    return out;
}

std::vector<std::pair<uint32_t, std::string>> entl_pairs(const FevMdEntl& e) {
    if (e.ids.size() != e.cue_names.size()) bad("entl id/name count mismatch");
    std::vector<std::pair<uint32_t, std::string>> out;
    for (size_t i = 0; i < e.ids.size(); ++i) out.emplace_back(e.ids[i], e.cue_names[i]);
    return out;
}

} // namespace

FdpMusic fdp_music_model(const FevFile& fev) {
    if (!fev.music_data.unparsed.empty()) {
        bad("not parsed (" + fev.music_data.parse_error + ")");
    }
    FdpMusic m;
    std::vector<std::string> file_names;
    std::vector<FevMdSmpmEntry> file_map;
    bool file_list = false;
    each(fev.music_data.items, [&](const FevMusicDataChunk& comp) {
        if (comp.type != "comp") bad("top-level '" + comp.type + "' (expected 'comp')");
        each(children(comp), [&](const FevMusicDataChunk& c) {
            m.present = true;
            if (c.type == "sett") {
                m.has_settings = true;
                m.settings = body<FevMdSett>(c);
            } else if (c.type == "cues") {
                each(children(c), [&](const FevMusicDataChunk& e) {
                    if (e.type != "entl") bad("unexpected '" + e.type + "' in cues");
                    m.cues = entl_pairs(body<FevMdEntl>(e));
                });
            } else if (c.type == "prms") {
                std::vector<uint32_t> ids;
                each(children(c), [&](const FevMusicDataChunk& e) {
                    if (e.type == "prmh") return;
                    if (e.type == "prmd") ids.push_back(body<uint32_t>(e));
                    else if (e.type == "entl") m.parameters = entl_pairs(body<FevMdEntl>(e));
                    else bad("unexpected '" + e.type + "' in prms");
                });
                if (ids.size() != m.parameters.size()) bad("prmd/entl parameter count mismatch");
            } else if (c.type == "lnks") {
                each(children(c), [&](const FevMusicDataChunk& e) {
                    if (e.type == "lnkh" || e.type == "lfsh") return;
                    if (e.type == "lnk ") {
                        FdpMusicLink l;
                        bool have = false;
                        each(children(e), [&](const FevMusicDataChunk& k) {
                            if (k.type == "lnkd") { l.lnkd = body<FevMdLnkd>(k); have = true; }
                            else l.condition = condition(k);
                        });
                        if (!have) bad("lnk without lnkd");
                        m.links.push_back(std::move(l));
                    } else if (e.type == "lfsd") {
                        const auto& f = body<FevMdLfsd>(e);
                        m.links_from[f.from_segment_id] = f.link_ids;
                    } else {
                        bad("unexpected '" + e.type + "' in lnks");
                    }
                });
            } else if (c.type == "tlns") {
                each(children(c), [&](const FevMusicDataChunk& e) {
                    if (e.type == "tlnh") return;
                    if (e.type != "tlnd") bad("unexpected '" + e.type + "' in tlns");
                    m.timelines.push_back(body<FevMdTlnd>(e).timeline_id);
                });
            } else if (c.type == "sgms") {
                each(children(c), [&](const FevMusicDataChunk& e) {
                    if (e.type == "sgmh") return;
                    if (e.type == "sgmd") {
                        FdpMusicSegment s;
                        s.sgmd = body<FevMdSgmd>(e);
                        each(e.sgmd_nested_items, [&](const FevMusicDataChunk& sm) {
                            if (sm.type != "smps") bad("unexpected '" + sm.type + "' in sgmd");
                            each(children(sm), [&](const FevMusicDataChunk& k) {
                                if (k.type == "smph") s.play_mode = body<FevMdSmph>(k).playback_mode;
                                else if (k.type == "smp ") s.samples.push_back(body<FevMdSmp>(k));
                                else bad("unexpected '" + k.type + "' in smps");
                            });
                        });
                        m.segments.push_back(std::move(s));
                    } else if (e.type == "smpf") {
                        file_list = true;
                        each(children(e), [&](const FevMusicDataChunk& k) {
                            if (k.type == "str ") file_names = body<FevMdStr>(k).names;
                            else if (k.type == "smpm") file_map = body<FevMdSmpm>(k).entries;
                            else bad("unexpected '" + k.type + "' in smpf");
                        });
                    } else {
                        bad("unexpected '" + e.type + "' in sgms");
                    }
                });
            } else if (c.type == "thms") {
                each(children(c), [&](const FevMusicDataChunk& e) {
                    if (e.type == "thmh") return;
                    if (e.type != "thm ") bad("unexpected '" + e.type + "' in thms");
                    FdpMusicTheme t;
                    bool have = false;
                    each(children(e), [&](const FevMusicDataChunk& k) {
                        if (k.type == "thmd") { t.thmd = body<FevMdThmd>(k); have = true; }
                        else t.start_conditions.push_back(condition(k));
                    });
                    if (!have) bad("thm without thmd");
                    m.themes.push_back(std::move(t));
                });
            } else if (c.type == "scns") {
                each(children(c), [&](const FevMusicDataChunk& e) {
                    if (e.type == "scnh") return;
                    if (e.type != "scnd") bad("unexpected '" + e.type + "' in scns");
                    m.scenes.push_back(body<FevMdScnd>(e));
                });
            } else {
                bad("unexpected '" + c.type + "' in comp");
            }
        });
    });

    if (m.present) m.names_files = file_list;

    // Each segment file's name: smpm maps (segment, file #) to a name in str.
    std::map<uint32_t, FdpMusicSegment*> by_id;
    for (auto& s : m.segments) {
        s.files.resize(s.samples.size());
        by_id[s.sgmd.segment_id] = &s;
    }
    for (const auto& e : file_map) {
        auto it = by_id.find(e.segment_id);
        if (it == by_id.end() || e.file_index >= it->second->files.size() || e.name_index >= file_names.size()) {
            bad("smpm entry (" + std::to_string(e.segment_id) + ", " + std::to_string(e.file_index) + ", " +
                std::to_string(e.name_index) + ") does not match the segments");
        }
        it->second->files[e.file_index] = file_names[e.name_index];
    }
    // Older FEVs (no smpf) keep no music file names, so each gets one. Designer 4.32
    // numbers a bank's samples in file path order (see fdp_writer.cpp,
    // note_bank_order), so a made-up name must sort where its sample sits. A name
    // derived from the named file just before it in the bank does (a sample a sound
    // definition plays takes that waveform's name):
    // "<that file without extension>_sample_<index>.wav", and
    // "music\<bank>\sample_<index>.wav" when no named file comes first. Indices are
    // zero-padded so that the made-up names sort among themselves.
    std::map<std::string, std::map<uint32_t, std::string>> named;   // bank -> index -> file
    for (const auto& sd : fev.sound_definitions)
        for (const auto& wf : sd.waveforms)
            if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params))
                named[wp->bank_name].emplace(wp->bank_sample_index, wp->filename);
    for (const auto& s : m.segments)
        for (size_t i = 0; i < s.files.size(); ++i)
            if (!s.files[i].empty()) named[s.samples[i].bank_name].emplace(s.samples[i].index, s.files[i]);
    std::map<std::string, std::map<uint32_t, std::string>> made;    // bank -> index -> made-up file
    for (auto& s : m.segments)
        for (size_t i = 0; i < s.files.size(); ++i) {
            if (!s.files[i].empty()) continue;
            const auto& smp = s.samples[i];
            auto& mine = made[smp.bank_name];
            if (auto it = mine.find(smp.index); it != mine.end()) {
                s.files[i] = it->second;
                continue;
            }
            const auto& bank = named[smp.bank_name];
            if (auto it = bank.find(smp.index); it != bank.end()) {   // a sound definition plays the same sample
                s.files[i] = mine[smp.index] = it->second;
                ++m.unnamed_files;
                continue;
            }
            std::string index = std::to_string(smp.index);
            index.insert(0, index.size() < 4 ? 4 - index.size() : 0, '0');
            std::string stem = "music\\" + smp.bank_name + "\\";
            if (auto it = bank.lower_bound(smp.index); it != bank.begin()) {
                const std::string& prev = std::prev(it)->second;
                const size_t dot = prev.find_last_of('.');
                const size_t sep = prev.find_last_of("/\\");
                stem = (dot != std::string::npos && (sep == std::string::npos || dot > sep) ? prev.substr(0, dot) : prev) + "_";
            }
            s.files[i] = mine[smp.index] = stem + "sample_" + index + ".wav";
            ++m.unnamed_files;
        }
    return m;
}

std::vector<FdpMusicFile> fdp_music_files(const FevFile& fev) {
    std::vector<FdpMusicFile> out;
    std::map<std::string, size_t> at;
    FdpMusic m = fdp_music_model(fev);
    for (const auto& s : m.segments) {
        for (size_t i = 0; i < s.files.size(); ++i) {
            auto [it, inserted] = at.emplace(s.files[i], out.size());
            if (inserted) {
                out.push_back({s.files[i], s.samples[i].bank_name, s.samples[i].index, s.sgmd.length_seconds,
                               s.sgmd.beats_per_minute});
            }
            auto& f = out[it->second];
            if (s.sgmd.length_seconds < f.length_seconds) {
                f.length_seconds = s.sgmd.length_seconds;
                f.beats_per_minute = s.sgmd.beats_per_minute;
            }
        }
    }
    return out;
}

double fdp_segment_seconds(double file_seconds, double beats_per_minute, bool noted) {
    if (noted) {
        char text[32];
        std::snprintf(text, sizeof text, "%.6g", file_seconds);
        file_seconds = std::strtod(text, nullptr);
    }
    if (beats_per_minute <= 0) return file_seconds;
    return std::floor(file_seconds * beats_per_minute / 60.0 + 0.5) * 60.0 / beats_per_minute;
}

std::vector<std::string> fdp_music_length_problems(const FevFile& fev,
                                                   const std::map<std::string, double>& file_seconds) {
    std::vector<std::string> out;
    for (const auto& s : fdp_music_model(fev).segments) {
        double longest = 0;
        std::string file;
        bool all = !s.files.empty();
        for (const auto& f : s.files) {
            const auto it = file_seconds.find(f);
            if (it == file_seconds.end()) all = false;
            else if (it->second > longest) { longest = it->second; file = f; }
        }
        if (!all) continue;
        for (bool noted : {false, true}) {
            const double got = fdp_segment_seconds(longest, s.sgmd.beats_per_minute, noted);
            // The FEV's length is a float.
            if (std::abs(got - s.sgmd.length_seconds) <= 1e-5 * std::max(1.0, got)) continue;
            char text[160];
            std::snprintf(text, sizeof text, "segment %u would build as %.6g s instead of %.6g s%s, from the %.9g s of ",
                          s.sgmd.segment_id, got, static_cast<double>(s.sgmd.length_seconds),
                          noted ? " once the project is saved in Designer" : "", longest);
            out.push_back(text + file);
            break;
        }
    }
    return out;
}

} // namespace lu::assets
