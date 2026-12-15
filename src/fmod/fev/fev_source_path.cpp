#include "fmod/fev/fev_source_path.h"

#include <algorithm>
#include <cctype>

namespace lu::assets {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::string fev_source_path(std::string_view name) {
    std::string p(name);
    std::replace(p.begin(), p.end(), '\\', '/');
    const bool absolute = (p.size() >= 2 && p[1] == ':') || p.rfind("//", 0) == 0;
    if (absolute) {
        const std::string key = "/audio/source/";
        size_t at = lower(p).find(key);
        return at == std::string::npos ? std::string() : p.substr(at + key.size());
    }
    if (p.rfind("../", 0) == 0) {
        while (p.rfind("../", 0) == 0) p.erase(0, 3);
        if (lower(p).rfind("source/", 0) != 0) return {};
        return p.substr(7);
    }
    while (p.rfind("./", 0) == 0) p.erase(0, 2);
    return p;
}

namespace {

using SampleSet = std::set<std::pair<std::string, uint32_t>>;

void modes_in(const FevFile& fev, const FevEventGroup& g, SampleSet& looped, SampleSet& oneshot) {
    for (const auto& e : g.events)
        for (const auto& l : e.layers)
            for (const auto& si : l.sound_instances) {
                if (si.sound_definition_index >= fev.sound_definitions.size()) continue;
                // The low byte is the mode; 0x200 marks autopitch on the layer parameter.
                bool loops = (static_cast<uint16_t>(si.loop_mode) & 0xff) != static_cast<uint16_t>(FevSoundLoopMode::ONESHOT);
                for (const auto& wf : fev.sound_definitions[si.sound_definition_index].waveforms)
                    if (const auto* wp = std::get_if<FevWavetableParams>(&wf.params))
                        (loops ? looped : oneshot).insert({lower(wp->bank_name), wp->bank_sample_index});
            }
    for (const auto& sg : g.subgroups) modes_in(fev, sg, looped, oneshot);
}

} // namespace

std::set<std::pair<std::string, uint32_t>> fev_looped_samples(const FevFile& fev) {
    SampleSet looped, oneshot;
    for (const auto& g : fev.event_groups) modes_in(fev, g, looped, oneshot);
    for (const auto& s : oneshot) looped.erase(s);
    return looped;
}

} // namespace lu::assets
