#include "netdevil/audio/ndaudio/ndaudio_writer.h"

#include "common/binary_writer/binary_writer.h"

#include <cstring>

namespace lu::assets {

namespace {

void write_fixed(BinaryWriter& w, const NdFixedString& s, size_t width, const char* what) {
    // Keep the original bytes (garbage after the terminator included) while they still
    // spell the same text. Raw bytes of another width cannot come from this field.
    if (!s.raw.empty() && s.raw.size() != width) {
        throw NdAudioError(std::string(what) + " \"" + s.value + "\": raw field is " +
                           std::to_string(s.raw.size()) + " bytes, not " + std::to_string(width));
    }
    if (s.raw.size() == width) {
        size_t n = 0;
        while (n < width && s.raw[n] != 0) ++n;
        if (n == s.value.size() && std::memcmp(s.raw.data(), s.value.data(), n) == 0) {
            w.write_bytes(s.raw.data(), width);
            return;
        }
    }
    // The client reads the field with a terminator, so the text must leave room for one.
    if (s.value.size() >= width || s.value.find('\0') != std::string::npos) {
        throw NdAudioError(std::string(what) + " \"" + s.value + "\" does not fit in char[" +
                           std::to_string(width) + "]");
    }
    std::vector<uint8_t> buf(width, 0);
    std::memcpy(buf.data(), s.value.data(), s.value.size());
    w.write_bytes(buf.data(), width);
}

} // namespace

std::vector<uint8_t> ndmixer_write(const NdMixerFile& f) {
    BinaryWriter w;
    w.write_u32(f.version);
    w.write_u32(static_cast<uint32_t>(f.categories.size()));
    for (const auto& c : f.categories) {
        write_fixed(w, c.name, kNdAudioNameSize, "NDAudioMixer category name");
        w.write_u32(static_cast<uint32_t>(c.effects.size()));
        for (const auto& e : c.effects) {
            uint32_t nparam = ndmixer_effect_param_count(e.type);
            w.write_u32(static_cast<uint32_t>(e.type));
            w.write_u32(static_cast<uint32_t>(e.keyframes.size()));
            for (const auto& k : e.keyframes) {
                if (k.values.size() != nparam) {
                    throw NdAudioError("NDAudioMixer: " + c.name.value + ": keyframe for program " +
                                       std::to_string(k.program_id) + " has " +
                                       std::to_string(k.values.size()) + " values, effect type " +
                                       std::to_string(static_cast<uint32_t>(e.type)) + " takes " +
                                       std::to_string(nparam));
                }
                w.write_u32(k.program_id);
                for (float v : k.values) w.write_f32(v);
            }
        }
    }
    w.write_u32(static_cast<uint32_t>(f.programs.size()));
    for (const auto& p : f.programs) {
        write_fixed(w, p.name, kNdAudioNameSize, "NDAudioMixer program name");
        w.write_u32(p.id);
        w.write_u32(p.priority);
        w.write_f32(p.fade_in);
        w.write_f32(p.fade_out);
        w.write_f32(p.duration);
    }
    return std::move(w.data());
}

std::vector<uint8_t> ndmetaevents_write(const NdMetaEventsFile& f) {
    BinaryWriter w;
    w.write_u32(f.version);
    w.write_u32(static_cast<uint32_t>(f.meta_events.size()));
    for (const auto& m : f.meta_events) write_fixed(w, m, kNdAudioNameSize, "NDAudioMetaEvents meta event");
    w.write_u32(static_cast<uint32_t>(f.sets.size()));
    for (const auto& s : f.sets) {
        write_fixed(w, s.name, kNdAudioNameSize, "NDAudioMetaEvents set name");
        w.write_u32(static_cast<uint32_t>(s.entries.size()));
        for (const auto& e : s.entries) {
            write_fixed(w, e.meta_event, kNdAudioNameSize, "NDAudioMetaEvents entry meta event");
            write_fixed(w, e.event_guid, kNdAudioGuidSize, "NDAudioMetaEvents event GUID");
        }
    }
    return std::move(w.data());
}

} // namespace lu::assets
