#include "forkparticle/peb/peb_writer.h"

#include "forkparticle/peb/peb_internal.h"
#include "forkparticle/psb/psb_internal.h"
#include "forkparticle/psb/psb_writer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <type_traits>

namespace lu::assets {

namespace {

struct Writer {
    psb_detail::Out out;

    void bytes(const void* p, size_t n) { if (n) out.put(out.buf.size(), p, n); }
    void u32(size_t v) { out.u32(out.buf.size(), static_cast<uint32_t>(v)); }
    void assets(const std::vector<PsbAsset>& v) {
        u32(v.size());
        psb_detail::write_assets(out, out.buf.size(), v);
    }

    // Fixed fields one after the other.
    template <class... T>
    void operator()(const T&... fields) {
        static_assert((std::is_trivially_copyable_v<T> && ...));
        (bytes(&fields, sizeof(T)), ...);
    }
};

void emitter(Writer& w, const PebEmitter& e) {
    const PsbFile& p = e.psb;
    if (p.data_size != kPsbInfoSize && p.data_size != 0x19c) throw PebError("PEB write: unknown emitter info size");
    w.u32(peb_detail::kSettingsSize);
    peb_detail::settings_fields(w, e.editor_settings);
    w(e.editor_settings.on_canvas);
    const size_t info = w.out.buf.size();
    psb_detail::write_info_fields(w.out, info, p);
    w.out.buf.resize(info + p.data_size);

    const size_t custom = w.out.buf.size();
    psb_detail::write_chunks(w.out, custom, p.custom_data);
    if (w.out.buf.size() - custom != static_cast<size_t>(std::max(p.custom_data_size, 0)))
        throw PebError("PEB write: custom data does not match its size (call peb_relayout)");
    if (p.path_flags) {
        if (e.path_points.size() != static_cast<size_t>(p.num_path_points) ||
            e.path_point_objects.size() != (p.path_flags == 1 ? e.path_points.size() : 0))
            throw PebError("PEB write: path points do not match their count");
        for (const auto& q : e.path_points) w.bytes(q.data(), 12);
        for (uint32_t o : e.path_point_objects) w.u32(o);
        w.bytes(e.path_origin.data(), 12);
    }
    w.bytes(e.name_raw.data(), e.name_raw.size());
    w.bytes(e.transform.data(), 64);
    if (p.anim_track.empty()) {
        w.u32(0);
    } else {
        psb_detail::Out track;
        psb_detail::write_track(track, 0, p.anim_track[0], 0);
        w.u32(track.buf.size());
        w.bytes(track.buf.data(), track.buf.size());
    }
    w.u32(p.forces.size());
    psb_detail::write_forces(w.out, w.out.buf.size(), p.forces);
    w.assets(p.assets);
    w.assets(p.emission_assets);
    const uint32_t emitter_version = p.header_size >> 24;  // "PSB" and the version
    if (emitter_version >= 0x6e) w.assets(p.shader_assets);
    if (emitter_version >= 0x6f) w.assets(p.ref_assets);
    const bool used = std::any_of(e.force_slots.begin(), e.force_slots.end(), [](auto& s) { return s.used(); });
    if (used && p.forces.empty()) throw PebError("PEB write: a used force slot, but no force");
    if (!p.forces.empty()) {
        for (const auto& s : e.force_slots) {
            w(s.name_raw);
            if (s.used()) peb_detail::slot_fields(w, s);
        }
    }
    w.bytes(e.parent_raw.data(), e.parent_raw.size());
}

void scene(Writer& w, const PebScene& s) {
    peb_detail::camera_fields(w, s.camera);
    w(s.objects.empty() ? s.empty_object_count : static_cast<int32_t>(s.objects.size()));
    for (const auto& o : s.objects) peb_detail::object_fields(w, o);
    w.u32(s.lights.size());
    w(s.lighting, s.ambient_light);
    for (const auto& l : s.lights) peb_detail::light_fields(w, l);
    peb_detail::scene_tail_fields(w, s);
}

// The linear curve the exporter makes of the control points: a CONE path's are Bezier
// control points, sampled about every 0.2 units; a LINE path's are the curve itself.
PsbPathCurve curve(const PebEmitter& e) {
    using V = std::array<float, 3>;
    auto distance = [](const V& a, const V& b) {
        return std::hypot(double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]);
    };
    PsbPathCurve c;
    c.points = e.path_points;
    if (e.psb.path_flags & 1) {
        double length = 0;
        for (size_t i = 1; i < e.path_points.size(); ++i) length += distance(e.path_points[i - 1], e.path_points[i]);
        const int steps = std::clamp(static_cast<int>(std::lround(5 * length)), 10, 1000);
        c.points.clear();
        for (int k = 0; k < steps; ++k) {
            const double t = double(k) / steps;
            // de Casteljau: halve the polygon towards t until one point is left
            std::vector<std::array<double, 3>> p;
            for (const auto& q : e.path_points) p.push_back({q[0], q[1], q[2]});
            for (size_t n = p.size(); n > 1; --n)
                for (size_t i = 0; i + 1 < n; ++i)
                    for (int a = 0; a < 3; ++a) p[i][a] += (p[i + 1][a] - p[i][a]) * t;
            if (!p.empty()) c.points.push_back({float(p[0][0]), float(p[0][1]), float(p[0][2])});
        }
    }
    c.origin = e.path_origin;
    for (size_t i = 0; i < c.points.size(); ++i) {
        V s{};
        if (i) for (int a = 0; a < 3; ++a) s[a] = c.points[i][a] - c.points[i - 1][a];
        c.segments.push_back(s);
        if (i) c.length += static_cast<float>(distance(c.points[i - 1], c.points[i]));
    }
    return c;
}

} // namespace

std::vector<uint8_t> peb_write(const PebFile& f) {
    if (f.version != 110) throw PebError("PEB write: only version 110 projects can be written");
    Writer w;
    w.bytes(f.header.data(), f.header.size());
    w.u32(f.emitters.size());
    for (const auto& e : f.emitters) emitter(w, e);
    scene(w, f.scene);
    w.bytes(f.trailing.data(), f.trailing.size());
    return std::move(w.out.buf);
}

void peb_relayout(PebEmitter& e) {
    PsbFile& p = e.psb;
    p.num_assets = static_cast<int32_t>(p.assets.size());
    p.num_emission_assets = static_cast<int32_t>(p.emission_assets.size());
    p.num_point_forces = static_cast<int32_t>(p.forces.size());
    p.num_shader_assets = static_cast<int32_t>(p.shader_assets.size());
    p.num_ref_assets = static_cast<int32_t>(p.ref_assets.size());
    size_t custom = 0;
    for (const auto& c : p.custom_data) custom += kPsbChunkHeaderSize + c.data.size();
    p.custom_data_size = static_cast<int32_t>(custom);
    p.anim_track_size = 0;
    if (!p.anim_track.empty()) {
        psb_detail::layout_track(p.anim_track[0]);
        p.anim_track_size = static_cast<int32_t>(psb_detail::track_size(p.anim_track[0]));
    }
}

PsbFile peb_to_psb(const PebEmitter& e) {
    PsbFile p = e.psb;
    auto export_head = [](PsbEmitterInfo& i) {
        i.header_size = 80;
        i.data_size = kPsbInfoSize;
        i.section_offset = kPsbFormatVersion;
    };
    export_head(p);
    if (p.path_flags) p.path_curve = curve(e);
    psb_relayout(p);
    psb_detail::fill_views(p);
    return p;
}

EffectFile peb_to_effect(const PebFile& f) {
    EffectFile out;
    out.line_ending = "\r\n";
    for (const auto& e : f.emitters) {
        EffectEmitter ee;
        ee.name = e.name();
        for (char c : ee.name)
            if (!std::isspace(static_cast<unsigned char>(c))) ee.key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::copy(e.transform.begin(), e.transform.end(), ee.transform);
        out.emitters.push_back(std::move(ee));
    }
    return out;
}

} // namespace lu::assets
