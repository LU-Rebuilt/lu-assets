#include "gamebryo/settings/settings_reader.h"
#include "common/binary_reader/binary_reader.h"

#include <cstring>
#include <string>

namespace lu::assets {

namespace {

// .NET BinaryReader.ReadString: 7-bit-encoded length, then UTF-8 bytes.
std::string read_net_string(BinaryReader& r, const char* what) {
    uint32_t len = 0;
    for (int shift = 0;; shift += 7) {
        if (shift > 28) throw SettingsError(std::string("Settings: bad string length for ") + what);
        uint8_t b = r.read_u8();
        len |= static_cast<uint32_t>(b & 0x7F) << shift;
        if (!(b & 0x80)) break;
    }
    if (len > r.remaining()) {
        throw SettingsError(std::string("Settings: ") + what + " string of " +
                            std::to_string(len) + " bytes runs past the end of the file");
    }
    auto bytes = r.read_bytes(len);
    return std::string(reinterpret_cast<const char*>(bytes.data()), len);
}

double read_f64(BinaryReader& r) {
    uint64_t bits = r.read_u64();
    double v;
    std::memcpy(&v, &bits, 8);
    return v;
}

SettingsNode read_node(BinaryReader& r, int depth) {
    if (depth > 256) throw SettingsError("Settings: project tree nested deeper than 256 levels");
    SettingsNode n;
    n.type = r.read_s32();
    if (n.type < 0 || n.type > 10) {
        throw SettingsError("Settings: unknown project tree node type " + std::to_string(n.type));
    }
    n.text = read_net_string(r, "node");
    if (n.has_id()) {
        n.id = r.read_u32();
    } else if (n.is_folder()) {
        int32_t count = r.read_s32();
        // Each child takes at least 5 bytes (type + empty string).
        if (count < 0 || static_cast<uint64_t>(count) * 5 > r.remaining()) {
            throw SettingsError("Settings: folder '" + n.text + "' claims " +
                                std::to_string(count) + " children, more than the file holds");
        }
        n.children.reserve(count);
        for (int32_t i = 0; i < count; ++i) n.children.push_back(read_node(r, depth + 1));
    }
    return n;
}

std::vector<SettingsInputBinding> read_bindings(BinaryReader& r) {
    int32_t count = r.read_s32();
    // Each binding takes at least 15 bytes.
    if (count < 0 || static_cast<uint64_t>(count) * 15 > r.remaining()) {
        throw SettingsError("Settings: input binding count " + std::to_string(count) +
                            " is more than the file holds");
    }
    std::vector<SettingsInputBinding> out;
    out.reserve(count);
    for (int32_t i = 0; i < count; ++i) {
        SettingsInputBinding b;
        b.sequence_id = r.read_u32();
        b.sync = r.read_u8();
        b.key_code = static_cast<int64_t>(r.read_u64());
        b.key_text = read_net_string(r, "key");
        b.modifier_text = read_net_string(r, "modifier");
        out.push_back(std::move(b));
    }
    return out;
}

// Physics block size without the physical sequence IDs.
constexpr size_t kPhysicsFixed = 1 + 8 * 8 + 4 + 8;

} // anonymous namespace

SettingsFile settings_parse(std::span<const uint8_t> data) {
    if (data.empty()) throw SettingsError("Settings: empty data");

    BinaryReader r(data);
    SettingsFile s;
    try {
        s.version = read_net_string(r, "version");
        long ver = settings_version_number(s.version);
        if (ver < 0) throw SettingsError("Settings: '" + s.version + "' is not a version string");
        // 2.2.2 added idle_sequence_id and image_subfolder; earlier versions also
        // carry fields that the tool no longer writes. LU only has 2.2.2 and 2.3.0.
        if (ver < settings_version_number("2.2.2")) {
            throw SettingsError("Settings: version " + s.version +
                                " is older than 2.2.2 and not supported");
        }
        s.up_axis = r.read_s32();
        s.background_filename = read_net_string(r, "background filename");
        s.background_height = read_f64(r);
        s.idle_sequence_id = r.read_u32();
        s.image_subfolder = read_net_string(r, "image subfolder");

        s.sequences = read_node(r, 0);
        if (s.sequences.type != 1) {
            throw SettingsError("Settings: first project tree root has type " +
                                std::to_string(s.sequences.type) + ", expected 1 (sequence folders)");
        }
        s.sequence_groups = read_node(r, 0);
        if (s.sequence_groups.type != 4) {
            throw SettingsError("Settings: second project tree root has type " +
                                std::to_string(s.sequence_groups.type) +
                                ", expected 4 (sequence group folders)");
        }

        s.input_bindings = read_bindings(r);

        int32_t groups = r.read_s32();
        if (groups < 0 || static_cast<uint64_t>(groups) * 8 > r.remaining()) {
            throw SettingsError("Settings: group binding count " + std::to_string(groups) +
                                " is more than the file holds");
        }
        for (int32_t i = 0; i < groups; ++i) {
            SettingsGroupInputBindings g;
            g.group_id = r.read_u32();
            g.bindings = read_bindings(r);
            s.group_input_bindings.push_back(std::move(g));
        }
    } catch (const std::out_of_range& e) {
        throw SettingsError(std::string("Settings: file ends early: ") + e.what());
    }

    // The tool reads a physics block from whatever follows, when it runs with PhysX.
    // Take it when a complete block fits; anything after it (or everything, when no
    // complete block fits) is the stale end of an older save.
    if (r.remaining() >= kPhysicsFixed) {
        size_t start = r.pos();
        SettingsPhysics p;
        p.debug_enabled = r.read_u8();
        p.debug_scale = read_f64(r);
        p.timestep = read_f64(r);
        p.gravity_x = read_f64(r);
        p.gravity_y = read_f64(r);
        p.gravity_z = read_f64(r);
        p.ground_friction = read_f64(r);
        p.ground_bounce = read_f64(r);
        p.force_power = read_f64(r);
        int32_t count = r.read_s32();
        if (count >= 0 && static_cast<uint64_t>(count) * 4 + 8 <= r.remaining()) {
            p.physical_sequence_ids.reserve(count);
            for (int32_t i = 0; i < count; ++i) p.physical_sequence_ids.push_back(r.read_u32());
            p.force_exponent = read_f64(r);
            s.physics = std::move(p);
        } else {
            r.seek(start);
        }
    }
    if (r.remaining() > 0) {
        auto tail = r.read_bytes(r.remaining());
        s.stale_tail.assign(tail.begin(), tail.end());
    }
    return s;
}

} // namespace lu::assets
