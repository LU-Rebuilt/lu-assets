#include "forkparticle/psb/psb_reader.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>

namespace lu::assets {

PsbFile::UVRect psb_asset_uv_rect(const PsbAsset& a) {
    const auto& uv = a.uv;
    bool ok = uv[0] >= -0.01f && uv[0] < 1.01f && uv[1] >= -0.01f && uv[1] < 1.01f &&
              uv[2] > 0 && uv[2] <= 1.01f && uv[3] > 0 && uv[3] <= 1.01f &&
              uv[2] - uv[0] > 0.01f && uv[3] - uv[1] > 0.01f;
    return ok ? PsbFile::UVRect{uv[0], uv[1], uv[2], uv[3]} : PsbFile::UVRect{};
}

namespace {

// The file plus a record of every byte range the reader has explained, so that bytes
// nothing accounts for are reported instead of silently skipped.
class Image {
public:
    explicit Image(std::span<const uint8_t> d) : d_(d) {}

    size_t size() const { return d_.size(); }

    void take(uint64_t off, uint64_t len, const char* what) {
        if (off > d_.size() || len > d_.size() - off) {
            throw PsbError(std::string("PSB: ") + what + " at 0x" + hex(off) + " (+0x" + hex(len) +
                           ") runs past the end of the file (0x" + hex(d_.size()) + " bytes)");
        }
        if (len) used_.emplace_back(static_cast<size_t>(off), static_cast<size_t>(off + len));
    }

    uint32_t u32(size_t o) const { uint32_t v; std::memcpy(&v, d_.data() + o, 4); return v; }
    int32_t i32(size_t o) const { int32_t v; std::memcpy(&v, d_.data() + o, 4); return v; }
    float f32(size_t o) const { float v; std::memcpy(&v, d_.data() + o, 4); return v; }
    template <size_t N>
    void bytes(size_t o, std::array<uint8_t, N>& out) const { std::memcpy(out.data(), d_.data() + o, N); }
    template <size_t N>
    void floats(size_t o, std::array<float, N>& out) const { std::memcpy(out.data(), d_.data() + o, N * 4); }
    PsbColor color(size_t o) const { PsbColor c; std::memcpy(&c, d_.data() + o, 16); return c; }
    const uint8_t* at(size_t o) const { return d_.data() + o; }

    // Throws if any byte of the file is not part of a structure the reader parsed.
    void check_covered() {
        std::sort(used_.begin(), used_.end());
        size_t pos = 0;
        for (const auto& [a, b] : used_) {
            if (a > pos) gap(pos, a);
            pos = std::max(pos, b);
        }
        if (pos < d_.size()) gap(pos, d_.size());
    }

    static std::string hex(uint64_t v) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "%llx", static_cast<unsigned long long>(v));
        return buf;
    }

private:
    [[noreturn]] void gap(size_t a, size_t b) {
        throw PsbError("PSB: bytes 0x" + hex(a) + "-0x" + hex(b) +
                       " are not part of any structure the format defines");
    }

    std::span<const uint8_t> d_;
    std::vector<std::pair<size_t, size_t>> used_;
};

void count_check(int32_t n, const char* what) {
    if (n < 0) throw PsbError(std::string("PSB: negative ") + what + " count");
}

std::vector<PsbAsset> read_assets(Image& img, int32_t n, uint64_t at, const char* what) {
    count_check(n, what);
    std::vector<PsbAsset> out;
    if (n == 0) return out;
    img.take(at, uint64_t(n) * kPsbAssetSize, what);
    out.resize(n);
    for (int32_t i = 0; i < n; ++i) {
        size_t o = at + size_t(i) * kPsbAssetSize;
        PsbAsset& a = out[i];
        a.type = img.i32(o);
        img.bytes(o + 0x04, a.key);
        img.floats(o + 0x2c, a.uv);
        a.data_pointer = img.u32(o + 0x3c);
    }
    return out;
}

std::vector<PsbChunk> read_chunks(Image& img, int32_t size, uint64_t at) {
    if (size < 0) throw PsbError("PSB: negative custom data size");
    std::vector<PsbChunk> out;
    if (size == 0) return out;
    img.take(at, size, "custom data");
    // frkPCustomDataIncChunkTracer (0x007ced80): next = chunk + 0x2c + chunk.size
    uint64_t p = at, end = at + size;
    while (p < end) {
        if (end - p < kPsbChunkHeaderSize) throw PsbError("PSB: custom data chunk header runs past the custom data");
        PsbChunk c;
        img.bytes(p, c.key);
        c.type = img.i32(p + 0x20);
        int32_t n = img.i32(p + 0x24);
        c.version = img.i32(p + 0x28);
        if (n < 0 || uint64_t(n) > end - p - kPsbChunkHeaderSize)
            throw PsbError("PSB: custom data chunk size runs past the custom data");
        c.data.assign(img.at(p + kPsbChunkHeaderSize), img.at(p + kPsbChunkHeaderSize) + n);
        out.push_back(std::move(c));
        p += kPsbChunkHeaderSize + n;
    }
    return out;
}

void read_info(Image& img, size_t base, bool key, PsbEmitterInfo& e, int depth);

PsbAnimTrack read_track(Image& img, uint64_t t, int32_t size, int depth) {
    if (depth > 2) throw PsbError("PSB: animation keys nest too deeply");
    if (size < int32_t(kPsbTrackHeaderSize)) throw PsbError("PSB: animation track smaller than its header");
    img.take(t, kPsbTrackHeaderSize, "animation track");
    PsbAnimTrack tr;
    img.bytes(t, tr.name);
    tr.flags = img.u32(t + 0x20);
    tr.fps = img.f32(t + 0x24);
    int32_t n_keys = img.i32(t + 0x28);
    tr.keys_offset = img.u32(t + 0x2c);
    int32_t n_interp = img.i32(t + 0x30);
    tr.interp_flags_offset = img.u32(t + 0x34);
    int32_t n_notes = img.i32(t + 0x38);
    tr.notes_offset = img.u32(t + 0x3c);
    count_check(n_keys, "animation key");
    // No LU file has interpolation flags or notes; their layouts are not established, so
    // refuse them rather than guess.
    if (n_interp != 0) throw PsbError("PSB: animation track has interpolation flags (no LU file does)");
    if (n_notes != 0) throw PsbError("PSB: animation track has notes (no LU file does)");
    img.take(t + tr.keys_offset, uint64_t(n_keys) * 4, "animation key offsets");
    tr.key_offsets.resize(n_keys);
    tr.keys.resize(n_keys);
    for (int32_t k = 0; k < n_keys; ++k) {
        tr.key_offsets[k] = img.u32(t + tr.keys_offset + 4 * size_t(k));
        uint64_t ko = t + tr.key_offsets[k];
        img.take(ko, 4, "animation key frame");
        tr.keys[k].frame = img.u32(ko);
        read_info(img, ko, true, tr.keys[k].info, depth + 1);
    }
    return tr;
}

void read_info(Image& img, size_t base, bool key, PsbEmitterInfo& e, int depth) {
    size_t o = key ? base + 4 : base;
    img.take(o, kPsbInfoSize, key ? "animation key info" : "emitter info");

    e.header_size = img.u32(o + 0x00);
    e.data_size = img.u32(o + 0x04);
    e.particle_id = img.u32(o + 0x08);
    e.section_offset = img.u32(o + 0x0c);
    e.initial_color = img.color(o + 0x10);
    e.trans_color_1 = img.color(o + 0x20);
    e.trans_color_2 = img.color(o + 0x30);
    e.final_color = img.color(o + 0x40);
    e.color_ratio_1 = img.f32(o + 0x50);
    e.color_ratio_2 = img.f32(o + 0x54);
    e.life_min = img.f32(o + 0x58);
    e.life_var = img.f32(o + 0x5c);
    e.vel_min = img.f32(o + 0x60);
    e.vel_var = img.f32(o + 0x64);
    e.flags = img.u32(o + 0x68);
    e.initial_scale = img.f32(o + 0x6c);
    e.trans_scale = img.f32(o + 0x70);
    e.final_scale = img.f32(o + 0x74);
    e.scale_ratio = img.f32(o + 0x78);
    e.rot_min = img.f32(o + 0x7c);
    e.rot_var = img.f32(o + 0x80);
    e.drag = img.f32(o + 0x84);
    img.floats(o + 0x88, e.scale);
    img.floats(o + 0x98, e.rotation);
    e.tint = img.color(o + 0xa8);
    e.iscale_var = img.f32(o + 0xb8);
    e.tscale_var = img.f32(o + 0xbc);
    e.fscale_var = img.f32(o + 0xc0);
    e.sim_life = img.f32(o + 0xc4);
    e.emitter_life = img.f32(o + 0xc8);
    e.emit_rate = img.f32(o + 0xcc);
    e.gravity = img.f32(o + 0xd0);
    e.plane_w = img.f32(o + 0xd4);
    e.plane_h = img.f32(o + 0xd8);
    e.plane_d = img.f32(o + 0xdc);
    e.cone_radius = img.f32(o + 0xe0);
    e.max_particles = img.f32(o + 0xe4);
    e.volume_type = img.u32(o + 0xe8);
    img.floats(o + 0xec, e.bounds_min);
    img.floats(o + 0xf8, e.bounds_max);
    e.num_burst = img.i32(o + 0x104);
    e.anim_speed = img.f32(o + 0x108);
    e.blend_mode = img.i32(o + 0x10c);
    e.time_delta_mult = img.f32(o + 0x110);
    e.num_point_forces = img.i32(o + 0x114);
    e.forces_offset = img.u32(o + 0x118);
    e.custom_data_size = img.i32(o + 0x11c);
    e.custom_data_offset = img.u32(o + 0x120);
    e.num_assets = img.i32(o + 0x124);
    e.current_asset = img.u32(o + 0x128);
    e.assets_offset = img.u32(o + 0x12c);
    e.num_emission_assets = img.i32(o + 0x130);
    e.emission_assets_offset = img.u32(o + 0x134);
    e.anim_track_size = img.i32(o + 0x138);
    e.anim_track_offset = img.u32(o + 0x13c);
    e.emitter_offset_x = img.f32(o + 0x140);
    e.emitter_offset_y = img.f32(o + 0x144);
    e.emitter_offset_z = img.f32(o + 0x148);
    e.group_offset_w = img.u32(o + 0x14c);
    img.bytes(o + 0x150, e.group_name);
    e.path_flags = img.u32(o + 0x170);
    e.num_path_points = img.i32(o + 0x174);
    e.path_points_offset = img.u32(o + 0x178);
    e.path_curve_offset = img.u32(o + 0x17c);
    e.num_shader_assets = img.i32(o + 0x180);
    e.shader_assets_offset = img.u32(o + 0x184);
    e.path_dist_min = img.f32(o + 0x188);
    e.path_dist_var = img.f32(o + 0x18c);
    e.path_speed = img.f32(o + 0x190);
    e.num_ref_assets = img.i32(o + 0x194);
    e.ref_assets_offset = img.u32(o + 0x198);
    e.delay_min = img.f32(o + 0x19c);
    e.delay_max = img.f32(o + 0x1a0);

    // frkPPropertyPrepare / _frkPAnmPrepare: these offsets are relative to `base`
    // (the file's start, or the key's start).
    e.assets = read_assets(img, e.num_assets, base + uint64_t(e.assets_offset), "assets");
    e.emission_assets = read_assets(img, e.num_emission_assets, base + uint64_t(e.emission_assets_offset),
                                    "emission assets");
    count_check(e.num_point_forces, "point force");
    if (e.num_point_forces) {
        uint64_t f = base + uint64_t(e.forces_offset);
        img.take(f, uint64_t(e.num_point_forces) * kPsbForceSize, "point forces");
        e.forces.resize(e.num_point_forces);
        for (int32_t i = 0; i < e.num_point_forces; ++i) {
            size_t p = f + size_t(i) * kPsbForceSize;
            PsbForce& fo = e.forces[i];
            img.floats(p, fo.position);
            fo.strength = img.f32(p + 0x0c);
            fo.radius = img.f32(p + 0x10);
            fo.type = img.f32(p + 0x14);
            img.floats(p + 0x18, fo.unused);
        }
    }
    e.custom_data = read_chunks(img, e.custom_data_size, base + uint64_t(e.custom_data_offset));
    if (e.anim_track_size < 0) throw PsbError("PSB: negative animation track size");
    if (e.anim_track_size)
        e.anim_track.push_back(read_track(img, base + uint64_t(e.anim_track_offset), e.anim_track_size, depth));
}

} // namespace

std::string PsbAsset::key_string() const {
    return std::string(reinterpret_cast<const char*>(key.data()), strnlen(reinterpret_cast<const char*>(key.data()), key.size()));
}

void PsbAsset::set_key(const std::string& s) {
    if (s.size() >= key.size()) throw PsbError("PSB: asset key '" + s + "' longer than 39 characters");
    key.fill(0);
    std::memcpy(key.data(), s.data(), s.size());
}

std::string PsbAnimTrack::name_string() const {
    return std::string(reinterpret_cast<const char*>(name.data()), strnlen(reinterpret_cast<const char*>(name.data()), name.size()));
}

std::string PsbEmitterInfo::group_name_string() const {
    return std::string(reinterpret_cast<const char*>(group_name.data()),
                       strnlen(reinterpret_cast<const char*>(group_name.data()), group_name.size()));
}

std::optional<PsbChunk::CustomData> PsbChunk::as_custom_data() const {
    if (version != kCustomDataVersion || data.size() != kCustomDataSize) return std::nullopt;
    CustomData c;
    std::memcpy(&c.instance_id, data.data(), 4);
    std::memcpy(&c.value, data.data() + 4, 4);
    std::memcpy(c.name.data(), data.data() + 8, c.name.size());
    std::memcpy(c.matrix.data(), data.data() + 0x130, 64);
    return c;
}

PsbFile psb_parse(std::span<const uint8_t> data) {
    if (data.size() < kPsbInfoSize) throw PsbError("PSB: file smaller than an emitter info (0x1a4 bytes)");
    {
        uint32_t info_size;
        std::memcpy(&info_size, data.data() + 4, 4);
        if (info_size != kPsbInfoSize)
            throw PsbError("PSB: not an emitter file (0x04 holds " + std::to_string(info_size) +
                           ", not the info size 420)");
    }
    Image img(data);
    PsbFile psb;
    read_info(img, 0, false, psb, 0);

    // These three are fixed up for the file's own info only (frkPPropertyPrepare).
    psb.shader_assets = read_assets(img, psb.num_shader_assets, psb.shader_assets_offset, "shader assets");
    psb.ref_assets = read_assets(img, psb.num_ref_assets, psb.ref_assets_offset, "reference assets");
    if (psb.path_flags != 0) {
        uint64_t c = psb.path_curve_offset;
        img.take(c, kPsbCurveHeaderSize, "path curve");
        PsbPathCurve curve;
        int32_t n = img.i32(c);
        count_check(n, "path curve point");
        curve.length = img.f32(c + 4);
        curve.points_offset = img.u32(c + 8);
        curve.segments_offset = img.u32(c + 12);
        img.floats(c + 16, curve.origin);
        img.take(curve.points_offset, uint64_t(n) * 12, "path curve points");
        img.take(curve.segments_offset, uint64_t(n) * 12, "path curve segments");
        curve.points.resize(n);
        curve.segments.resize(n);
        for (int32_t i = 0; i < n; ++i) {
            img.floats(curve.points_offset + 12 * size_t(i), curve.points[i]);
            img.floats(curve.segments_offset + 12 * size_t(i), curve.segments[i]);
        }
        psb.path_curve = std::move(curve);
    }
    // aPathPoints (0x174/0x178) is not checked: the control points are never in the file.

    img.check_covered();

    for (const auto& a : psb.assets) {
        if (a.type == static_cast<int32_t>(PsbAssetType::Texture)) psb.textures.push_back(a.key_string());
        psb.texture_uv_rects.push_back(psb_asset_uv_rect(a));
    }
    if (!psb.ref_assets.empty()) psb.emitter_name = psb.ref_assets[0].key_string();
    return psb;
}

} // namespace lu::assets
