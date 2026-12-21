#include "gamebryo/settings/settings_writer.h"
#include "common/binary_writer/binary_writer.h"

#include <cstring>
#include <string>

namespace lu::assets {

namespace {

// .NET BinaryWriter.Write(string): 7-bit-encoded length, then the bytes.
void write_net_string(BinaryWriter& w, const std::string& s) {
    uint32_t len = static_cast<uint32_t>(s.size());
    while (len >= 0x80) {
        w.write_u8(static_cast<uint8_t>(len | 0x80));
        len >>= 7;
    }
    w.write_u8(static_cast<uint8_t>(len));
    w.write_bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

void write_f64(BinaryWriter& w, double v) {
    uint64_t bits;
    std::memcpy(&bits, &v, 8);
    w.write_u64(bits);
}

void write_node(BinaryWriter& w, const SettingsNode& n) {
    if (n.type < 0 || n.type > 10) {
        throw SettingsError("Settings write: node type " + std::to_string(n.type) +
                            " is not a project tree node type");
    }
    if (!n.is_folder() && !n.children.empty()) {
        throw SettingsError("Settings write: node '" + n.text + "' of type " +
                            std::to_string(n.type) + " is not a folder but has children");
    }
    w.write_s32(n.type);
    write_net_string(w, n.text);
    if (n.has_id()) {
        w.write_u32(n.id);
    } else if (n.is_folder()) {
        w.write_s32(static_cast<int32_t>(n.children.size()));
        for (const SettingsNode& c : n.children) write_node(w, c);
    }
}

void write_bindings(BinaryWriter& w, const std::vector<SettingsInputBinding>& bindings) {
    w.write_s32(static_cast<int32_t>(bindings.size()));
    for (const SettingsInputBinding& b : bindings) {
        w.write_u32(b.sequence_id);
        w.write_u8(b.sync);
        w.write_u64(static_cast<uint64_t>(b.key_code));
        write_net_string(w, b.key_text);
        write_net_string(w, b.modifier_text);
    }
}

} // anonymous namespace

std::vector<uint8_t> settings_write(const SettingsFile& s) {
    if (settings_version_number(s.version) < settings_version_number("2.2.2")) {
        throw SettingsError("Settings write: version '" + s.version +
                            "' is not 2.2.2 or later");
    }
    if (s.sequences.type != 1 || s.sequence_groups.type != 4) {
        throw SettingsError("Settings write: the roots must be of type 1 (sequence folders) "
                            "and 4 (sequence group folders)");
    }

    BinaryWriter w;
    write_net_string(w, s.version);
    w.write_s32(s.up_axis);
    write_net_string(w, s.background_filename);
    write_f64(w, s.background_height);
    w.write_u32(s.idle_sequence_id);
    write_net_string(w, s.image_subfolder);

    write_node(w, s.sequences);
    write_node(w, s.sequence_groups);

    write_bindings(w, s.input_bindings);
    w.write_s32(static_cast<int32_t>(s.group_input_bindings.size()));
    for (const SettingsGroupInputBindings& g : s.group_input_bindings) {
        w.write_u32(g.group_id);
        write_bindings(w, g.bindings);
    }

    if (s.physics) {
        const SettingsPhysics& p = *s.physics;
        w.write_u8(p.debug_enabled);
        write_f64(w, p.debug_scale);
        write_f64(w, p.timestep);
        write_f64(w, p.gravity_x);
        write_f64(w, p.gravity_y);
        write_f64(w, p.gravity_z);
        write_f64(w, p.ground_friction);
        write_f64(w, p.ground_bounce);
        write_f64(w, p.force_power);
        w.write_s32(static_cast<int32_t>(p.physical_sequence_ids.size()));
        for (uint32_t id : p.physical_sequence_ids) w.write_u32(id);
        write_f64(w, p.force_exponent);
    }

    w.write_bytes(s.stale_tail.data(), s.stale_tail.size());
    return std::move(w.data());
}

} // namespace lu::assets
