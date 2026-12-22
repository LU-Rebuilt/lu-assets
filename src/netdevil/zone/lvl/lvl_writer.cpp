#include "netdevil/zone/lvl/lvl_writer.h"
#include "netdevil/common/ldf/ldf_writer.h"
#include "netdevil/common/ldf/ldf_reader.h"
#include "common/binary_writer/binary_writer.h"

namespace lu::assets {

static void write_vec3(BinaryWriter& w, const Vec3& v) {
    w.write_f32(v.x);
    w.write_f32(v.y);
    w.write_f32(v.z);
}

static void write_quat_wxyz(BinaryWriter& w, const Quat& q) {
    w.write_f32(q.w);
    w.write_f32(q.x);
    w.write_f32(q.y);
    w.write_f32(q.z);
}

static bool same_entries(const std::vector<LdfEntry>& a, const std::vector<LdfEntry>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].key != b[i].key || a[i].type != b[i].type || ldf_value_text(a[i]) != ldf_value_text(b[i]) ||
            (a[i].type == LdfType::Unknown && a[i].type_id != b[i].type_id)) {
            return false;
        }
    }
    return true;
}

// The config string as it was read (config_text) while it still parses to `config`;
// once `config` has been edited, text rebuilt from it ("key=type:value" lines).
static std::string config_text_for(const std::string& text, const std::vector<LdfEntry>& config) {
    if (same_entries(ldf_parse_name_value(text), config)) return text;
    std::string rebuilt = ldf_write_text(config);
    if (!rebuilt.empty() && rebuilt.back() == '\n') rebuilt.pop_back();
    // The client ends an entry at ',' too (0x10fa3d0), so a value with one would lose its end.
    if (!same_entries(ldf_parse_name_value(rebuilt), config))
        throw std::invalid_argument("LVL: an object's config has a value the client would read differently "
                                    "(a comma or line break in it):\n" + rebuilt);
    return rebuilt;
}

static void write_config(BinaryWriter& w, const std::string& text, const std::vector<LdfEntry>& config) {
    w.write_wstr32_utf8(config_text_for(text, config));
}

// A 64-byte name field: the stored field while it still holds `name`, else `name` NUL-padded.
static void write_name64(BinaryWriter& w, const std::string& name, const std::vector<uint8_t>& field) {
    if (field.size() == 64) {
        size_t len = 0;
        while (len < 64 && field[len] != 0) ++len;
        if (std::string(reinterpret_cast<const char*>(field.data()), len) == name) {
            w.write_bytes(field.data(), 64);
            return;
        }
    }
    w.write_fixed_str(name, 64);
}

static void write_render_technique(BinaryWriter& w, const LvlRenderTechnique& rt) {
    w.write_u32(static_cast<uint32_t>(rt.attrs.size()));
    if (rt.attrs.empty()) return;

    write_name64(w, rt.name, rt.name_field);
    for (auto& attr : rt.attrs) {
        write_name64(w, attr.name, attr.name_field);
        w.write_u32(attr.num_floats);
        w.write_u8((attr.is_color_byte != 0) == attr.is_color ? attr.is_color_byte
                                                               : (attr.is_color ? 1 : 0));
        for (float f : attr.values) w.write_f32(f);
    }
}

static size_t write_chunk_header(BinaryWriter& w, uint32_t id,
                                  uint16_t header_version, uint16_t data_version) {
    w.write_u32(LVL_CHUNK_MAGIC);
    w.write_u32(id);
    w.write_u16(header_version);
    w.write_u16(data_version);
    size_t size_pos = w.pos();
    w.write_u32(0);  // total_size (patched later)
    w.write_u32(0);  // data_offset (patched later)
    // 12 bytes of 0xCD padding — matches the original 32-byte CHNK header
    // produced by the NetDevil/Gamebryo level editor
    for (int i = 0; i < 12; ++i) w.write_u8(0xCD);
    return size_pos;
}

static void finish_chunk(BinaryWriter& w, size_t size_pos, size_t data_start) {
    size_t chunk_pos = size_pos - 12;
    // Pad with 0xCD: at least 1 byte, aligned to 16-byte boundary
    size_t unpadded = w.pos() - chunk_pos;
    size_t padded = (unpadded + 16) & ~size_t(15);
    for (size_t i = unpadded; i < padded; ++i) w.write_u8(0xCD);
    uint32_t total = static_cast<uint32_t>(w.pos() - chunk_pos);
    w.patch_u32(size_pos, total);
    w.patch_u32(size_pos + 4, static_cast<uint32_t>(data_start));
}

static void write_lighting(BinaryWriter& w, const LvlLightingInfo& li, uint32_t version) {
    if (version >= 45) w.write_f32(li.blend_time);

    for (float f : li.ambient)    w.write_f32(f);
    for (float f : li.specular)   w.write_f32(f);
    for (float f : li.upper_hemi) w.write_f32(f);
    write_vec3(w, li.position);

    if (version >= 39) {
        auto write_dd = [&](const LvlDrawDistances& dd) {
            w.write_f32(dd.fog_near);
            w.write_f32(dd.fog_far);
            w.write_f32(dd.post_fog_solid);
            w.write_f32(dd.post_fog_fade);
            w.write_f32(dd.static_obj_distance);
            w.write_f32(dd.dynamic_obj_distance);
        };
        write_dd(li.min_draw);
        write_dd(li.max_draw);
    }

    if (version >= 40) {
        w.write_u32(static_cast<uint32_t>(li.cull_vals.size()));
        for (auto& cv : li.cull_vals) {
            w.write_u32(cv.group_id);
            w.write_f32(cv.min);
            w.write_f32(cv.max);
        }
    }

    if (version >= 31 && version < 39) {
        w.write_f32(li.fog_near);
        w.write_f32(li.fog_far);
    }

    if (version >= 31) {
        for (float f : li.fog_color) w.write_f32(f);
    }

    if (version >= 36) {
        for (float f : li.dir_light) w.write_f32(f);
    }

    if (version < 42) {
        write_vec3(w, li.start_position);
        if (version >= 33) write_quat_wxyz(w, li.start_rotation);
    }
}

static void write_skydome(BinaryWriter& w, const LvlSkydomeInfo& si, uint32_t version) {
    w.write_u4_str(si.filename);
    if (version >= 34) {
        w.write_u4_str(si.sky_layer_filename);
        for (auto& rl : si.ring_layer) w.write_u4_str(rl);
    }
}

static void write_editor(BinaryWriter& w, const LvlEditorSettings& es) {
    size_t block_size_pos = w.pos();
    w.write_u32(0);
    size_t block_start = w.pos();
    w.write_u32(static_cast<uint32_t>(es.saved_colors.size()));
    for (auto& c : es.saved_colors) {
        w.write_f32(c.r);
        w.write_f32(c.g);
        w.write_f32(c.b);
    }
    uint32_t block_size = static_cast<uint32_t>(w.pos() - block_start);
    w.patch_u32(block_size_pos, block_size);
}

static void write_object(BinaryWriter& w, const LvlObject& obj, uint32_t version) {
    w.write_u64(obj.object_id);
    w.write_u32(obj.lot);
    if (version >= 38) w.write_u32(static_cast<uint32_t>(obj.node_type));
    if (version >= 32) w.write_u32(obj.glom_id);
    write_vec3(w, obj.position);
    write_quat_wxyz(w, obj.rotation);
    w.write_f32(obj.scale);
    write_config(w, obj.config_text, obj.config);
    if (version >= 7) write_render_technique(w, obj.render_technique);
}

static void write_particle(BinaryWriter& w, const LvlParticle& p, uint32_t version) {
    if (version >= 43) w.write_s16(p.priority);
    write_vec3(w, p.position);
    write_quat_wxyz(w, p.rotation);
    w.write_wstr32_utf8(p.effect_names);
    if (version < 46) {
        w.write_u16(p.unused_u16);
    } else {
        write_config(w, p.config_text, p.config);
    }
}

// Count, particles, then (if the client stopped early) the bytes it never read.
static void write_particles(BinaryWriter& w, const LvlFile& lvl) {
    bool stopped = !lvl.particles_unread_tail.empty();
    w.write_u32(stopped ? lvl.particles_declared_count : static_cast<uint32_t>(lvl.particles.size()));
    for (const LvlParticle& p : lvl.particles) write_particle(w, p, lvl.version);
    w.write_bytes(lvl.particles_unread_tail.data(), lvl.particles_unread_tail.size());
}

// The 520-byte (260 WCHAR) sound name of versions before 35.
static void write_old_sound_name(BinaryWriter& w, const LvlEnvBlock& block) {
    if (block.old_name_buffer.size() == 520) {
        size_t units = 0;
        const auto& b = block.old_name_buffer;
        while (units < 260 && (b[units * 2] | b[units * 2 + 1]) != 0) ++units;
        if (utf16le_bytes_to_utf8(std::span<const uint8_t>(b.data(), units * 2)) == block.old_name) {
            w.write_bytes(b.data(), 520);
            return;
        }
    }
    auto units = utf8_to_utf16(block.old_name);
    if (units.size() > 259) throw LvlError("lvl_write: sound name longer than 259 characters");
    for (uint16_t u : units) w.write_u16(u);
    w.write_zeros(520 - units.size() * 2);
}

// Old pre-chunked container — sequential sections, mirroring parse_old_lvl.
static std::vector<uint8_t> write_old_lvl(const LvlFile& lvl) {
    BinaryWriter w;

    const uint32_t v = lvl.version;
    w.write_u16(static_cast<uint16_t>(v));
    w.write_u16(lvl.old_second_version);
    if (v >= 32) w.write_u8(lvl.no_editor_settings);
    if (v >= 37) w.write_u32(lvl.revision);

    write_lighting(w, lvl.environment.lighting, v);
    write_skydome(w, lvl.environment.skydome, v);
    if (v >= 37 && lvl.no_editor_settings == 0) {
        write_editor(w, lvl.environment.editor);
    }
    if (v < 3) {
        if (!lvl.objects.empty() || !lvl.old_env_blocks.empty() || !lvl.particles.empty()) {
            throw LvlError("lvl_write: a version " + std::to_string(v) +
                           " file has no object, sound or particle section");
        }
        return std::move(w.data());
    }

    w.write_u32(lvl.objects_truncated ? lvl.objects_declared_count
                                      : static_cast<uint32_t>(lvl.objects.size()));
    for (const LvlObject& obj : lvl.objects) {
        write_object(w, obj, v);
    }
    if (lvl.objects_truncated) {
        w.write_bytes(lvl.objects_truncated_tail.data(), lvl.objects_truncated_tail.size());
        return std::move(w.data());
    }
    if (v < 5) {
        if (!lvl.old_env_blocks.empty() || !lvl.particles.empty()) {
            throw LvlError("lvl_write: a version " + std::to_string(v) + " file has no sound or particle section");
        }
        return std::move(w.data());
    }

    w.write_u32(static_cast<uint32_t>(lvl.old_env_blocks.size()));
    for (const LvlEnvBlock& block : lvl.old_env_blocks) {
        write_vec3(w, block.position);
        if (v >= 35) {
            write_config(w, block.config_text, block.config);
        } else {
            write_old_sound_name(w, block);
        }
    }

    if (lvl.has_particles || !lvl.particles.empty() || v >= 44) write_particles(w, lvl);

    return std::move(w.data());
}

std::vector<uint8_t> lvl_write(const LvlFile& lvl) {
    if (lvl.old_format) {
        return write_old_lvl(lvl);
    }
    if (!lvl.old_env_blocks.empty()) {
        throw LvlError("lvl_write: sounds exist only in the old (unchunked) layout");
    }
    BinaryWriter w;
    uint32_t version = lvl.version;

    BinaryWriter obj_payload;
    obj_payload.write_u32(static_cast<uint32_t>(lvl.objects.size()));
    for (auto& obj : lvl.objects) {
        write_object(obj_payload, obj, version);
    }

    BinaryWriter particle_payload;
    write_particles(particle_payload, lvl);

    // === Chunk 1000 (fib) ===
    size_t fib_size_pos = write_chunk_header(w, 1000, lvl.fib_chunk.header_version, lvl.fib_chunk.data_version);
    size_t fib_data_start = w.pos();
    w.write_u32(version);
    w.write_u32(lvl.revision);
    size_t ofs_env_pos = w.pos();      w.write_u32(0);
    size_t ofs_obj_pos = w.pos();      w.write_u32(0);
    size_t ofs_particle_pos = w.pos(); w.write_u32(0);
    finish_chunk(w, fib_size_pos, fib_data_start);

    // === Chunk 2000 (environment) ===
    if (lvl.has_environment) {
        w.patch_u32(ofs_env_pos, static_cast<uint32_t>(w.pos()));

        size_t env_size_pos = write_chunk_header(w, 2000, lvl.env_header_version, lvl.env_data_version);
        size_t env_data_start = w.pos();

        size_t lighting_ofs_pos = w.pos(); w.write_u32(0);
        size_t skydome_ofs_pos  = w.pos(); w.write_u32(0);
        size_t editor_ofs_pos   = w.pos(); w.write_u32(0);

        // With no lighting the client reads none of the three parts; all offsets stay 0.
        if (lvl.environment.has_lighting) {
            w.patch_u32(lighting_ofs_pos, static_cast<uint32_t>(w.pos()));
            write_lighting(w, lvl.environment.lighting, version);

            w.patch_u32(skydome_ofs_pos, static_cast<uint32_t>(w.pos()));
            write_skydome(w, lvl.environment.skydome, version);
        }

        if (lvl.environment.has_lighting && version >= 37 && lvl.environment.has_editor) {
            w.patch_u32(editor_ofs_pos, static_cast<uint32_t>(w.pos()));
            write_editor(w, lvl.environment.editor);
        }

        finish_chunk(w, env_size_pos, env_data_start);
    }

    // === Chunk 2001 (objects) ===
    if (lvl.has_objects || !lvl.objects.empty()) {
        w.patch_u32(ofs_obj_pos, static_cast<uint32_t>(w.pos()));

        size_t obj_size_pos = write_chunk_header(w, 2001, lvl.objects_chunk.header_version, lvl.objects_chunk.data_version);
        size_t obj_data_start = w.pos();
        w.write_bytes(obj_payload.data().data(), obj_payload.data().size());
        finish_chunk(w, obj_size_pos, obj_data_start);
    }

    // === Chunk 2002 (particles) ===
    if (lvl.has_particles || !lvl.particles.empty()) {
        w.patch_u32(ofs_particle_pos, static_cast<uint32_t>(w.pos()));

        size_t particle_size_pos = write_chunk_header(w, 2002, lvl.particles_chunk.header_version, lvl.particles_chunk.data_version);
        size_t particle_data_start = w.pos();
        w.write_bytes(particle_payload.data().data(), particle_payload.data().size());
        finish_chunk(w, particle_size_pos, particle_data_start);
    }

    return w.data();
}

} // namespace lu::assets
