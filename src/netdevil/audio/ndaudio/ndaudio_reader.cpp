#include "netdevil/audio/ndaudio/ndaudio_reader.h"

#include "common/binary_reader/binary_reader.h"

namespace lu::assets {

uint32_t ndmixer_effect_param_count(NdMixerEffectType type) {
    switch (type) {
    case NdMixerEffectType::VOLUME:
    case NdMixerEffectType::PITCH:
    case NdMixerEffectType::LOWPASS_SIMPLE: return 1;
    case NdMixerEffectType::HIGHPASS: return 2;
    case NdMixerEffectType::SFX_REVERB: return 14;
    }
    throw NdAudioError("NDAudioMixer: unknown effect type " +
                       std::to_string(static_cast<uint32_t>(type)));
}

namespace {

NdFixedString read_fixed(BinaryReader& r, size_t width) {
    auto bytes = r.read_bytes(width);
    NdFixedString s;
    s.raw.assign(bytes.begin(), bytes.end());
    size_t n = 0;
    while (n < width && bytes[n] != 0) ++n;
    s.value.assign(reinterpret_cast<const char*>(bytes.data()), n);
    return s;
}

// Every count is followed by at least `min_record` bytes per record; refusing counts
// that cannot fit stops a corrupt count from reserving gigabytes.
uint32_t read_count(BinaryReader& r, size_t min_record, const char* what) {
    uint32_t n = r.read_u32();
    if (min_record && n > r.remaining() / min_record) {
        throw NdAudioError(std::string(what) + ": count " + std::to_string(n) +
                           " does not fit in the " + std::to_string(r.remaining()) +
                           " bytes left");
    }
    return n;
}

template <typename F>
auto guarded(const char* file, F&& body) {
    try {
        return body();
    } catch (const NdAudioError&) {
        throw;
    } catch (const std::out_of_range& e) {
        throw NdAudioError(std::string(file) + ": truncated: " + e.what());
    }
}

void expect_end(const BinaryReader& r, const char* file) {
    if (r.remaining() != 0) {
        throw NdAudioError(std::string(file) + ": " + std::to_string(r.remaining()) +
                           " unexpected bytes after the last record at offset " +
                           std::to_string(r.pos()));
    }
}

} // namespace

NdMixerFile ndmixer_parse(std::span<const uint8_t> data) {
    return guarded("NDAudioMixer", [&] {
        BinaryReader r(data);
        NdMixerFile f;
        f.version = r.read_u32();

        uint32_t ncat = read_count(r, kNdAudioNameSize + 4, "NDAudioMixer categories");
        f.categories.resize(ncat);
        for (auto& c : f.categories) {
            c.name = read_fixed(r, kNdAudioNameSize);
            uint32_t neff = read_count(r, 8, "NDAudioMixer effects");
            c.effects.resize(neff);
            for (auto& e : c.effects) {
                e.type = static_cast<NdMixerEffectType>(r.read_u32());
                uint32_t nparam = ndmixer_effect_param_count(e.type);
                uint32_t nkey = read_count(r, 4 + 4 * nparam, "NDAudioMixer keyframes");
                e.keyframes.resize(nkey);
                for (auto& k : e.keyframes) {
                    k.program_id = r.read_u32();
                    k.values.resize(nparam);
                    for (auto& v : k.values) v = r.read_f32();
                }
            }
        }

        uint32_t nprog = read_count(r, kNdAudioNameSize + 20, "NDAudioMixer programs");
        f.programs.resize(nprog);
        for (auto& p : f.programs) {
            p.name = read_fixed(r, kNdAudioNameSize);
            p.id = r.read_u32();
            p.priority = r.read_u32();
            p.fade_in = r.read_f32();
            p.fade_out = r.read_f32();
            p.duration = r.read_f32();
        }
        expect_end(r, "NDAudioMixer");
        return f;
    });
}

NdMetaEventsFile ndmetaevents_parse(std::span<const uint8_t> data) {
    return guarded("NDAudioMetaEvents", [&] {
        BinaryReader r(data);
        NdMetaEventsFile f;
        f.version = r.read_u32();

        uint32_t nmeta = read_count(r, kNdAudioNameSize, "NDAudioMetaEvents meta events");
        f.meta_events.reserve(nmeta);
        for (uint32_t i = 0; i < nmeta; ++i) f.meta_events.push_back(read_fixed(r, kNdAudioNameSize));

        uint32_t nset = read_count(r, kNdAudioNameSize + 4, "NDAudioMetaEvents sets");
        f.sets.resize(nset);
        for (auto& s : f.sets) {
            s.name = read_fixed(r, kNdAudioNameSize);
            uint32_t n = read_count(r, kNdAudioNameSize + kNdAudioGuidSize, "NDAudioMetaEvents entries");
            s.entries.resize(n);
            for (auto& e : s.entries) {
                e.meta_event = read_fixed(r, kNdAudioNameSize);
                e.event_guid = read_fixed(r, kNdAudioGuidSize);
            }
        }
        expect_end(r, "NDAudioMetaEvents");
        return f;
    });
}

} // namespace lu::assets
