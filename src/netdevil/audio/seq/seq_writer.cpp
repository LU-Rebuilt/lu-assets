#include "netdevil/audio/seq/seq_writer.h"

#include "common/binary_writer/binary_writer.h"

#include <utility>

namespace lu::assets {

std::vector<uint8_t> seq_write(const SeqFile& f) {
    BinaryWriter w;
    w.write_u32(f.version);
    w.write_u32(f.saved_pointer_04);
    w.write_u32(f.kind);
    for (float v : f.position) w.write_f32(v);
    w.write_f32(f.loop_restart_delay);
    w.write_f32(f.loop_random_delay);
    w.write_f32(f.saved_start_time);
    w.write_f32(f.length);
    for (float v : f.saved_state_28) w.write_f32(v);
    w.write_f32(f.saved_next_start);
    w.write_u32(f.loop);
    w.write_f32(f.inner_cone);
    w.write_f32(f.outer_cone);
    w.write_u32(f.saved_pointer_48);
    for (const auto& s : f.sounds) {
        for (uint16_t u : s.name_raw) w.write_u16(u);
        w.write_f32(s.start_time);
        w.write_f32(s.frequency);
        w.write_f32(s.frequency_random);
        w.write_f32(s.volume);
        w.write_f32(s.volume_random);
    }
    return std::move(w.data());
}

} // namespace lu::assets
