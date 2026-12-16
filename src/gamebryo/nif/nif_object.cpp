#include "gamebryo/nif/nif_object.h"
#include "gamebryo/nif/nif_types.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>

namespace lu::assets {

const NifValue* NifObject::find(std::string_view name) const {
    for (const NifField& f : fields) {
        if (f.name == name) return &f.value;
    }
    return nullptr;
}

namespace {

constexpr uint32_t V20_2_0_8 = 0x14020008;
constexpr uint32_t V20_3_0_9 = 0x14030009;

// ----------------------------------------------------------------------------
// Two archives with one interface, so each block layout is written once and used
// for both directions. Every call names a field; the decoder appends it to the tree
// and returns the value read, the encoder takes the next field from the tree (its
// name must match), writes it and returns its value. Layouts use the returned values
// for counts and conditions, so the encoder checks that the tree is consistent.
// ----------------------------------------------------------------------------

class Decoder {
public:
    Decoder(std::span<const uint8_t> d, uint32_t version, NifValue::Fields& root)
        : m_d(d), m_version(version) { m_stack.push_back(&root); }

    uint32_t version() const { return m_version; }
    size_t pos() const { return m_pos; }
    size_t size() const { return m_d.size(); }

    int64_t u8(const char* n) { return put_int(n, read<uint8_t>()); }
    int64_t u16(const char* n) { return put_int(n, read<uint16_t>()); }
    int64_t u32(const char* n) { return put_int(n, read<uint32_t>()); }
    int64_t i32(const char* n) { return put_int(n, read<int32_t>()); }
    float f32(const char* n) {
        float f = read<float>();
        top().push_back({n, NifValue{f}});
        return f;
    }

    void floats(const char* n, size_t count) {
        need(count, 4);
        NifValue::Floats v(count);
        std::memcpy(v.data(), m_d.data() + m_pos, count * 4);
        m_pos += count * 4;
        top().push_back({n, NifValue{std::move(v)}});
    }
    void bytes(const char* n, size_t count) {
        need(count, 1);
        NifValue::Bytes v(m_d.begin() + m_pos, m_d.begin() + m_pos + count);
        m_pos += count;
        top().push_back({n, NifValue{std::move(v)}});
    }
    void ints16(const char* n, size_t count) { ints<uint16_t>(n, count); }
    void ints32(const char* n, size_t count) { ints<int32_t>(n, count); }

    template <class F> void group(const char* n, F&& f) {
        top().push_back({n, NifValue{NifValue::Fields{}}});
        m_stack.push_back(&std::get<NifValue::Fields>(top().back().value.v));
        f();
        m_stack.pop_back();
    }
    template <class F> void list(const char* n, size_t count, F&& f) {
        need(count, 1); // every item is at least one byte
        top().push_back({n, NifValue{NifValue::List(count)}});
        auto& items = std::get<NifValue::List>(top().back().value.v);
        for (size_t i = 0; i < count; ++i) {
            items[i].v = NifValue::Fields{};
            m_stack.push_back(&std::get<NifValue::Fields>(items[i].v));
            f(i);
            m_stack.pop_back();
        }
    }

    // Value of an Ints field written earlier in the current structure.
    const NifValue::Ints& ints_of(const char* n) const {
        for (const NifField& f : *m_stack.back()) {
            if (f.name == n) return std::get<NifValue::Ints>(f.value.v);
        }
        throw NifError(std::string("NIF object: no field ") + n);
    }

private:
    NifValue::Fields& top() { return *m_stack.back(); }
    int64_t put_int(const char* n, int64_t v) {
        top().push_back({n, NifValue{v}});
        return v;
    }
    void need(size_t count, size_t width) {
        if (count > (m_d.size() - m_pos) / width) {
            throw NifError("NIF object: field runs past the end of the block (" +
                           std::to_string(count) + " x " + std::to_string(width) +
                           " bytes at offset " + std::to_string(m_pos) + " of " +
                           std::to_string(m_d.size()) + ")");
        }
    }
    template <class T> T read() {
        need(1, sizeof(T));
        T v;
        std::memcpy(&v, m_d.data() + m_pos, sizeof(T));
        m_pos += sizeof(T);
        return v;
    }
    template <class T> void ints(const char* n, size_t count) {
        need(count, sizeof(T));
        NifValue::Ints v(count);
        for (size_t i = 0; i < count; ++i) {
            T x;
            std::memcpy(&x, m_d.data() + m_pos + i * sizeof(T), sizeof(T));
            v[i] = x;
        }
        m_pos += count * sizeof(T);
        top().push_back({n, NifValue{std::move(v)}});
    }

    std::span<const uint8_t> m_d;
    size_t m_pos = 0;
    uint32_t m_version;
    std::vector<NifValue::Fields*> m_stack;
};

class Encoder {
public:
    Encoder(const NifValue::Fields& root, uint32_t version) : m_version(version) {
        m_stack.push_back({&root, 0});
    }

    uint32_t version() const { return m_version; }
    std::vector<uint8_t>& out() { return m_out; }
    void finish() { check_done(); }

    int64_t u8(const char* n) { return put<uint8_t>(n); }
    int64_t u16(const char* n) { return put<uint16_t>(n); }
    int64_t u32(const char* n) { return put<uint32_t>(n); }
    int64_t i32(const char* n) { return put<int32_t>(n); }
    float f32(const char* n) {
        const NifValue& v = next(n);
        if (!std::holds_alternative<float>(v.v)) bad(n, "a float");
        write(std::get<float>(v.v));
        return std::get<float>(v.v);
    }

    void floats(const char* n, size_t count) {
        const NifValue& v = next(n);
        if (!std::holds_alternative<NifValue::Floats>(v.v)) bad(n, "a float array");
        const auto& f = std::get<NifValue::Floats>(v.v);
        if (f.size() != count) bad_count(n, f.size(), count);
        for (float x : f) write(x);
    }
    void bytes(const char* n, size_t count) {
        const NifValue& v = next(n);
        if (!std::holds_alternative<NifValue::Bytes>(v.v)) bad(n, "a byte array");
        const auto& b = std::get<NifValue::Bytes>(v.v);
        if (b.size() != count) bad_count(n, b.size(), count);
        m_out.insert(m_out.end(), b.begin(), b.end());
    }
    void ints16(const char* n, size_t count) { ints<uint16_t>(n, count); }
    void ints32(const char* n, size_t count) { ints<int32_t>(n, count); }

    template <class F> void group(const char* n, F&& f) {
        const NifValue& v = next(n);
        if (!std::holds_alternative<NifValue::Fields>(v.v)) bad(n, "a structure");
        m_stack.push_back({&std::get<NifValue::Fields>(v.v), 0});
        f();
        check_done();
        m_stack.pop_back();
    }
    template <class F> void list(const char* n, size_t count, F&& f) {
        const NifValue& v = next(n);
        if (!std::holds_alternative<NifValue::List>(v.v)) bad(n, "a list");
        const auto& items = std::get<NifValue::List>(v.v);
        if (items.size() != count) bad_count(n, items.size(), count);
        for (size_t i = 0; i < count; ++i) {
            if (!std::holds_alternative<NifValue::Fields>(items[i].v)) bad(n, "a list of structures");
            m_stack.push_back({&std::get<NifValue::Fields>(items[i].v), 0});
            f(i);
            check_done();
            m_stack.pop_back();
        }
    }

    const NifValue::Ints& ints_of(const char* n) const {
        for (const NifField& f : *m_stack.back().fields) {
            if (f.name == n && std::holds_alternative<NifValue::Ints>(f.value.v)) {
                return std::get<NifValue::Ints>(f.value.v);
            }
        }
        throw NifError(std::string("NIF object: no field ") + n);
    }

private:
    struct Cursor {
        const NifValue::Fields* fields;
        size_t index;
    };

    const NifValue& next(const char* n) {
        Cursor& c = m_stack.back();
        if (c.index >= c.fields->size()) {
            throw NifError(std::string("NIF object: missing field ") + n);
        }
        const NifField& f = (*c.fields)[c.index++];
        if (f.name != n) {
            throw NifError("NIF object: expected field " + std::string(n) + ", found " + f.name);
        }
        return f.value;
    }
    void check_done() {
        const Cursor& c = m_stack.back();
        if (c.index != c.fields->size()) {
            throw NifError("NIF object: unexpected field " + (*c.fields)[c.index].name);
        }
    }
    [[noreturn]] static void bad(const char* n, const char* what) {
        throw NifError(std::string("NIF object: field ") + n + " must be " + what);
    }
    [[noreturn]] static void bad_count(const char* n, size_t have, size_t want) {
        throw NifError(std::string("NIF object: field ") + n + " has " + std::to_string(have) +
                       " items, its count says " + std::to_string(want));
    }
    template <class T> void write(T v) {
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        m_out.insert(m_out.end(), p, p + sizeof(T));
    }
    template <class T> int64_t put(const char* n) {
        const NifValue& v = next(n);
        if (!std::holds_alternative<int64_t>(v.v)) bad(n, "an integer");
        int64_t x = std::get<int64_t>(v.v);
        write(static_cast<T>(x));
        return x;
    }
    template <class T> void ints(const char* n, size_t count) {
        const NifValue& v = next(n);
        if (!std::holds_alternative<NifValue::Ints>(v.v)) bad(n, "an integer array");
        const auto& a = std::get<NifValue::Ints>(v.v);
        if (a.size() != count) bad_count(n, a.size(), count);
        for (int64_t x : a) write(static_cast<T>(x));
    }

    uint32_t m_version;
    std::vector<uint8_t> m_out;
    std::vector<Cursor> m_stack;
};

// ----------------------------------------------------------------------------
// Basic field kinds. At 20.1.0.3 and later a bool is one byte, a string is an
// index into the header string table (-1 = none), and Ref/Ptr are block indices.
// ----------------------------------------------------------------------------

template <class A> int64_t boolean(A& a, const char* n) { return a.u8(n); }
template <class A> int64_t str(A& a, const char* n) { return a.i32(n); }
template <class A> int64_t ref(A& a, const char* n) { return a.i32(n); }
template <class A> void vec3(A& a, const char* n) { a.floats(n, 3); }
template <class A> void mat33(A& a, const char* n) { a.floats(n, 9); }
template <class A> void color3(A& a, const char* n) { a.floats(n, 3); }
template <class A> void color4(A& a, const char* n) { a.floats(n, 4); }
template <class A> void texcoord(A& a, const char* n) { a.floats(n, 2); }

template <class A> void ref_list(A& a, const char* count, const char* items) {
    a.ints32(items, static_cast<size_t>(a.u32(count)));
}

template <class A> void bound(A& a, const char* n) {
    a.group(n, [&] {
        vec3(a, "Center");
        a.f32("Radius");
    });
}

template <class A> void transform(A& a, const char* n) { // NiTransform
    a.group(n, [&] {
        mat33(a, "Rotation");
        vec3(a, "Translation");
        a.f32("Scale");
    });
}

// ---- NiObjectNET / NiAVObject / NiNode family ----

template <class A> void object_net(A& a) {
    str(a, "Name");
    ref_list(a, "Num Extra Data List", "Extra Data List");
    ref(a, "Controller");
}

template <class A> void av_object(A& a) {
    object_net(a);
    a.u16("Flags");
    vec3(a, "Translation");
    mat33(a, "Rotation");
    a.f32("Scale");
    ref_list(a, "Num Properties", "Properties");
    ref(a, "Collision Object");
}

template <class A> void ni_node(A& a) {
    av_object(a);
    ref_list(a, "Num Children", "Children");
    ref_list(a, "Num Effects", "Effects");
}

template <class A> void ni_billboard_node(A& a) {
    ni_node(a);
    a.u16("Billboard Mode");
}

template <class A> void ni_switch_node(A& a) {
    ni_node(a);
    a.u16("Switch Node Flags");
    a.u32("Index");
}

template <class A> void ni_lod_node(A& a) {
    ni_switch_node(a);
    ref(a, "LOD Level Data");
}

template <class A> void ni_sort_adjust_node(A& a) {
    ni_node(a);
    a.u32("Sorting Mode"); // the Accumulator ref that followed was dropped after 20.0.0.3
}

template <class A> void dynamic_effect(A& a) {
    av_object(a);
    boolean(a, "Switch State");
    ref_list(a, "Num Affected Nodes", "Affected Nodes");
}

template <class A> void ni_light(A& a) {
    dynamic_effect(a);
    a.f32("Dimmer");
    color3(a, "Ambient Color");
    color3(a, "Diffuse Color");
    color3(a, "Specular Color");
}

template <class A> void ni_point_light(A& a) {
    ni_light(a);
    a.f32("Constant Attenuation");
    a.f32("Linear Attenuation");
    a.f32("Quadratic Attenuation");
}

template <class A> void ni_spot_light(A& a) {
    ni_point_light(a);
    a.f32("Outer Spot Angle");
    a.f32("Inner Spot Angle");
    a.f32("Exponent");
}

template <class A> void ni_texture_effect(A& a) {
    dynamic_effect(a);
    mat33(a, "Model Projection Matrix");
    vec3(a, "Model Projection Translation");
    a.u32("Texture Filtering");
    a.u32("Texture Clamping");
    a.u32("Texture Type");
    a.u32("Coordinate Generation Type");
    ref(a, "Source Texture");
    a.u8("Enable Plane");
    a.group("Plane", [&] {
        vec3(a, "Normal");
        a.f32("Constant");
    });
}

template <class A> void ni_camera(A& a) {
    av_object(a);
    a.u16("Camera Flags");
    a.f32("Frustum Left");
    a.f32("Frustum Right");
    a.f32("Frustum Top");
    a.f32("Frustum Bottom");
    a.f32("Frustum Near");
    a.f32("Frustum Far");
    boolean(a, "Use Orthographic Projection");
    a.f32("Viewport Left");
    a.f32("Viewport Right");
    a.f32("Viewport Top");
    a.f32("Viewport Bottom");
    a.f32("LOD Adjust");
    ref(a, "Scene");
    a.u32("Num Screen Polygons");
    a.u32("Num Screen Textures");
}

template <class A> void ni_geometry(A& a) {
    av_object(a);
    ref(a, "Data");
    ref(a, "Skin Instance");
    a.group("Material Data", [&] {
        size_t n = static_cast<size_t>(a.u32("Num Materials"));
        a.ints32("Material Name", n);       // string-table indices
        a.ints32("Material Extra Data", n);
        a.i32("Active Material");
        boolean(a, "Material Needs Update");
    });
}

template <class A> void ni_particle_system(A& a) {
    ni_geometry(a);
    boolean(a, "World Space");
    ref_list(a, "Num Modifiers", "Modifiers");
}

// ---- Properties ----

template <class A> void flags_property(A& a) {
    object_net(a);
    a.u16("Flags");
}

template <class A> void ni_alpha_property(A& a) {
    flags_property(a);
    a.u8("Threshold");
}

template <class A> void ni_stencil_property(A& a) {
    flags_property(a);
    a.u32("Stencil Ref");
    a.u32("Stencil Mask");
}

template <class A> void ni_material_property(A& a) {
    object_net(a); // no Flags field after 10.0.1.2
    color3(a, "Ambient Color");
    color3(a, "Diffuse Color");
    color3(a, "Specular Color");
    color3(a, "Emissive Color");
    a.f32("Glossiness");
    a.f32("Alpha");
}

template <class A> void tex_desc(A& a, const char* n) {
    a.group(n, [&] {
        ref(a, "Source");
        a.u16("Flags");
        if (boolean(a, "Has Texture Transform")) {
            texcoord(a, "Translation");
            texcoord(a, "Scale");
            a.f32("Rotation");
            a.u32("Transform Method");
            texcoord(a, "Center");
        }
    });
}

template <class A> void ni_texturing_property(A& a) {
    flags_property(a);
    int64_t count = a.u32("Texture Count");
    if (boolean(a, "Has Base Texture")) tex_desc(a, "Base Texture");
    if (boolean(a, "Has Dark Texture")) tex_desc(a, "Dark Texture");
    if (boolean(a, "Has Detail Texture")) tex_desc(a, "Detail Texture");
    if (boolean(a, "Has Gloss Texture")) tex_desc(a, "Gloss Texture");
    if (boolean(a, "Has Glow Texture")) tex_desc(a, "Glow Texture");
    if (count > 5 && boolean(a, "Has Bump Map Texture")) {
        tex_desc(a, "Bump Map Texture");
        a.f32("Bump Map Luma Scale");
        a.f32("Bump Map Luma Offset");
        a.floats("Bump Map Matrix", 4);
    }
    if (count > 6 && boolean(a, "Has Normal Texture")) tex_desc(a, "Normal Texture");
    if (count > 7 && boolean(a, "Has Parallax Texture")) {
        tex_desc(a, "Parallax Texture");
        a.f32("Parallax Offset");
    }
    if (count > 8 && boolean(a, "Has Decal 0 Texture")) tex_desc(a, "Decal 0 Texture");
    if (count > 9 && boolean(a, "Has Decal 1 Texture")) tex_desc(a, "Decal 1 Texture");
    if (count > 10 && boolean(a, "Has Decal 2 Texture")) tex_desc(a, "Decal 2 Texture");
    if (count > 11 && boolean(a, "Has Decal 3 Texture")) tex_desc(a, "Decal 3 Texture");
    size_t shaders = static_cast<size_t>(a.u32("Num Shader Textures"));
    a.list("Shader Textures", shaders, [&](size_t) {
        if (boolean(a, "Has Map")) {
            tex_desc(a, "Map");
            a.u32("Map ID");
        }
    });
}

// ---- Textures ----

template <class A> void ni_source_texture(A& a) { // also NiSourceCubeMap
    object_net(a);
    a.u8("Use External");
    str(a, "File Name"); // external path, or the original file name of embedded data
    ref(a, "Pixel Data");
    a.group("Format Prefs", [&] {
        a.u32("Pixel Layout");
        a.u32("Use Mipmaps");
        a.u32("Alpha Format");
    });
    a.u8("Is Static");
    boolean(a, "Direct Render");
    boolean(a, "Persist Render Data");
}

template <class A> void pixel_format(A& a) {
    a.u32("Pixel Format");
    a.u8("Bits Per Pixel");
    a.u32("Renderer Hint");
    a.u32("Extra Data");
    a.u8("Flags");
    a.u32("Tiling");
    if (a.version() >= 0x14030004) boolean(a, "sRGB Space");
    a.list("Channels", 4, [&](size_t) {
        a.u32("Type");
        a.u32("Convention");
        a.u8("Bits Per Channel");
        boolean(a, "Is Signed");
    });
}

template <class A> void pixel_data_common(A& a, bool persistent) {
    pixel_format(a);
    ref(a, "Palette");
    size_t mips = static_cast<size_t>(a.u32("Num Mipmaps"));
    a.u32("Bytes Per Pixel");
    a.list("Mipmaps", mips, [&](size_t) {
        a.u32("Width");
        a.u32("Height");
        a.u32("Offset");
    });
    uint64_t pixels = static_cast<uint64_t>(a.u32("Num Pixels"));
    if (persistent) a.u32("Pad Num Pixels");
    uint64_t faces = static_cast<uint64_t>(a.u32("Num Faces"));
    if (persistent) a.u32("Platform");
    a.bytes("Pixel Data", static_cast<size_t>(pixels * faces));
}

template <class A> void ni_pixel_data(A& a) { pixel_data_common(a, false); }
template <class A> void ni_persistent_src_texture_renderer_data(A& a) { pixel_data_common(a, true); }

// ---- Geometry data ----

template <class A> int64_t geometry_data(A& a) {
    a.i32("Group ID");
    size_t nv = static_cast<size_t>(a.u16("Num Vertices"));
    a.u8("Keep Flags");
    a.u8("Compress Flags");
    if (boolean(a, "Has Vertices")) a.floats("Vertices", nv * 3);
    int64_t flags = a.u16("Data Flags");
    if (boolean(a, "Has Normals")) {
        a.floats("Normals", nv * 3);
        if (flags & 0x1000) {
            a.floats("Tangents", nv * 3);
            a.floats("Bitangents", nv * 3);
        }
    }
    bound(a, "Bounding Sphere");
    if (boolean(a, "Has Vertex Colors")) a.floats("Vertex Colors", nv * 4);
    a.floats("UV Sets", static_cast<size_t>(flags & 63) * nv * 2); // set-major
    a.u16("Consistency Flags");
    ref(a, "Additional Data");
    return static_cast<int64_t>(nv);
}

template <class A> void ni_tri_shape_data(A& a) {
    geometry_data(a);
    size_t nt = static_cast<size_t>(a.u16("Num Triangles"));
    a.u32("Num Triangle Points");
    if (boolean(a, "Has Triangles")) a.ints16("Triangles", nt * 3);
    size_t groups = static_cast<size_t>(a.u16("Num Match Groups"));
    a.list("Match Groups", groups, [&](size_t) {
        a.ints16("Vertex Indices", static_cast<size_t>(a.u16("Num Vertices")));
    });
}

template <class A> size_t sum_of(A& a, const char* lengths) {
    size_t total = 0;
    for (int64_t l : a.ints_of(lengths)) total += static_cast<size_t>(l);
    return total;
}

template <class A> void ni_tri_strips_data(A& a) {
    geometry_data(a);
    a.u16("Num Triangles");
    a.ints16("Strip Lengths", static_cast<size_t>(a.u16("Num Strips")));
    // Points: one row per strip, Strip Lengths[i] indices each, stored back to back.
    if (boolean(a, "Has Points")) a.ints16("Points", sum_of(a, "Strip Lengths"));
}

template <class A> void ni_psys_data(A& a) {
    size_t nv = static_cast<size_t>(geometry_data(a));
    // NiParticlesData
    if (boolean(a, "Has Radii")) a.floats("Radii", nv);
    a.u16("Num Active");
    if (boolean(a, "Has Sizes")) a.floats("Sizes", nv);
    if (boolean(a, "Has Rotations")) a.floats("Rotations", nv * 4);
    if (boolean(a, "Has Rotation Angles")) a.floats("Rotation Angles", nv);
    if (boolean(a, "Has Rotation Axes")) a.floats("Rotation Axes", nv * 3);
    // NiPSysData
    a.list("Particle Info", nv, [&](size_t) {
        vec3(a, "Velocity");
        a.f32("Age");
        a.f32("Life Span");
        a.f32("Last Update");
        a.u16("Spawn Generation");
        a.u16("Code");
    });
    if (boolean(a, "Has Rotation Speeds")) a.floats("Rotation Speeds", nv);
    a.u16("Num Added Particles");
    a.u16("Added Particles Base");
}

// ---- Skinning ----

template <class A> void ni_skin_instance(A& a) {
    ref(a, "Data");
    ref(a, "Skin Partition");
    ref(a, "Skeleton Root");
    ref_list(a, "Num Bones", "Bones");
}

template <class A> void ni_skin_data(A& a) {
    transform(a, "Skin Transform");
    size_t bones = static_cast<size_t>(a.u32("Num Bones"));
    bool weights = boolean(a, "Has Vertex Weights") != 0;
    a.list("Bone List", bones, [&](size_t) {
        transform(a, "Skin Transform");
        bound(a, "Bounding Sphere");
        size_t nv = static_cast<size_t>(a.u16("Num Vertices"));
        if (weights) {
            a.list("Vertex Weights", nv, [&](size_t) {
                a.u16("Index");
                a.f32("Weight");
            });
        }
    });
}

template <class A> void ni_skin_partition(A& a) {
    size_t parts = static_cast<size_t>(a.u32("Num Partitions"));
    a.list("Partitions", parts, [&](size_t) {
        size_t nv = static_cast<size_t>(a.u16("Num Vertices"));
        size_t nt = static_cast<size_t>(a.u16("Num Triangles"));
        size_t nb = static_cast<size_t>(a.u16("Num Bones"));
        size_t ns = static_cast<size_t>(a.u16("Num Strips"));
        size_t nw = static_cast<size_t>(a.u16("Num Weights Per Vertex"));
        a.ints16("Bones", nb);
        if (boolean(a, "Has Vertex Map")) a.ints16("Vertex Map", nv);
        if (boolean(a, "Has Vertex Weights")) a.floats("Vertex Weights", nv * nw);
        a.ints16("Strip Lengths", ns);
        if (boolean(a, "Has Faces")) {
            if (ns != 0) a.ints16("Strips", sum_of(a, "Strip Lengths"));
            else a.ints16("Triangles", nt * 3);
        }
        if (boolean(a, "Has Bone Indices")) a.bytes("Bone Indices", nv * nw);
    });
}

// ---- LOD and extra data ----

template <class A> void ni_range_lod_data(A& a) {
    vec3(a, "LOD Center");
    // LOD Levels: (Near Extent, Far Extent) per level
    a.floats("LOD Levels", static_cast<size_t>(a.u32("Num LOD Levels")) * 2);
}

template <class A> void ni_string_extra_data(A& a) {
    str(a, "Name");
    str(a, "String Data");
}

template <class A> void ni_text_key_extra_data(A& a) { // also NiExtraTextKeyExtraData
    str(a, "Name");
    size_t n = static_cast<size_t>(a.u32("Num Text Keys"));
    a.list("Text Keys", n, [&](size_t) {
        a.f32("Time");
        str(a, "Value");
    });
}

// ---- Controllers ----

template <class A> void time_controller(A& a) {
    ref(a, "Next Controller");
    a.u16("Flags");
    a.f32("Frequency");
    a.f32("Phase");
    a.f32("Start Time");
    a.f32("Stop Time");
    ref(a, "Target");
}

template <class A> void single_interp_controller(A& a) {
    time_controller(a);
    ref(a, "Interpolator");
}

template <class A> void color_controller(A& a) { // NiMaterialColorController, NiLightColorController
    single_interp_controller(a);
    a.u16("Target Color");
}

template <class A> void ni_texture_transform_controller(A& a) {
    single_interp_controller(a);
    boolean(a, "Shader Map");
    a.u32("Texture Slot");
    a.u32("Operation");
}

template <class A> void ni_multi_target_transform_controller(A& a) {
    time_controller(a);
    a.ints32("Extra Targets", static_cast<size_t>(a.u16("Num Extra Targets")));
}

template <class A> void ni_psys_emitter_ctlr(A& a) {
    single_interp_controller(a);
    str(a, "Modifier Name");
    ref(a, "Visibility Interpolator");
}

template <class A> void ni_bone_lod_controller(A& a) {
    time_controller(a);
    a.u32("LOD");
    size_t lods = static_cast<size_t>(a.u32("Num LODs"));
    a.u32("Num Node Groups");
    a.list("Node Groups", lods, [&](size_t) {
        ref_list(a, "Num Nodes", "Nodes");
    });
    size_t shape_groups = static_cast<size_t>(a.u32("Num Shape Groups"));
    a.list("Shape Groups 1", shape_groups, [&](size_t) {
        // Skin Info: (Shape ptr, Skin Instance ref) pairs
        a.ints32("Skin Info", static_cast<size_t>(a.u32("Num Skin Info")) * 2);
    });
    ref_list(a, "Num Shape Groups 2", "Shape Groups 2");
}

template <class A> void ni_controller_sequence(A& a) {
    str(a, "Name");
    size_t blocks = static_cast<size_t>(a.u32("Num Controlled Blocks"));
    a.u32("Array Grow By");
    a.list("Controlled Blocks", blocks, [&](size_t) {
        ref(a, "Interpolator");
        ref(a, "Controller");
        str(a, "Node Name");
        str(a, "Property Type");
        str(a, "Controller Type");
        str(a, "Controller ID");
        str(a, "Interpolator ID");
    });
    a.f32("Weight");
    ref(a, "Text Keys");
    a.u32("Cycle Type");
    a.f32("Frequency");
    a.f32("Start Time");
    a.f32("Stop Time");
    ref(a, "Manager");
    str(a, "Accum Root Name");
    // NiControllerSequence::LoadBinary reads the flags when the file version is
    // above 20.3.0.7 (legouniverse.exe 0x011bc0c0).
    if (a.version() >= 0x14030008) a.u32("Accum Flags");
}

// ---- Interpolators and key data ----

// Keys of a float-valued type (float, Vector3, Color4), packed: per key Time, Value,
// then Forward and Backward for quadratic keys (2) or TBC for TBC keys (3).
template <class A> void key_group(A& a, const char* n, size_t width) {
    a.group(n, [&] {
        size_t keys = static_cast<size_t>(a.u32("Num Keys"));
        if (keys == 0) return;
        int64_t interp = a.u32("Interpolation");
        size_t stride = 1 + width;
        if (interp == 2) stride += 2 * width;
        if (interp == 3) stride += 3;
        a.floats("Keys", keys * stride);
    });
}

template <class A> void ni_bool_data(A& a) { // KeyGroup<byte>
    a.group("Data", [&] {
        size_t keys = static_cast<size_t>(a.u32("Num Keys"));
        if (keys == 0) return;
        int64_t interp = a.u32("Interpolation");
        a.list("Keys", keys, [&](size_t) {
            a.f32("Time");
            a.u8("Value");
            if (interp == 2) {
                a.u8("Forward");
                a.u8("Backward");
            }
            if (interp == 3) a.floats("TBC", 3);
        });
    });
}

template <class A> void ni_float_data(A& a) { key_group(a, "Data", 1); }
template <class A> void ni_pos_data(A& a) { key_group(a, "Data", 3); }
template <class A> void ni_color_data(A& a) { key_group(a, "Data", 4); }

template <class A> void ni_transform_data(A& a) { // NiKeyframeData
    size_t keys = static_cast<size_t>(a.u32("Num Rotation Keys"));
    if (keys != 0) {
        int64_t type = a.u32("Rotation Type");
        if (type == 4) {
            a.list("XYZ Rotations", 3, [&](size_t) {
                size_t n = static_cast<size_t>(a.u32("Num Keys"));
                if (n == 0) return;
                int64_t interp = a.u32("Interpolation");
                size_t stride = 2;
                if (interp == 2) stride += 2;
                if (interp == 3) stride += 3;
                a.floats("Keys", n * stride);
            });
        } else {
            // Quaternion keys: Time, Value (w x y z), then TBC for TBC keys.
            a.floats("Quaternion Keys", keys * (type == 3 ? 8 : 5));
        }
    }
    key_group(a, "Translations", 3);
    key_group(a, "Scales", 1);
}

template <class A> void ni_bool_interpolator(A& a) {
    boolean(a, "Value");
    ref(a, "Data");
}

template <class A> void ni_float_interpolator(A& a) {
    a.f32("Value");
    ref(a, "Data");
}

template <class A> void ni_point3_interpolator(A& a) {
    vec3(a, "Value");
    ref(a, "Data");
}

template <class A> void ni_transform_interpolator(A& a) {
    a.group("Transform", [&] { // NiQuatTransform
        vec3(a, "Translation");
        a.floats("Rotation", 4); // w x y z
        a.f32("Scale");
    });
    ref(a, "Data");
}

// ---- Particle modifiers ----

template <class A> void psys_modifier(A& a) {
    str(a, "Name");
    a.u32("Order");
    ref(a, "Target");
    boolean(a, "Active");
}

template <class A> void ni_psys_age_death_modifier(A& a) {
    psys_modifier(a);
    boolean(a, "Spawn on Death");
    ref(a, "Spawn Modifier");
}

template <class A> void ni_psys_bound_update_modifier(A& a) {
    psys_modifier(a);
    a.u16("Update Skip");
}

template <class A> void ni_psys_color_modifier(A& a) {
    psys_modifier(a);
    ref(a, "Data");
}

template <class A> void ni_psys_gravity_modifier(A& a) {
    psys_modifier(a);
    ref(a, "Gravity Object");
    vec3(a, "Gravity Axis");
    a.f32("Decay");
    a.f32("Strength");
    a.u32("Force Type");
    a.f32("Turbulence");
    a.f32("Turbulence Scale");
}

template <class A> void ni_psys_grow_fade_modifier(A& a) {
    psys_modifier(a);
    a.f32("Grow Time");
    a.u16("Grow Generation");
    a.f32("Fade Time");
    a.u16("Fade Generation");
}

template <class A> void ni_psys_rotation_modifier(A& a) {
    psys_modifier(a);
    a.f32("Rotation Speed");
    a.f32("Rotation Speed Variation");
    a.f32("Rotation Angle");
    a.f32("Rotation Angle Variation");
    boolean(a, "Random Rot Speed Sign");
    boolean(a, "Random Axis");
    vec3(a, "Axis");
}

template <class A> void ni_psys_spawn_modifier(A& a) {
    psys_modifier(a);
    a.u16("Num Spawn Generations");
    a.f32("Percentage Spawned");
    a.u16("Min Num to Spawn");
    a.u16("Max Num to Spawn");
    a.f32("Spawn Speed Variation");
    a.f32("Spawn Dir Variation");
    a.f32("Life Span");
    a.f32("Life Span Variation");
}

// NiPSysEmitter::LoadBinary (legouniverse.exe 0x01111db0): six angles/speeds, the
// initial color, radius, radius variation (after 10.3.0.1), life span and its
// variation. Nothing follows; nif.xml's two extra floats are not in LU's files.
template <class A> void psys_emitter(A& a) {
    psys_modifier(a);
    a.f32("Speed");
    a.f32("Speed Variation");
    a.f32("Declination");
    a.f32("Declination Variation");
    a.f32("Planar Angle");
    a.f32("Planar Angle Variation");
    color4(a, "Initial Color");
    a.f32("Initial Radius");
    a.f32("Radius Variation");
    a.f32("Life Span");
    a.f32("Life Span Variation");
}

template <class A> void ni_psys_box_emitter(A& a) {
    psys_emitter(a);
    ref(a, "Emitter Object"); // NiPSysVolumeEmitter
    a.f32("Width");
    a.f32("Height");
    a.f32("Depth");
}

// ---- Shadows and collision ----

template <class A> void ni_shadow_generator(A& a) {
    str(a, "Name");
    a.u16("Flags");
    ref_list(a, "Num Shadow Casters", "Shadow Casters");
    ref_list(a, "Num Shadow Receivers", "Shadow Receivers");
    ref(a, "Target");
    a.f32("Depth Bias");
    a.u16("Size Hint");
    if (a.version() >= 0x14030007) {
        a.f32("Near Clipping Distance");
        a.f32("Far Clipping Distance");
        a.f32("Directional Light Frustum Width");
    }
}

template <class A> void bounding_volume(A& a) {
    int64_t type = a.u32("Collision Type");
    switch (type) {
    case 0: bound(a, "Sphere"); break;
    case 1:
        a.group("Box", [&] {
            vec3(a, "Center");
            a.floats("Axis", 9);
            vec3(a, "Extent");
        });
        break;
    case 2:
        a.group("Capsule", [&] {
            vec3(a, "Center");
            vec3(a, "Origin");
            a.f32("Extent");
            a.f32("Radius");
        });
        break;
    case 4:
        a.group("Union BV", [&] {
            size_t n = static_cast<size_t>(a.u32("Num BV"));
            a.list("Bounding Volumes", n, [&](size_t) { bounding_volume(a); });
        });
        break;
    case 5:
        a.group("Half Space", [&] {
            a.floats("Plane", 4);
            vec3(a, "Center");
        });
        break;
    default:
        throw NifError("NIF object: unknown bounding volume type " + std::to_string(type));
    }
}

template <class A> void ni_collision_data(A& a) {
    ref(a, "Target");
    a.u32("Propagation Mode");
    a.u32("Collision Mode");
    if (a.u8("Use ABV") == 1) a.group("Bounding Volume", [&] { bounding_volume(a); });
}

// ----------------------------------------------------------------------------

struct Layout {
    void (*decode)(Decoder&);
    void (*encode)(Encoder&);
};

#define LU_NIF_LAYOUT(fn) Layout{[](Decoder& d) { fn(d); }, [](Encoder& e) { fn(e); }}

const std::unordered_map<std::string_view, Layout>& layouts() {
    static const std::unordered_map<std::string_view, Layout> table = {
        {"NiNode", LU_NIF_LAYOUT(ni_node)},
        {"NiBillboardNode", LU_NIF_LAYOUT(ni_billboard_node)},
        {"NiSwitchNode", LU_NIF_LAYOUT(ni_switch_node)},
        {"NiLODNode", LU_NIF_LAYOUT(ni_lod_node)},
        {"NiSortAdjustNode", LU_NIF_LAYOUT(ni_sort_adjust_node)},
        {"NiAmbientLight", LU_NIF_LAYOUT(ni_light)},
        {"NiDirectionalLight", LU_NIF_LAYOUT(ni_light)},
        {"NiPointLight", LU_NIF_LAYOUT(ni_point_light)},
        {"NiSpotLight", LU_NIF_LAYOUT(ni_spot_light)},
        {"NiTextureEffect", LU_NIF_LAYOUT(ni_texture_effect)},
        {"NiCamera", LU_NIF_LAYOUT(ni_camera)},
        {"NiTriShape", LU_NIF_LAYOUT(ni_geometry)},
        {"NiTriStrips", LU_NIF_LAYOUT(ni_geometry)},
        {"NiParticleSystem", LU_NIF_LAYOUT(ni_particle_system)},
        {"NiAlphaProperty", LU_NIF_LAYOUT(ni_alpha_property)},
        {"NiShadeProperty", LU_NIF_LAYOUT(flags_property)},
        {"NiSpecularProperty", LU_NIF_LAYOUT(flags_property)},
        {"NiVertexColorProperty", LU_NIF_LAYOUT(flags_property)},
        {"NiZBufferProperty", LU_NIF_LAYOUT(flags_property)},
        {"NiStencilProperty", LU_NIF_LAYOUT(ni_stencil_property)},
        {"NiMaterialProperty", LU_NIF_LAYOUT(ni_material_property)},
        {"NiTexturingProperty", LU_NIF_LAYOUT(ni_texturing_property)},
        {"NiSourceTexture", LU_NIF_LAYOUT(ni_source_texture)},
        {"NiSourceCubeMap", LU_NIF_LAYOUT(ni_source_texture)},
        {"NiPixelData", LU_NIF_LAYOUT(ni_pixel_data)},
        {"NiPersistentSrcTextureRendererData", LU_NIF_LAYOUT(ni_persistent_src_texture_renderer_data)},
        {"NiTriShapeData", LU_NIF_LAYOUT(ni_tri_shape_data)},
        {"NiTriStripsData", LU_NIF_LAYOUT(ni_tri_strips_data)},
        {"NiPSysData", LU_NIF_LAYOUT(ni_psys_data)},
        {"NiSkinInstance", LU_NIF_LAYOUT(ni_skin_instance)},
        {"NiSkinData", LU_NIF_LAYOUT(ni_skin_data)},
        {"NiSkinPartition", LU_NIF_LAYOUT(ni_skin_partition)},
        {"NiRangeLODData", LU_NIF_LAYOUT(ni_range_lod_data)},
        {"NiStringExtraData", LU_NIF_LAYOUT(ni_string_extra_data)},
        {"NiTextKeyExtraData", LU_NIF_LAYOUT(ni_text_key_extra_data)},
        // LU's own subclass, used by every .etk. Its LoadBinary (0x01243fd0) jumps
        // straight to NiTextKeyExtraData::LoadBinary (0x011aeaa0): same layout.
        {"NiExtraTextKeyExtraData", LU_NIF_LAYOUT(ni_text_key_extra_data)},
        {"NiAlphaController", LU_NIF_LAYOUT(single_interp_controller)},
        {"NiTransformController", LU_NIF_LAYOUT(single_interp_controller)},
        {"NiVisController", LU_NIF_LAYOUT(single_interp_controller)},
        {"NiMaterialColorController", LU_NIF_LAYOUT(color_controller)},
        {"NiLightColorController", LU_NIF_LAYOUT(color_controller)},
        {"NiTextureTransformController", LU_NIF_LAYOUT(ni_texture_transform_controller)},
        {"NiMultiTargetTransformController", LU_NIF_LAYOUT(ni_multi_target_transform_controller)},
        {"NiPSysEmitterCtlr", LU_NIF_LAYOUT(ni_psys_emitter_ctlr)},
        {"NiPSysUpdateCtlr", LU_NIF_LAYOUT(time_controller)},
        {"NiBoneLODController", LU_NIF_LAYOUT(ni_bone_lod_controller)},
        {"NiControllerSequence", LU_NIF_LAYOUT(ni_controller_sequence)},
        {"NiBoolData", LU_NIF_LAYOUT(ni_bool_data)},
        {"NiFloatData", LU_NIF_LAYOUT(ni_float_data)},
        {"NiPosData", LU_NIF_LAYOUT(ni_pos_data)},
        {"NiColorData", LU_NIF_LAYOUT(ni_color_data)},
        {"NiTransformData", LU_NIF_LAYOUT(ni_transform_data)},
        {"NiBoolInterpolator", LU_NIF_LAYOUT(ni_bool_interpolator)},
        {"NiFloatInterpolator", LU_NIF_LAYOUT(ni_float_interpolator)},
        {"NiPoint3Interpolator", LU_NIF_LAYOUT(ni_point3_interpolator)},
        {"NiTransformInterpolator", LU_NIF_LAYOUT(ni_transform_interpolator)},
        {"NiPSysAgeDeathModifier", LU_NIF_LAYOUT(ni_psys_age_death_modifier)},
        {"NiPSysBoundUpdateModifier", LU_NIF_LAYOUT(ni_psys_bound_update_modifier)},
        {"NiPSysColorModifier", LU_NIF_LAYOUT(ni_psys_color_modifier)},
        {"NiPSysGravityModifier", LU_NIF_LAYOUT(ni_psys_gravity_modifier)},
        {"NiPSysGrowFadeModifier", LU_NIF_LAYOUT(ni_psys_grow_fade_modifier)},
        {"NiPSysPositionModifier", LU_NIF_LAYOUT(psys_modifier)},
        {"NiPSysRotationModifier", LU_NIF_LAYOUT(ni_psys_rotation_modifier)},
        {"NiPSysSpawnModifier", LU_NIF_LAYOUT(ni_psys_spawn_modifier)},
        {"NiPSysBoxEmitter", LU_NIF_LAYOUT(ni_psys_box_emitter)},
        {"NiShadowGenerator", LU_NIF_LAYOUT(ni_shadow_generator)},
        {"NiCollisionData", LU_NIF_LAYOUT(ni_collision_data)},
    };
    return table;
}

#undef LU_NIF_LAYOUT

const Layout& layout_for(std::string_view type, uint32_t version) {
    if (!nif_object_version_supported(version)) {
        throw NifError("NIF object: no block layouts for file version 0x" + [&] {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%08X", version);
            return std::string(buf);
        }() + " (LU's files are 20.2.0.8 and 20.3.0.9)");
    }
    auto it = layouts().find(type);
    if (it == layouts().end()) {
        throw NifError("NIF object: no layout for block type " + std::string(type));
    }
    return it->second;
}

} // namespace

bool nif_object_version_supported(uint32_t version) {
    return version == V20_2_0_8 || version == V20_3_0_9;
}

bool nif_object_type_supported(std::string_view type) {
    return layouts().count(type) != 0;
}

NifObject nif_decode_object(std::string_view type, std::span<const uint8_t> block,
                            uint32_t version) {
    const Layout& layout = layout_for(type, version);
    NifObject obj;
    obj.type = std::string(type);
    Decoder d(block, version, obj.fields);
    try {
        layout.decode(d);
    } catch (const NifError& e) {
        throw NifError(std::string(type) + ": " + e.what());
    }
    if (d.pos() != d.size()) {
        throw NifError(std::string(type) + ": layout ends at byte " + std::to_string(d.pos()) +
                       " of a " + std::to_string(d.size()) + "-byte block");
    }
    return obj;
}

std::vector<uint8_t> nif_encode_object(const NifObject& object, uint32_t version) {
    const Layout& layout = layout_for(object.type, version);
    Encoder e(object.fields, version);
    try {
        layout.encode(e);
        e.finish();
    } catch (const NifError& ex) {
        throw NifError(object.type + ": " + ex.what());
    }
    return std::move(e.out());
}

} // namespace lu::assets
