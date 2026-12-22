#include "forkparticle/psb/psb_writer.h"

#include "forkparticle/psb/psb_internal.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace lu::assets {

namespace psb_detail {

static void check_count(size_t have, int32_t stored, const char* what) {
    if (stored < 0 || have != size_t(stored))
        throw PsbError(std::string("PSB write: ") + what + " count does not match its array (call psb_relayout)");
}

static size_t at(size_t base, uint32_t off) { return base + off; }

void write_assets(Out& w, size_t at_, const std::vector<PsbAsset>& v) {
    for (size_t i = 0; i < v.size(); ++i) {
        size_t o = at_ + i * kPsbAssetSize;
        w.i32(o, v[i].type);
        w.put(o + 0x04, v[i].key.data(), v[i].key.size());
        w.put(o + 0x2c, v[i].uv.data(), 16);
        w.u32(o + 0x3c, v[i].data_pointer);
    }
}

static void write_info(Out& w, size_t base, bool key, const PsbEmitterInfo& e, int depth);

void write_track(Out& w, size_t t, const PsbAnimTrack& tr, int depth) {
    check_count(tr.key_offsets.size(), int32_t(tr.keys.size()), "animation key offset");
    w.put(t, tr.name.data(), tr.name.size());
    w.u32(t + 0x20, tr.flags);
    w.f32(t + 0x24, tr.fps);
    w.i32(t + 0x28, int32_t(tr.keys.size()));
    w.u32(t + 0x2c, tr.keys_offset);
    w.i32(t + 0x30, 0);
    w.u32(t + 0x34, tr.interp_flags_offset);
    w.i32(t + 0x38, 0);
    w.u32(t + 0x3c, tr.notes_offset);
    for (size_t k = 0; k < tr.keys.size(); ++k) w.u32(t + tr.keys_offset + 4 * k, tr.key_offsets[k]);
    // Ascending order: where a key's arrays run into the next key (6 LU files), the next
    // key's own bytes are written last, as in the original.
    for (size_t k = 0; k < tr.keys.size(); ++k) {
        size_t ko = t + tr.key_offsets[k];
        w.u32(ko, tr.keys[k].frame);
        write_info(w, ko, true, tr.keys[k].info, depth + 1);
    }
}

void write_info_fields(Out& w, size_t o, const PsbEmitterInfo& e) {
    w.u32(o + 0x00, e.header_size);
    w.u32(o + 0x04, e.data_size);
    w.u32(o + 0x08, e.particle_id);
    w.u32(o + 0x0c, e.section_offset);
    w.color(o + 0x10, e.initial_color);
    w.color(o + 0x20, e.trans_color_1);
    w.color(o + 0x30, e.trans_color_2);
    w.color(o + 0x40, e.final_color);
    w.f32(o + 0x50, e.color_ratio_1);
    w.f32(o + 0x54, e.color_ratio_2);
    w.f32(o + 0x58, e.life_min);
    w.f32(o + 0x5c, e.life_var);
    w.f32(o + 0x60, e.vel_min);
    w.f32(o + 0x64, e.vel_var);
    w.u32(o + 0x68, e.flags);
    w.f32(o + 0x6c, e.initial_scale);
    w.f32(o + 0x70, e.trans_scale);
    w.f32(o + 0x74, e.final_scale);
    w.f32(o + 0x78, e.scale_ratio);
    w.f32(o + 0x7c, e.rot_min);
    w.f32(o + 0x80, e.rot_var);
    w.f32(o + 0x84, e.drag);
    w.put(o + 0x88, e.scale.data(), 16);
    w.put(o + 0x98, e.rotation.data(), 16);
    w.color(o + 0xa8, e.tint);
    w.f32(o + 0xb8, e.iscale_var);
    w.f32(o + 0xbc, e.tscale_var);
    w.f32(o + 0xc0, e.fscale_var);
    w.f32(o + 0xc4, e.sim_life);
    w.f32(o + 0xc8, e.emitter_life);
    w.f32(o + 0xcc, e.emit_rate);
    w.f32(o + 0xd0, e.gravity);
    w.f32(o + 0xd4, e.plane_w);
    w.f32(o + 0xd8, e.plane_h);
    w.f32(o + 0xdc, e.plane_d);
    w.f32(o + 0xe0, e.cone_radius);
    w.f32(o + 0xe4, e.max_particles);
    w.u32(o + 0xe8, e.volume_type);
    w.put(o + 0xec, e.bounds_min.data(), 12);
    w.put(o + 0xf8, e.bounds_max.data(), 12);
    w.i32(o + 0x104, e.num_burst);
    w.f32(o + 0x108, e.anim_speed);
    w.i32(o + 0x10c, e.blend_mode);
    w.f32(o + 0x110, e.time_delta_mult);
    w.i32(o + 0x114, e.num_point_forces);
    w.u32(o + 0x118, e.forces_offset);
    w.i32(o + 0x11c, e.custom_data_size);
    w.u32(o + 0x120, e.custom_data_offset);
    w.i32(o + 0x124, e.num_assets);
    w.u32(o + 0x128, e.current_asset);
    w.u32(o + 0x12c, e.assets_offset);
    w.i32(o + 0x130, e.num_emission_assets);
    w.u32(o + 0x134, e.emission_assets_offset);
    w.i32(o + 0x138, e.anim_track_size);
    w.u32(o + 0x13c, e.anim_track_offset);
    w.f32(o + 0x140, e.emitter_offset_x);
    w.f32(o + 0x144, e.emitter_offset_y);
    w.f32(o + 0x148, e.emitter_offset_z);
    w.u32(o + 0x14c, e.group_offset_w);
    w.put(o + 0x150, e.group_name.data(), e.group_name.size());
    w.u32(o + 0x170, e.path_flags);
    w.i32(o + 0x174, e.num_path_points);
    w.u32(o + 0x178, e.path_points_offset);
    w.u32(o + 0x17c, e.path_curve_offset);
    w.i32(o + 0x180, e.num_shader_assets);
    w.u32(o + 0x184, e.shader_assets_offset);
    w.f32(o + 0x188, e.path_dist_min);
    w.f32(o + 0x18c, e.path_dist_var);
    w.f32(o + 0x190, e.path_speed);
    w.i32(o + 0x194, e.num_ref_assets);
    w.u32(o + 0x198, e.ref_assets_offset);
    w.f32(o + 0x19c, e.delay_min);
    w.f32(o + 0x1a0, e.delay_max);
}

void write_chunks(Out& w, size_t p, const std::vector<PsbChunk>& v) {
    for (const auto& c : v) {
        w.put(p, c.key.data(), c.key.size());
        w.i32(p + 0x20, c.type);
        w.i32(p + 0x24, int32_t(c.data.size()));
        w.i32(p + 0x28, c.version);
        if (!c.data.empty()) w.put(p + kPsbChunkHeaderSize, c.data.data(), c.data.size());
        p += kPsbChunkHeaderSize + c.data.size();
    }
}

void write_forces(Out& w, size_t at_, const std::vector<PsbForce>& v) {
    for (size_t i = 0; i < v.size(); ++i) {
        size_t p = at_ + i * kPsbForceSize;
        const PsbForce& f = v[i];
        w.put(p, f.position.data(), 12);
        w.f32(p + 0x0c, f.strength);
        w.f32(p + 0x10, f.radius);
        w.f32(p + 0x14, f.type);
        w.put(p + 0x18, f.unused.data(), 8);
    }
}

static void write_info(Out& w, size_t base, bool key, const PsbEmitterInfo& e, int depth) {
    if (depth > 2) throw PsbError("PSB write: animation keys nest too deeply");
    check_count(e.assets.size(), e.num_assets, "asset");
    check_count(e.emission_assets.size(), e.num_emission_assets, "emission asset");
    check_count(e.forces.size(), e.num_point_forces, "point force");
    check_count(e.anim_track.size(), e.anim_track_size ? 1 : 0, "animation track");
    size_t chunk_bytes = 0;
    for (const auto& c : e.custom_data) chunk_bytes += kPsbChunkHeaderSize + c.data.size();
    check_count(chunk_bytes, e.custom_data_size, "custom data size");

    size_t o = key ? base + 4 : base;
    write_info_fields(w, o, e);

    write_chunks(w, at(base, e.custom_data_offset), e.custom_data);
    if (!e.anim_track.empty()) write_track(w, at(base, e.anim_track_offset), e.anim_track[0], depth);
    write_assets(w, at(base, e.assets_offset), e.assets);
    write_assets(w, at(base, e.emission_assets_offset), e.emission_assets);
    write_forces(w, at(base, e.forces_offset), e.forces);
}

// ── relayout ──

static size_t key_size(const PsbEmitterInfo& e);

size_t track_size(const PsbAnimTrack& tr) {
    size_t n = kPsbTrackHeaderSize + 4 * tr.keys.size();
    for (const auto& k : tr.keys) n += key_size(k.info);
    return n;
}

static size_t custom_size(const PsbEmitterInfo& e) {
    size_t n = 0;
    for (const auto& c : e.custom_data) n += kPsbChunkHeaderSize + c.data.size();
    return n;
}

static size_t key_size(const PsbEmitterInfo& e) {
    size_t n = 4 + kPsbInfoSize + custom_size(e);
    for (const auto& t : e.anim_track) n += track_size(t);
    return n + (e.assets.size() + e.emission_assets.size()) * kPsbAssetSize + e.forces.size() * kPsbForceSize;
}

// Lays out e's arrays from `pos` (relative to the info's base); returns the end.
static size_t layout_info(PsbEmitterInfo& e, size_t pos, bool top, PsbPathCurve* curve);

void layout_track(PsbAnimTrack& tr) {
    tr.keys_offset = kPsbTrackHeaderSize;
    tr.interp_flags_offset = kPsbTrackHeaderSize;
    tr.notes_offset = uint32_t(kPsbTrackHeaderSize + 4 * tr.keys.size());
    tr.key_offsets.resize(tr.keys.size());
    size_t pos = tr.notes_offset;
    for (size_t k = 0; k < tr.keys.size(); ++k) {
        tr.key_offsets[k] = uint32_t(pos);
        pos += layout_info(tr.keys[k].info, 4 + kPsbInfoSize, false, nullptr);
    }
}

static size_t layout_info(PsbEmitterInfo& e, size_t pos, bool top, PsbPathCurve* curve) {
    e.num_assets = int32_t(e.assets.size());
    e.num_emission_assets = int32_t(e.emission_assets.size());
    e.num_point_forces = int32_t(e.forces.size());
    e.custom_data_size = int32_t(custom_size(e));
    // In a key, an empty custom data block has offset 0 (every LU key); in the file's
    // own info the exporter always points it just past the info.
    e.custom_data_offset = (!top && e.custom_data.empty()) ? 0u : uint32_t(pos);
    pos += e.custom_data_size;
    if (curve) {
        e.path_curve_offset = uint32_t(pos);
        curve->points_offset = uint32_t(pos + kPsbCurveHeaderSize);
        curve->segments_offset = uint32_t(curve->points_offset + 12 * curve->points.size());
        pos = curve->segments_offset + 12 * curve->segments.size();
    }
    if (!e.anim_track.empty()) {
        layout_track(e.anim_track[0]);
        e.anim_track_offset = uint32_t(pos);
        e.anim_track_size = int32_t(track_size(e.anim_track[0]));
        pos += e.anim_track_size;
    } else {
        e.anim_track_size = 0;
        // Without a track the exporter still points at where it would be.
        if (top) e.anim_track_offset = uint32_t(pos);
    }
    e.assets_offset = uint32_t(pos);
    pos += e.assets.size() * kPsbAssetSize;
    e.emission_assets_offset = uint32_t(pos);
    pos += e.emission_assets.size() * kPsbAssetSize;
    e.forces_offset = uint32_t(pos);
    pos += e.forces.size() * kPsbForceSize;
    return pos;
}

} // namespace psb_detail

std::vector<uint8_t> psb_write(const PsbFile& psb) {
    using namespace psb_detail;
    check_count(psb.shader_assets.size(), psb.num_shader_assets, "shader asset");
    check_count(psb.ref_assets.size(), psb.num_ref_assets, "reference asset");
    if ((psb.path_flags != 0) != psb.path_curve.has_value())
        throw PsbError("PSB write: path_flags and path_curve disagree");

    Out w;
    w.ensure(kPsbInfoSize);
    write_info(w, 0, false, psb, 0);
    write_assets(w, psb.ref_assets_offset, psb.ref_assets);
    write_assets(w, psb.shader_assets_offset, psb.shader_assets);
    if (psb.path_curve) {
        const PsbPathCurve& c = *psb.path_curve;
        if (c.points.size() != c.segments.size()) throw PsbError("PSB write: path curve points and segments differ in count");
        size_t p = psb.path_curve_offset;
        w.i32(p, int32_t(c.points.size()));
        w.f32(p + 4, c.length);
        w.u32(p + 8, c.points_offset);
        w.u32(p + 12, c.segments_offset);
        w.put(p + 16, c.origin.data(), 12);
        for (size_t i = 0; i < c.points.size(); ++i) {
            w.put(c.points_offset + 12 * i, c.points[i].data(), 12);
            w.put(c.segments_offset + 12 * i, c.segments[i].data(), 12);
        }
    }
    return std::move(w.buf);
}

void psb_relayout(PsbFile& psb) {
    using namespace psb_detail;
    psb.data_size = kPsbInfoSize;
    psb.path_flags = psb.path_curve ? (psb.path_flags ? psb.path_flags : 1u) : 0u;
    size_t pos = layout_info(psb, kPsbInfoSize, true, psb.path_curve ? &*psb.path_curve : nullptr);
    psb.num_ref_assets = int32_t(psb.ref_assets.size());
    psb.ref_assets_offset = uint32_t(pos);
    pos += psb.ref_assets.size() * kPsbAssetSize;
    psb.num_shader_assets = int32_t(psb.shader_assets.size());
    psb.shader_assets_offset = uint32_t(pos);
}

bool psb_apply_texture_views(PsbFile& psb) {
    if (psb.textures.size() != psb.texture_uv_rects.size())
        throw PsbError("PSB: textures and texture_uv_rects differ in length");
    for (const auto& a : psb.assets)
        if (a.type != static_cast<int32_t>(PsbAssetType::Texture))
            throw PsbError("PSB: file has non-texture assets; edit `assets` directly");
    const size_t old_count = psb.assets.size();
    psb.assets.resize(psb.textures.size());
    for (size_t i = 0; i < psb.assets.size(); ++i) {
        PsbAsset& a = psb.assets[i];
        if (i >= old_count) a.type = static_cast<int32_t>(PsbAssetType::Texture);
        if (i >= old_count || a.key_string() != psb.textures[i]) a.set_key(psb.textures[i]);
        const auto& r = psb.texture_uv_rects[i];
        const auto shown = psb_asset_uv_rect(a);
        if (i >= old_count || shown.u_min != r.u_min || shown.v_min != r.v_min ||
            shown.u_max != r.u_max || shown.v_max != r.v_max)
            a.uv = {r.u_min, r.v_min, r.u_max, r.v_max};
    }
    psb.num_assets = int32_t(psb.assets.size());
    return psb.assets.size() != old_count;
}

} // namespace lu::assets
