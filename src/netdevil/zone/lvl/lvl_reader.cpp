#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/common/ldf/ldf_reader.h"
#include "common/binary_reader/binary_reader.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// Reads .lvl files the way the 1.10.64 client does (SceneLoader, legouniverse.exe):
//   LoadLvlFile          @ 01048a90  (old flat layout vs. CHNK layout)
//   ReadLvlHeader        @ 010117d0
//   ReadLightingInfo     @ 0102f8f0
//   ReadSkydomeInfo      @ 0102f550
//   ReadEditorSettings   @ 0101b090
//   ReadLvlGameObjects   @ 0103c420 / ReadLvlObjectData @ 0103ba20
//   LoadSounds           @ 0103c110
//   LoadParticles        @ 01048320
//   EnvironmentChunk::ReadLvlChunk2000 @ 01065720
// Every short read throws LvlError. The one exception is an old-format file that ends
// inside its object list (see LvlFile::objects_truncated).

namespace lu::assets {

namespace {

// Version thresholds (the client's own gates).
constexpr uint32_t kMinObjects            = 3;   // objects section from here
constexpr uint32_t kSoundsFrom            = 5;   // sounds + particles sections
constexpr uint32_t kRenderTechniquesFrom  = 7;
constexpr uint32_t kDrawDistancesFrom     = 31;  // fog near/far + fog colour
constexpr uint32_t kHeaderFlagFrom        = 32;  // header no-editor-settings byte; object glom id
constexpr uint32_t kSpawnRotationFrom     = 33;
constexpr uint32_t kSkydomeExtrasFrom     = 34;
constexpr uint32_t kSoundConfigFrom       = 35;  // before: a 260-WCHAR name
constexpr uint32_t kDirectionalFrom       = 36;
constexpr uint32_t kRevisionFrom          = 37;  // header revision; editor settings
constexpr uint32_t kNodeTypeFrom          = 38;
constexpr uint32_t kFullDrawDistancesFrom = 39;
constexpr uint32_t kCullSettingsFrom      = 40;
constexpr uint32_t kSpawnPointBefore      = 42;
constexpr uint32_t kParticlePriorityFrom  = 43;
constexpr uint32_t kParticlesAlwaysFrom   = 44;
constexpr uint32_t kBlendTimeFrom         = 45;
constexpr uint32_t kParticleConfigFrom    = 46;

constexpr size_t kChunkHeaderSize = 20;  // magic, id, header_version, data_version, size, data_offset

struct ChunkHeader {
    uint32_t id = 0;
    uint16_t header_version = 0;
    uint16_t data_version = 0;
    uint32_t total_size = 0;   // whole chunk, header included
    uint32_t data_offset = 0;  // absolute offset of the payload
    size_t   pos = 0;          // absolute offset of the "CHNK" magic
};

ChunkHeader read_chunk_header(std::span<const uint8_t> file, size_t at, uint32_t expected_id) {
    if (at > file.size() || file.size() - at < kChunkHeaderSize) {
        throw LvlError("LVL: chunk " + std::to_string(expected_id) + " header at " +
                       std::to_string(at) + " is past the end of the file");
    }
    BinaryReader r(file.subspan(at, kChunkHeaderSize));
    if (r.read_u32() != LVL_CHUNK_MAGIC) {
        throw LvlError("LVL: no CHNK magic at " + std::to_string(at));
    }
    ChunkHeader h;
    h.pos = at;
    h.id = r.read_u32();
    h.header_version = r.read_u16();
    h.data_version = r.read_u16();
    h.total_size = r.read_u32();
    h.data_offset = r.read_u32();
    if (h.id != expected_id) {
        throw LvlError("LVL: chunk at " + std::to_string(at) + " is " + std::to_string(h.id) +
                       ", expected " + std::to_string(expected_id));
    }
    if (h.total_size < kChunkHeaderSize || h.total_size > file.size() - at ||
        h.data_offset < at + kChunkHeaderSize || h.data_offset > at + h.total_size) {
        throw LvlError("LVL: chunk " + std::to_string(h.id) + " at " + std::to_string(at) +
                       " has a bad size/data offset");
    }
    // Between the 20-byte header and the payload the editor leaves 0xCD filler (12 bytes
    // in every known file). Anything else there would be data nobody reads.
    for (size_t i = at + kChunkHeaderSize; i < h.data_offset; ++i) {
        if (file[i] != 0xCD) {
            throw LvlError("LVL: non-padding byte between the header and the payload of chunk " +
                           std::to_string(h.id) + " at " + std::to_string(at));
        }
    }
    return h;
}

Vec3 read_vec3(BinaryReader& r) {
    Vec3 v;
    v.x = r.read_f32();
    v.y = r.read_f32();
    v.z = r.read_f32();
    return v;
}

// Quaternion stored W-first in the file; our struct is XYZW.
Quat read_quat_wxyz(BinaryReader& r) {
    Quat q;
    q.w = r.read_f32();
    q.x = r.read_f32();
    q.y = r.read_f32();
    q.z = r.read_f32();
    return q;
}

// LuzReader::ReadString32: u32 byte count + narrow bytes. Kept byte-for-byte (the
// client drops one trailing NUL when it uses the string; we keep the stored bytes).
std::string read_u4_str(BinaryReader& r) {
    uint32_t len = r.read_u32();
    auto bytes = r.read_bytes(len);
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

// A fixed 64-byte narrow field: the string is everything up to the first NUL.
std::string fixed_str(std::span<const uint8_t> bytes) {
    size_t len = 0;
    while (len < bytes.size() && bytes[len] != 0) ++len;
    return std::string(reinterpret_cast<const char*>(bytes.data()), len);
}

// u32 char count + UTF-16LE config text: decoded losslessly, then parsed like the client.
void read_config(BinaryReader& r, std::string& text, std::vector<LdfEntry>& entries) {
    text = r.read_wstr32_utf8();
    entries = ldf_parse_name_value(text);
}

// ── Environment ───────────────────────────────────────────────────────────────

LvlLightingInfo parse_lighting(BinaryReader& r, uint32_t version) {
    LvlLightingInfo li;

    if (version >= kBlendTimeFrom) li.blend_time = r.read_f32();

    for (float& f : li.ambient)    f = r.read_f32();
    for (float& f : li.specular)   f = r.read_f32();
    for (float& f : li.upper_hemi) f = r.read_f32();
    li.position = read_vec3(r);

    if (version >= kDrawDistancesFrom) {
        if (version < kFullDrawDistancesFrom) {
            // Fog near/far only (the client copies them to both min and max).
            li.fog_near = r.read_f32();
            li.fog_far  = r.read_f32();
        } else {
            li.has_draw_distances = true;
            auto read_dd = [&](LvlDrawDistances& d) {
                d.fog_near = r.read_f32();
                d.fog_far = r.read_f32();
                d.post_fog_solid = r.read_f32();
                d.post_fog_fade = r.read_f32();
                d.static_obj_distance = r.read_f32();
                d.dynamic_obj_distance = r.read_f32();
            };
            read_dd(li.min_draw);
            read_dd(li.max_draw);
            if (version >= kCullSettingsFrom) {
                uint32_t num = r.read_u32();
                for (uint32_t i = 0; i < num; ++i) {
                    LvlCullVal cv;
                    cv.group_id = r.read_u32();
                    cv.min      = r.read_f32();
                    cv.max      = r.read_f32();
                    li.cull_vals.push_back(cv);
                }
            }
        }
        for (float& f : li.fog_color) f = r.read_f32();
    }

    if (version >= kDirectionalFrom) {
        for (float& f : li.dir_light) f = r.read_f32();
    }

    if (version < kSpawnPointBefore) {
        li.has_spawn = true;
        li.start_position = read_vec3(r);
        if (version >= kSpawnRotationFrom) li.start_rotation = read_quat_wxyz(r);
    }
    return li;
}

LvlSkydomeInfo parse_skydome(BinaryReader& r, uint32_t version) {
    LvlSkydomeInfo si;
    si.filename = read_u4_str(r);
    if (version >= kSkydomeExtrasFrom) {
        si.sky_layer_filename = read_u4_str(r);
        for (auto& rl : si.ring_layer) rl = read_u4_str(r);
    }
    return si;
}

// u32 block size, u32 colour count, count × 3 floats. The client reads the colours and
// not the size (except when it skips the block); we check the two agree.
LvlEditorSettings parse_editor(BinaryReader& r) {
    LvlEditorSettings es;
    uint32_t block_size = r.read_u32();
    size_t start = r.pos();
    uint32_t num_colors = r.read_u32();
    for (uint32_t i = 0; i < num_colors; ++i) {
        LvlEditorColor c;
        c.r = r.read_f32();
        c.g = r.read_f32();
        c.b = r.read_f32();
        es.saved_colors.push_back(c);
    }
    if (r.pos() - start != block_size) {
        throw LvlError("LVL: editor settings size " + std::to_string(block_size) +
                       " does not match its " + std::to_string(num_colors) + " colours");
    }
    return es;
}

// A sub-reader for one part of the environment chunk: from an absolute offset to the end
// of the chunk (the part must lie inside its chunk).
BinaryReader reader_at(std::span<const uint8_t> file, uint32_t offset, size_t data_start,
                       size_t chunk_end, const char* what) {
    if (offset < data_start || offset >= chunk_end) {
        throw LvlError(std::string("LVL: ") + what + " offset " + std::to_string(offset) +
                       " is outside the environment chunk");
    }
    return BinaryReader(file.subspan(offset, chunk_end - offset));
}

// Every byte of the environment chunk's payload that no part covers must be 0xCD filler
// (the editor pads the chunk to 16 bytes). `parts` are [start, end) absolute ranges.
void check_env_coverage(std::span<const uint8_t> file, size_t data_start, size_t chunk_end,
                        std::vector<std::pair<size_t, size_t>> parts) {
    std::sort(parts.begin(), parts.end());
    size_t at = data_start;
    auto filler = [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
            if (file[i] != 0xCD) {
                throw LvlError("LVL: byte " + std::to_string(i) +
                               " of the environment chunk belongs to no part and is not padding");
            }
        }
    };
    for (auto [b, e] : parts) {
        if (b < at) throw LvlError("LVL: environment chunk parts overlap");
        filler(at, b);
        at = e;
    }
    filler(at, chunk_end);
}

// ── Objects ───────────────────────────────────────────────────────────────────

LvlRenderTechnique read_render_technique(BinaryReader& r) {
    LvlRenderTechnique rt;
    uint32_t num_attrs = r.read_u32();
    if (num_attrs == 0) return rt;

    auto name = r.read_bytes(64);
    rt.name_field.assign(name.begin(), name.end());
    rt.name = fixed_str(name);
    for (uint32_t i = 0; i < num_attrs; ++i) {
        LvlRenderAttr attr;
        auto an = r.read_bytes(64);
        attr.name_field.assign(an.begin(), an.end());
        attr.name          = fixed_str(an);
        attr.num_floats    = r.read_u32();
        attr.is_color_byte = r.read_u8();
        attr.is_color      = attr.is_color_byte != 0;
        for (float& f : attr.values) f = r.read_f32();
        rt.attrs.push_back(std::move(attr));
    }
    return rt;
}

LvlObject parse_object(BinaryReader& r, uint32_t version) {
    LvlObject obj;
    obj.object_id = r.read_u64();
    obj.lot       = r.read_u32();
    if (version >= kNodeTypeFrom) obj.node_type = static_cast<LvlNodeType>(r.read_u32());
    if (version >= kHeaderFlagFrom) obj.glom_id = r.read_u32();
    obj.position = read_vec3(r);
    obj.rotation = read_quat_wxyz(r);
    obj.scale    = r.read_f32();
    read_config(r, obj.config_text, obj.config);
    if (version >= kRenderTechniquesFrom) obj.render_technique = read_render_technique(r);
    return obj;
}

// ── Particles ─────────────────────────────────────────────────────────────────

LvlParticle parse_particle(BinaryReader& r, uint32_t version) {
    LvlParticle p;
    if (version >= kParticlePriorityFrom) p.priority = r.read_s16();
    p.position = read_vec3(r);
    p.rotation = read_quat_wxyz(r);
    p.effect_names = r.read_wstr32_utf8();
    if (version < kParticleConfigFrom) {
        p.unused_u16 = r.read_u16();
    } else {
        read_config(r, p.config_text, p.config);
    }
    return p;
}

// Reads `count` particles, stopping like the client at the first one with no effect
// names; whatever the client would not read (up to `end`) goes to particles_unread_tail.
void parse_particles(BinaryReader& r, size_t end, uint32_t version, LvlFile& lvl) {
    uint32_t count = r.read_u32();
    lvl.particles_declared_count = count;
    for (uint32_t i = 0; i < count; ++i) {
        lvl.particles.push_back(parse_particle(r, version));
        if (lvl.particles.back().effect_names.empty()) {
            if (r.pos() > end) throw LvlError("LVL: particle data runs past its section");
            auto rest = r.read_bytes(end - r.pos());
            lvl.particles_unread_tail.assign(rest.begin(), rest.end());
            break;
        }
    }
}

// Bytes left in an object/particle chunk after its data: the editor pads each chunk with
// 0xCD (at least one byte) up to a 16-byte boundary. Anything else is an error.
void check_chunk_padding(BinaryReader& r, size_t chunk_end, const char* what) {
    if (r.pos() > chunk_end) {
        throw LvlError(std::string("LVL: ") + what + " data runs past the end of its chunk");
    }
    auto rest = r.read_bytes(chunk_end - r.pos());
    if (rest.size() > 16) {
        throw LvlError(std::string("LVL: ") + std::to_string(rest.size()) +
                       " unread bytes at the end of the " + what + " chunk");
    }
    for (uint8_t b : rest) {
        if (b != 0xCD) {
            throw LvlError(std::string("LVL: non-padding byte left at the end of the ") +
                           what + " chunk");
        }
    }
}

// ── Old (unchunked) layout ────────────────────────────────────────────────────

LvlFile parse_old_lvl(std::span<const uint8_t> data) {
    BinaryReader r(data);
    LvlFile lvl;
    lvl.old_format = true;

    lvl.version = r.read_u16();
    lvl.old_second_version = r.read_u16();
    lvl.env_data_version = lvl.old_second_version;
    const uint32_t v = lvl.version;

    if (v >= kHeaderFlagFrom) lvl.no_editor_settings = r.read_u8();
    if (v >= kRevisionFrom)   lvl.revision = r.read_u32();

    lvl.environment.lighting = parse_lighting(r, v);
    lvl.environment.skydome  = parse_skydome(r, v);
    if (v >= kRevisionFrom && lvl.no_editor_settings == 0) {
        lvl.environment.editor     = parse_editor(r);
        lvl.environment.has_editor = true;
    }
    lvl.has_environment = true;

    if (v < kMinObjects) {
        // The client refuses to read objects (or anything after them) from these.
        if (r.remaining() != 0) {
            throw LvlError("LVL(old): " + std::to_string(r.remaining()) +
                           " bytes after the skydome of a version " + std::to_string(v) +
                           " file, which has no object section");
        }
        return lvl;
    }

    lvl.has_objects = true;
    uint32_t num_objects = r.read_u32();
    lvl.objects_declared_count = num_objects;
    for (uint32_t i = 0; i < num_objects; ++i) {
        size_t start = r.pos();
        try {
            lvl.objects.push_back(parse_object(r, v));
        } catch (const std::out_of_range&) {
            // The file ends inside this object (see LvlFile::objects_truncated).
            lvl.objects_truncated = true;
            auto tail = data.subspan(start);
            lvl.objects_truncated_tail.assign(tail.begin(), tail.end());
            return lvl;
        }
    }

    if (v < kSoundsFrom) {
        if (r.remaining() != 0) {
            throw LvlError("LVL(old): " + std::to_string(r.remaining()) +
                           " bytes after the objects of a version " + std::to_string(v) + " file");
        }
        return lvl;
    }

    uint32_t num_sounds = r.read_u32();
    for (uint32_t i = 0; i < num_sounds; ++i) {
        LvlEnvBlock block;
        block.position = read_vec3(r);
        if (v >= kSoundConfigFrom) {
            read_config(r, block.config_text, block.config);
        } else {
            // A fixed MAX_PATH (260 WCHAR) name buffer.
            auto buf = r.read_bytes(520);
            block.old_name_buffer.assign(buf.begin(), buf.end());
            size_t units = 0;
            while (units < 260 && (buf[units * 2] | buf[units * 2 + 1]) != 0) ++units;
            block.old_name = utf16le_bytes_to_utf8(buf.subspan(0, units * 2));
        }
        lvl.old_env_blocks.push_back(std::move(block));
    }

    // Before version 44 the particle section may be missing (the file ends here).
    if (v < kParticlesAlwaysFrom && r.remaining() == 0) return lvl;

    lvl.has_particles = true;
    parse_particles(r, data.size(), v, lvl);

    if (r.remaining() != 0) {
        throw LvlError("LVL(old): " + std::to_string(r.remaining()) +
                       " unread byte(s) after the particles");
    }
    return lvl;
}

} // anonymous namespace

LvlFile lvl_parse(std::span<const uint8_t> data) {
    if (data.size() < 4) throw LvlError("LVL: file is too short (" + std::to_string(data.size()) + " bytes)");

    // Old flat files have no CHNK magic at offset 0.
    if (memcmp(data.data(), "CHNK", 4) != 0) {
        try {
            return parse_old_lvl(data);
        } catch (const std::out_of_range& e) {
            throw LvlError(std::string("LVL(old): ") + e.what());
        }
    }

    LvlFile lvl;
    try {
        // Chunk 1000 (FIB): version, revision and the offsets of the other three chunks
        // (0 = absent). The client follows these offsets; it does not scan.
        ChunkHeader fib = read_chunk_header(data, 0, 1000);
        lvl.fib_chunk = {fib.header_version, fib.data_version};
        BinaryReader fr(data.subspan(fib.data_offset, fib.pos + fib.total_size - fib.data_offset));
        lvl.version  = fr.read_u32();
        lvl.revision = fr.read_u32();
        uint32_t ofs_env  = fr.read_u32();
        uint32_t ofs_obj  = fr.read_u32();
        uint32_t ofs_part = fr.read_u32();
        check_chunk_padding(fr, fr.size(), "FIB");
        // [start, end) of every chunk: together they must cover the file exactly.
        std::vector<std::pair<size_t, size_t>> chunks{{fib.pos, fib.pos + fib.total_size}};

        if (ofs_env != 0) {
            ChunkHeader h = read_chunk_header(data, ofs_env, 2000);
            chunks.emplace_back(h.pos, h.pos + h.total_size);
            lvl.has_environment  = true;
            lvl.env_header_version = h.header_version;
            lvl.env_data_version = h.data_version;
            const size_t env_end = h.pos + h.total_size;
            BinaryReader er(data.subspan(h.data_offset, env_end - h.data_offset));
            uint32_t ofs_lighting = er.read_u32();
            uint32_t ofs_skydome  = er.read_u32();
            uint32_t ofs_editor   = er.read_u32();
            const size_t parts_start = h.data_offset + 12;
            std::vector<std::pair<size_t, size_t>> parts;
            // The client reads all three parts only when there is lighting.
            lvl.environment.has_lighting = ofs_lighting != 0;
            if (ofs_lighting != 0) {
                auto lr = reader_at(data, ofs_lighting, parts_start, env_end, "lighting");
                lvl.environment.lighting = parse_lighting(lr, lvl.version);
                parts.emplace_back(ofs_lighting, ofs_lighting + lr.pos());
                auto sr = reader_at(data, ofs_skydome, parts_start, env_end, "skydome");
                lvl.environment.skydome = parse_skydome(sr, lvl.version);
                parts.emplace_back(ofs_skydome, ofs_skydome + sr.pos());
                if (lvl.version >= kRevisionFrom && ofs_editor != 0) {
                    auto edr = reader_at(data, ofs_editor, parts_start, env_end, "editor settings");
                    lvl.environment.editor     = parse_editor(edr);
                    lvl.environment.has_editor = true;
                    parts.emplace_back(ofs_editor, ofs_editor + edr.pos());
                } else if (ofs_editor != 0) {
                    throw LvlError("LVL: editor settings offset in a version " +
                                   std::to_string(lvl.version) + " file (the client reads them from 37)");
                }
            } else if (ofs_skydome != 0 || ofs_editor != 0) {
                throw LvlError("LVL: environment chunk has a skydome/editor offset but no lighting");
            }
            check_env_coverage(data, parts_start, env_end, std::move(parts));
        }

        if (ofs_obj != 0) {
            ChunkHeader h = read_chunk_header(data, ofs_obj, 2001);
            lvl.objects_chunk = {h.header_version, h.data_version};
            chunks.emplace_back(h.pos, h.pos + h.total_size);
            lvl.has_objects = true;
            size_t end = h.pos + h.total_size;
            BinaryReader cr(data.subspan(0, end));
            cr.seek(h.data_offset);
            uint32_t count = cr.read_u32();
            lvl.objects_declared_count = count;
            for (uint32_t i = 0; i < count; ++i) {
                lvl.objects.push_back(parse_object(cr, lvl.version));
            }
            check_chunk_padding(cr, end, "object");
        }

        if (ofs_part != 0) {
            ChunkHeader h = read_chunk_header(data, ofs_part, 2002);
            lvl.particles_chunk = {h.header_version, h.data_version};
            chunks.emplace_back(h.pos, h.pos + h.total_size);
            lvl.has_particles = true;
            size_t end = h.pos + h.total_size;
            BinaryReader cr(data.subspan(0, end));
            cr.seek(h.data_offset);
            // Padding is not particle data: give parse_particles the end of the data
            // proper (trailing 0xCD bytes, at most 16) for any unread tail.
            size_t data_end = end;
            while (data_end > cr.pos() && end - data_end < 16 && data[data_end - 1] == 0xCD) --data_end;
            parse_particles(cr, data_end, lvl.version, lvl);
            check_chunk_padding(cr, end, "particle");
        }

        std::sort(chunks.begin(), chunks.end());
        size_t at = 0;
        for (auto [b, e] : chunks) {
            if (b < at) throw LvlError("LVL: chunk at " + std::to_string(b) + " overlaps the one before it");
            if (b > at) {
                throw LvlError("LVL: " + std::to_string(b - at) + " byte(s) at " + std::to_string(at) +
                               " belong to no chunk");
            }
            at = e;
        }
        if (at != data.size()) {
            throw LvlError("LVL: " + std::to_string(data.size() - at) + " byte(s) after the last chunk");
        }
    } catch (const std::out_of_range& e) {
        throw LvlError(std::string("LVL: ") + e.what());
    }
    return lvl;
}

} // namespace lu::assets
