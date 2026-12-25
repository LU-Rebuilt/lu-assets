#include "lego/brick_geometry/brick_connectivity.h"

#include "common/binary_reader/binary_reader.h"
#include "common/binary_writer/binary_writer.h"

#include <algorithm>
#include <utility>

namespace lu::assets {

namespace {

[[noreturn]] void fail(size_t part, const std::string& what) {
    throw BrickGeometryError("BrickGeometry: connectivity part " + std::to_string(part) + ": " + what);
}

BrickFacePart read_part(BinaryReader& r, bool uvs, size_t index) {
    BrickFacePart p;
    const size_t start = r.pos();
    const uint32_t size = r.read_u32();
    if (size < 32 || size > r.size() - start) fail(index, "size " + std::to_string(size));
    const size_t end = start + size;
    p.kind = static_cast<BrickPartKind>(r.read_u32());
    p.first_vertex = r.read_u32();
    p.vertex_count = r.read_u32();
    p.first_index = r.read_u32();
    p.index_count = r.read_u32();
    const uint32_t replacement = r.read_u32();
    const uint32_t groups = r.read_u32();
    for (uint32_t g = 0; g < groups; ++g) {
        const size_t group_start = r.pos();
        const uint32_t group_size = r.read_u32();
        const uint32_t refs = r.read_u32();
        auto& group = p.groups.emplace_back();
        for (uint32_t k = 0; k < refs; ++k) {
            const uint32_t ref_size = r.read_u32();
            BrickConnectorRef ref;
            ref.connector = r.read_u32();
            const uint32_t points = r.read_u32();
            if (ref_size != 12 + uint64_t{points} * 16) fail(index, "connector size");
            r.check_remaining(uint64_t{points} * 16);
            for (uint32_t i = 0; i < points; ++i) {
                BrickConnectionPoint c;
                c.point = r.read_u32();
                for (auto& v : c.shown) v = r.read_u32();
                ref.points.push_back(c);
            }
            group.push_back(std::move(ref));
        }
        if (r.pos() != group_start + group_size) fail(index, "group size");
    }
    if (replacement) {
        if (r.pos() != start + replacement) fail(index, "replacement mesh offset");
        p.has_replacement = true;
        auto& m = p.replacement;
        const uint32_t vertices = r.read_u32();
        const uint32_t indices = r.read_u32();
        r.check_remaining((uint64_t{vertices} * (uvs ? 8 : 6) + indices) * 4);
        m.vertices.resize(vertices);
        for (auto& v : m.vertices) { v.position.x = r.read_f32(); v.position.y = r.read_f32(); v.position.z = r.read_f32(); }
        for (auto& v : m.vertices) { v.normal.x = r.read_f32(); v.normal.y = r.read_f32(); v.normal.z = r.read_f32(); }
        if (uvs)
            for (auto& v : m.vertices) { v.u = r.read_f32(); v.v = r.read_f32(); }
        m.indices.resize(indices);
        for (auto& i : m.indices) i = r.read_u32();
        if (r.pos() != end) {
            if (r.pos() + uint64_t{indices} * 8 != end) fail(index, "size does not match its replacement mesh");
            m.average_normal_indices.resize(indices);
            for (auto& i : m.average_normal_indices) i = r.read_u32();
            m.round_edge_indices.resize(indices);
            for (auto& i : m.round_edge_indices) i = r.read_u32();
        }
    }
    if (r.pos() != end) fail(index, "size does not match its contents");
    return p;
}

} // namespace

std::vector<BrickFacePart> brick_connectivity_faces(const BrickGeometry& g) {
    std::vector<BrickFacePart> out;
    if (!g.has_connectivity_faces) return out;
    BinaryReader r(g.connectivity_faces);
    try {
        while (!r.eof()) out.push_back(read_part(r, g.has_uvs, out.size()));
    } catch (const std::out_of_range&) {
        fail(out.size(), "runs past the end of the stream");
    }
    if (out.size() != g.connectivity_face_count)
        throw BrickGeometryError("BrickGeometry: " + std::to_string(out.size()) +
                                 " connectivity parts, the file says " +
                                 std::to_string(g.connectivity_face_count));
    return out;
}

BrickPartShown brick_part_shown(const BrickFacePart& part,
                                const std::function<int(uint32_t, uint32_t)>& attached) {
    uint32_t least = 2;
    for (const auto& group : part.groups) {
        uint32_t most = 0;
        for (const auto& ref : group)
            for (const auto& p : ref.points) {
                const int kind = attached(ref.connector, p.point);
                uint32_t shown = 2;
                if (kind == BRICK_ATTACHED_ASKEW) shown = std::clamp(p.shown[1], 1u, 2u);
                else if (kind >= 0) shown = kind > 2 ? 0u : std::min(p.shown[kind], 2u);
                most = std::max(most, shown);
            }
        least = std::min(least, most);
    }
    return static_cast<BrickPartShown>(least);
}

void brick_set_connectivity_faces(BrickGeometry& g, const std::vector<BrickFacePart>& parts) {
    BinaryWriter w;
    for (const auto& p : parts) {
        const size_t start = w.pos();
        w.write_u32(0);
        w.write_u32(static_cast<uint32_t>(p.kind));
        w.write_u32(p.first_vertex);
        w.write_u32(p.vertex_count);
        w.write_u32(p.first_index);
        w.write_u32(p.index_count);
        w.write_u32(0);
        w.write_u32(static_cast<uint32_t>(p.groups.size()));
        for (const auto& group : p.groups) {
            const size_t group_start = w.pos();
            w.write_u32(0);
            w.write_u32(static_cast<uint32_t>(group.size()));
            for (const auto& ref : group) {
                w.write_u32(static_cast<uint32_t>(12 + ref.points.size() * 16));
                w.write_u32(ref.connector);
                w.write_u32(static_cast<uint32_t>(ref.points.size()));
                for (const auto& c : ref.points) {
                    w.write_u32(c.point);
                    for (uint32_t v : c.shown) w.write_u32(v);
                }
            }
            w.patch_u32(group_start, static_cast<uint32_t>(w.pos() - group_start));
        }
        if (p.has_replacement) {
            w.patch_u32(start + 24, static_cast<uint32_t>(w.pos() - start));
            const auto& m = p.replacement;
            w.write_u32(static_cast<uint32_t>(m.vertices.size()));
            w.write_u32(static_cast<uint32_t>(m.indices.size()));
            for (const auto& v : m.vertices) { w.write_f32(v.position.x); w.write_f32(v.position.y); w.write_f32(v.position.z); }
            for (const auto& v : m.vertices) { w.write_f32(v.normal.x); w.write_f32(v.normal.y); w.write_f32(v.normal.z); }
            if (g.has_uvs)
                for (const auto& v : m.vertices) { w.write_f32(v.u); w.write_f32(v.v); }
            for (uint32_t i : m.indices) w.write_u32(i);
            if (!m.average_normal_indices.empty() || !m.round_edge_indices.empty()) {
                if (m.average_normal_indices.size() != m.indices.size() || m.round_edge_indices.size() != m.indices.size())
                    throw BrickGeometryError("BrickGeometry: a replacement mesh needs one average-normal and one "
                                             "round-edge index per index, or none of them");
                for (uint32_t t : m.average_normal_indices) w.write_u32(t);
                for (uint32_t t : m.round_edge_indices) w.write_u32(t);
            }
        }
        w.patch_u32(start, static_cast<uint32_t>(w.pos() - start));
    }
    g.options |= 0x08;
    g.has_connectivity_faces = true;
    g.connectivity_face_count = static_cast<uint32_t>(parts.size());
    g.connectivity_faces = std::move(w.data());
}

} // namespace lu::assets
