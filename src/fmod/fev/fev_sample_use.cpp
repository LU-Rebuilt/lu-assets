#include "fmod/fev/fev_sample_use.h"

#include "fmod/fdp/fdp_music.h"
#include "fmod/fsb/fsb_writer.h"

#include <algorithm>
#include <cctype>

namespace lu::assets {

namespace {

bool same_name(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

bool plays(const FevWaveform& w, const std::string& bank, uint32_t index, const FsbSampleHeader& sample) {
    const auto* t = std::get_if<FevWavetableParams>(&w.params);
    return t && t->bank_sample_index == index && same_name(t->bank_name, bank) && fsb_sample_built_from(sample, t->filename);
}

// The samples below a segment's chunk.
void samples_in(const std::vector<FevMusicDataItem>& items, std::vector<FevMdSmp>& out) {
    for (const auto& i : items)
        for (const auto& c : i.chunks) {
            if (const auto* s = std::get_if<FevMdSmp>(&c.body)) out.push_back(*s);
            if (const auto* below = std::get_if<std::vector<FevMusicDataItem>>(&c.body)) samples_in(*below, out);
        }
}

// Calls f with every segment and its samples.
template <class Items, class F>
void each_segment(Items& items, const F& f) {
    for (auto& i : items)
        for (auto& c : i.chunks) {
            if (auto* s = std::get_if<FevMdSgmd>(&c.body)) {
                std::vector<FevMdSmp> samples;
                samples_in(c.sgmd_nested_items, samples);
                f(*s, samples);
            }
            if (auto* below = std::get_if<std::vector<FevMusicDataItem>>(&c.body)) each_segment(*below, f);
        }
}

bool has(const std::vector<FevMdSmp>& samples, const std::string& bank, uint32_t index) {
    return std::any_of(samples.begin(), samples.end(), [&](const FevMdSmp& s) { return s.index == index && same_name(s.bank_name, bank); });
}

} // namespace

FevSampleUse fev_sample_use(const FevFile& fev, const std::string& bank, uint32_t index, const FsbSampleHeader& sample) {
    FevSampleUse use;
    for (size_t i = 0; i < fev.sound_definitions.size(); ++i) {
        const auto& waves = fev.sound_definitions[i].waveforms;
        if (std::any_of(waves.begin(), waves.end(), [&](const FevWaveform& w) { return plays(w, bank, index, sample); }))
            use.definitions.push_back(i);
    }
    each_segment(fev.music_data.items, [&](const FevMdSgmd& s, const std::vector<FevMdSmp>& samples) {
        if (has(samples, bank, index)) use.segments.push_back(s.segment_id);
    });
    return use;
}

void fev_set_sample_length(FevFile& fev, const std::string& bank, uint32_t index, const FsbSampleHeader& sample, uint32_t frames,
                           uint32_t rate, const std::function<double(const std::string&, uint32_t)>& seconds) {
    for (auto& d : fev.sound_definitions)
        for (auto& w : d.waveforms)
            if (plays(w, bank, index, sample))
                std::get<FevWavetableParams>(w.params).length_ms = static_cast<uint32_t>(uint64_t(frames) * 1000 / std::max(rate, 1u));
    each_segment(fev.music_data.items, [&](FevMdSgmd& s, const std::vector<FevMdSmp>& samples) {
        if (!has(samples, bank, index)) return;
        double longest = 0;
        for (const auto& x : samples) longest = std::max(longest, seconds(x.bank_name, x.index));
        s.length_seconds = static_cast<float>(fdp_segment_seconds(longest, s.beats_per_minute, false));
    });
}

} // namespace lu::assets
