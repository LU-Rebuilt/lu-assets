#include "netdevil/audio/seq/seq_reader.h"

#include "common/binary_reader/binary_reader.h"

#include <algorithm>

namespace lu::assets {

std::string SeqSound::name() const {
    auto end = std::find(name_raw.begin(), name_raw.end(), uint16_t{0});
    return utf16_to_utf8({name_raw.data(), static_cast<size_t>(end - name_raw.begin())});
}

void SeqSound::set_name(const std::string& s) {
    auto units = utf8_to_utf16(s);
    if (units.size() >= name_raw.size()) throw SeqError("SEQ: sound name longer than 63 characters");
    name_raw.fill(0);
    std::copy(units.begin(), units.end(), name_raw.begin());
}

SeqFile seq_parse(std::span<const uint8_t> data) {
    constexpr size_t kHeader = 76, kSound = 148;
    if (data.size() < kHeader || (data.size() - kHeader) % kSound != 0)
        throw SeqError("SEQ: " + std::to_string(data.size()) + " bytes is not a 76-byte header plus 148-byte sounds");
    BinaryReader r(data);
    SeqFile f;
    f.version = r.read_u32();
    if (f.version != 1) throw SeqError("SEQ: version " + std::to_string(f.version) + " (only 1 is known)");
    f.saved_pointer_04 = r.read_u32();
    f.kind = r.read_u32();
    for (auto& v : f.position) v = r.read_f32();
    f.loop_restart_delay = r.read_f32();
    f.loop_random_delay = r.read_f32();
    f.saved_start_time = r.read_f32();
    f.length = r.read_f32();
    for (auto& v : f.saved_state_28) v = r.read_f32();
    f.saved_next_start = r.read_f32();
    f.loop = r.read_u32();
    f.inner_cone = r.read_f32();
    f.outer_cone = r.read_f32();
    f.saved_pointer_48 = r.read_u32();
    while (!r.eof()) {
        SeqSound s;
        for (auto& u : s.name_raw) u = r.read_u16();
        s.start_time = r.read_f32();
        s.frequency = r.read_f32();
        s.frequency_random = r.read_f32();
        s.volume = r.read_f32();
        s.volume_random = r.read_f32();
        f.sounds.push_back(s);
    }
    return f;
}

} // namespace lu::assets
