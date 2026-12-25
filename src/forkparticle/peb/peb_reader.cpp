#include "forkparticle/peb/peb_reader.h"

#include "forkparticle/peb/peb_internal.h"
#include "forkparticle/psb/psb_internal.h"

#include <cstring>
#include <type_traits>

namespace lu::assets {

namespace {

// Reads records one after the other.
class Cursor {
public:
    explicit Cursor(std::span<const uint8_t> d) : d_(d) {}

    std::span<const uint8_t> take(size_t n, const char* what) {
        if (n > d_.size() - pos_)
            throw PebError(std::string("PEB: ") + what + " runs past the end of the file");
        auto out = d_.subspan(pos_, n);
        pos_ += n;
        return out;
    }
    uint32_t u32(const char* what) { uint32_t v; std::memcpy(&v, take(4, what).data(), 4); return v; }
    int32_t count(const char* what) {
        const auto v = static_cast<int32_t>(u32(what));
        if (v < 0) throw PebError(std::string("PEB: negative ") + what + " count");
        return v;
    }
    template <class T, size_t N>
    void read(std::array<T, N>& out, const char* what) { std::memcpy(out.data(), take(sizeof(out), what).data(), sizeof(out)); }
    size_t left() const { return d_.size() - pos_; }
    std::span<const uint8_t> rest() { return d_.subspan(pos_); }

private:
    std::span<const uint8_t> d_;
    size_t pos_ = 0;
};

// Fills fixed fields one after the other.
struct FieldReader {
    Cursor& c;
    const char* what;

    template <class... T>
    void operator()(T&... fields) {
        static_assert((std::is_trivially_copyable_v<T> && ...));
        (std::memcpy(&fields, c.take(sizeof(T), what).data(), sizeof(T)), ...);
    }
};

template <size_t N>
std::string text(const std::array<uint8_t, N>& a) {
    const char* p = reinterpret_cast<const char*>(a.data());
    return {p, strnlen(p, N)};
}

std::vector<PsbAsset> assets(Cursor& c, bool wide, const char* what) {
    const int32_t n = c.count(what);
    if (n > 0x10000) throw PebError(std::string("PEB: impossible ") + what + " count");
    psb_detail::Image size({}, wide);
    psb_detail::Image img(c.take(size_t(n) * size.asset_size(), what), wide);
    return psb_detail::read_assets(img, n, 0, what);
}

PebEmitter emitter(Cursor& c, bool wide) {
    PebEmitter e;
    const size_t settings = c.count("editor settings");
    if (settings != (wide ? peb_detail::kSettingsSize114 : peb_detail::kSettingsSize)) throw PebError("PEB: unknown size of the editor settings");
    FieldReader settings_io{c, "editor settings"};
    peb_detail::settings_fields(settings_io, e.editor_settings);
    if (wide) {
        auto rest = c.take(settings - peb_detail::kSettingsCommon, "editor settings");
        e.editor_settings.v114_raw.assign(rest.begin(), rest.end());
    } else {
        settings_io(e.editor_settings.on_canvas);
    }

    // The info says how long it is: 0x19c before emitter version 112, which added the delay.
    auto head = c.take(8, "emitter info");
    uint32_t size;
    std::memcpy(&size, head.data() + 4, 4);
    if (std::memcmp(head.data(), "PSB", 3) != 0 || (wide ? size != 0x200 : size != 0x19c && size != kPsbInfoSize))
        throw PebError("PEB: no emitter info where one should be");
    std::vector<uint8_t> info(head.begin(), head.end());
    auto raw = c.take(size - 8, "emitter info");
    info.insert(info.end(), raw.begin(), raw.end());
    info.resize(std::max<size_t>(size, kPsbInfoSize));
    psb_detail::read_info_fields(psb_detail::Image(info, wide), 0, e.psb);

    if (e.psb.custom_data_size > 0) {
        psb_detail::Image img(c.take(e.psb.custom_data_size, "custom data"));
        e.psb.custom_data = psb_detail::read_chunks(img, e.psb.custom_data_size, 0);
    }
    if (e.psb.path_flags) {
        if (e.psb.num_path_points < 0 || e.psb.num_path_points > 0x10000) throw PebError("PEB: impossible path point count");
        e.path_points.resize(e.psb.num_path_points);
        for (auto& p : e.path_points) c.read(p, "path points");
        if (e.psb.path_flags == 1) {
            e.path_point_objects.resize(e.path_points.size());
            for (auto& o : e.path_point_objects) o = c.u32("path point objects");
        }
        c.read(e.path_origin, "path origin");
    }
    if (wide) {
        const char* p = reinterpret_cast<const char*>(c.take(0x100, "emitter name").data());
        std::memcpy(e.name_raw.data(), p, strnlen(p, e.name_raw.size() - 1));
    } else {
        c.read(e.name_raw, "emitter name");
    }
    c.read(e.transform, "emitter transform");
    if (const int32_t n = c.count("animation size")) {
        psb_detail::Image img(c.take(n, "animation"), wide);
        e.psb.anim_track.push_back(psb_detail::read_track(img, 0, n, 0));
        if (!wide) img.check_covered();  // version 114 leaves aligned gaps
    }
    const int32_t forces = c.count("force");
    if (forces > 0x10000) throw PebError("PEB: impossible force count");
    psb_detail::Image img(c.take(size_t(forces) * kPsbForceSize, "forces"));
    e.psb.forces = psb_detail::read_forces(img, forces, 0);
    e.psb.assets = assets(c, wide, "asset");
    e.psb.emission_assets = assets(c, wide, "emission asset");
    const uint32_t emitter_version = head[3];
    if (emitter_version >= 0x6e) e.psb.shader_assets = assets(c, wide, "shader asset");
    if (emitter_version >= 0x6f) e.psb.ref_assets = assets(c, wide, "reference asset");
    if (forces) {
        FieldReader io{c, "force slots"};
        for (auto& s : e.force_slots) {
            io(s.name_raw);
            if (s.used()) peb_detail::slot_fields(io, s);
        }
    }
    c.read(e.parent_raw, "parent name");
    psb_detail::fill_views(e.psb);
    return e;
}

// Room for n records of `size` bytes, checked before they are allocated.
template <class T>
void make_room(const Cursor& c, std::vector<T>& v, size_t n, size_t size, const char* what) {
    if (n > c.left() / size) throw PebError(std::string("PEB: impossible ") + what + " count");
    v.resize(n);
}

PebScene scene(Cursor& c) {
    PebScene s;
    FieldReader io{c, "scene"};
    peb_detail::camera_fields(io, s.camera);
    int32_t objects;
    io(objects);
    if (objects > 0) {
        make_room(c, s.objects, objects, peb_detail::kSceneObjectSize, "scene object");
        for (auto& o : s.objects) peb_detail::object_fields(io, o);
    } else {
        s.empty_object_count = objects;
    }
    uint32_t lights;
    io(lights, s.lighting, s.ambient_light);
    make_room(c, s.lights, lights, peb_detail::kLightSize, "light");
    for (auto& l : s.lights) peb_detail::light_fields(io, l);
    peb_detail::scene_tail_fields(io, s);
    return s;
}

} // namespace

std::string PebEditorSettings::texture() const { return text(texture_raw); }

bool PebForceSlot::used() const { return std::memcmp(name_raw.data(), ";;", 3) != 0; }
std::string PebForceSlot::name() const { return used() ? text(name_raw) : std::string(); }

std::string PebSceneObject::type() const { return text(type_raw); }
std::string PebSceneObject::name() const { return text(name_raw); }

std::string PebScene::background() const { return text(background_raw); }

std::string PebEmitter::name() const { return text(name_raw); }

std::string PebEmitter::parent() const {
    const std::string p = text(parent_raw);
    return p == "NULL" ? std::string() : p;
}

bool PebEmitter::hidden() const { return editor_settings.hidden != 0; }

PebFile peb_parse(std::span<const uint8_t> data) {
    Cursor c(data);
    PebFile f;
    c.read(f.header, "header");
    if (std::memcmp(f.header.data(), "PEB", 4) != 0) throw PebError("PEB: not a Particle Studio project");
    std::memcpy(&f.version, f.header.data() + 4, 4);
    if (f.version != 110 && f.version != 114)
        throw PebError("PEB: version " + std::to_string(f.version) + " (only 110 and 114 are known)");
    const int32_t n = c.count("emitter");
    for (int32_t i = 0; i < n; ++i) f.emitters.push_back(emitter(c, f.version == 114));
    if (f.version == 114) {
        auto rest = c.rest();
        f.v114_scene.assign(rest.begin(), rest.end());
    } else {
        f.scene = scene(c);
        auto rest = c.rest();
        f.trailing.assign(rest.begin(), rest.end());
    }
    return f;
}

} // namespace lu::assets
