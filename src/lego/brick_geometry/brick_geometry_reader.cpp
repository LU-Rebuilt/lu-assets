#include "lego/brick_geometry/brick_geometry_reader.h"
#include "common/binary_reader/binary_reader.h"
#include <cstdio>
#include <cstring>
#include <string>

namespace lu::assets {

namespace {

uint32_t word(std::span<const uint8_t> d, size_t i) {
    return static_cast<uint32_t>(d[4 * i]) | static_cast<uint32_t>(d[4 * i + 1]) << 8 |
           static_cast<uint32_t>(d[4 * i + 2]) << 16 | static_cast<uint32_t>(d[4 * i + 3]) << 24;
}

// Bytes of the vertex and index arrays for these counts and options (0x01/0x02 only).
uint64_t arrays_size(uint64_t vertices, uint64_t indices, uint32_t options) {
    uint64_t per_vertex = 12 + ((options & 0x02) ? 12 : 0) + ((options & 0x01) ? 8 : 0);
    return vertices * per_vertex + indices * 4;
}

void read_arrays(BinaryReader& r, BrickGeometry& geom, uint32_t vertex_count, uint32_t index_count);

// The pre-BG01 layouts (see BrickGeometryFormat). Recognized only when the header's
// counts account for every byte of the file.
BrickGeometry parse_pre_bg01(std::span<const uint8_t> data) {
    const size_t n = data.size();
    if (n >= 28) {
        uint64_t v = 0, i = 0;
        for (int s = 0; s < 3; ++s) { v += word(data, 2 * s); i += word(data, 2 * s + 1); }
        uint32_t options = word(data, 6);
        if ((options & ~3u) == 0 && 28 + arrays_size(v, i, options) == n) {
            BrickGeometry geom;
            geom.format = BrickGeometryFormat::PRE_BG01;
            for (int s = 0; s < 3; ++s) {
                geom.section_counts[s][0] = word(data, 2 * s);
                geom.section_counts[s][1] = word(data, 2 * s + 1);
            }
            geom.options = options;
            BinaryReader r(data);
            r.skip(28);
            read_arrays(r, geom, static_cast<uint32_t>(v), static_cast<uint32_t>(i));
            return geom;
        }
    }
    if (n >= 12) {
        uint32_t v = word(data, 0), i = word(data, 1), options = word(data, 2);
        if ((options & ~3u) == 0 && 12 + arrays_size(v, i, options) == n) {
            BrickGeometry geom;
            geom.format = BrickGeometryFormat::PRE_BG01_PLAIN;
            geom.options = options;
            BinaryReader r(data);
            r.skip(12);
            read_arrays(r, geom, v, i);
            return geom;
        }
    }
    throw BrickGeometryError("BrickGeometry: not BG01 (magic 0x" + [&] {
        char buf[9];
        std::snprintf(buf, sizeof buf, "%08x", n >= 4 ? word(data, 0) : 0u);
        return std::string(buf);
    }() + "), and no pre-BG01 header accounts for the file's " + std::to_string(n) + " bytes");
}

// Positions, normals (0x02), UVs (0x01), then indices: the arrays both formats share.
void read_arrays(BinaryReader& r, BrickGeometry& geom, uint32_t vertex_count, uint32_t index_count) {
    geom.has_uvs     = (geom.options & 0x01) != 0;
    geom.has_normals = (geom.options & 0x02) != 0;
    r.check_remaining(arrays_size(vertex_count, index_count, geom.options));
    geom.vertices.resize(vertex_count);
    for (auto& v : geom.vertices) {
        v.position.x = r.read_f32();
        v.position.y = r.read_f32();
        v.position.z = r.read_f32();
    }
    if (geom.has_normals) {
        for (auto& v : geom.vertices) {
            v.normal.x = r.read_f32();
            v.normal.y = r.read_f32();
            v.normal.z = r.read_f32();
        }
    }
    if (geom.has_uvs) {
        for (auto& v : geom.vertices) {
            v.u = r.read_f32();
            v.v = r.read_f32();
        }
    }
    geom.indices.resize(index_count);
    for (auto& idx : geom.indices) idx = r.read_u32();
}

} // namespace

BrickGeometry brick_geometry_parse(std::span<const uint8_t> data) {
    BinaryReader r(data);

    uint32_t magic = r.read_u32();
    if (magic != BRICK_GEOM_MAGIC) {
        return parse_pre_bg01(data);
    }

    uint32_t vertex_count = r.read_u32();
    uint32_t index_count = r.read_u32();
    uint32_t options = r.read_u32();
    if (options & ~0x3fu) {
        throw BrickGeometryError("BrickGeometry: unknown option bits 0x" + std::to_string(options & ~0x3fu));
    }

    BrickGeometry geom;
    geom.options = options;
    geom.has_uvs          = (options & 0x01) != 0;
    geom.has_normals      = (options & 0x02) != 0;
    geom.has_weights            = (options & 0x04) != 0;
    geom.has_connectivity_faces = (options & 0x08) != 0;
    geom.has_round_edge_data    = (options & 0x10) != 0;
    geom.has_average_normals    = (options & 0x20) != 0;

    read_arrays(r, geom, vertex_count, index_count);

    // 0x10: packed round-edge data, then one value per triangle index.
    if (geom.has_round_edge_data) {
        uint32_t count = r.read_u32();
        r.check_remaining(uint64_t(count) * 4 + uint64_t(index_count) * 4);
        geom.round_edge_data.data.resize(count);
        for (auto& w : geom.round_edge_data.data) w = r.read_u32();
        geom.round_edge_data.indices.resize(index_count);
        for (auto& i : geom.round_edge_data.indices) i = r.read_u32();
    }

    // 0x20: packed average normals, then one index per triangle index.
    if (geom.has_average_normals) {
        uint32_t count = r.read_u32();
        r.check_remaining(uint64_t(count) * 12 + uint64_t(index_count) * 4);
        geom.average_normals.normals.resize(count);
        for (auto& n : geom.average_normals.normals) {
            n.x = r.read_f32();
            n.y = r.read_f32();
            n.z = r.read_f32();
        }
        geom.average_normals.indices.resize(index_count);
        for (auto& i : geom.average_normals.indices) i = r.read_u32();
    }

    // 0x04: the weights stream, then each vertex's byte offset into it.
    if (geom.has_weights) {
        uint32_t size = r.read_u32();
        auto bytes = r.read_bytes(size);
        geom.weights.assign(bytes.begin(), bytes.end());
        r.check_remaining(uint64_t(vertex_count) * 4);
        geom.weights_lookup.resize(vertex_count);
        for (auto& o : geom.weights_lookup) o = r.read_u32();
    }

    // 0x08: connectivity-dependent faces: face count, stream size, stream.
    if (geom.has_connectivity_faces) {
        geom.connectivity_face_count = r.read_u32();
        uint32_t size = r.read_u32();
        auto bytes = r.read_bytes(size);
        geom.connectivity_faces.assign(bytes.begin(), bytes.end());
    }

    if (r.remaining() != 0) {
        throw BrickGeometryError("BrickGeometry: " + std::to_string(r.remaining()) +
                                 " byte(s) after the last block");
    }
    return geom;
}

std::vector<BrickVertexWeight> BrickGeometry::vertex_weights(size_t v) const {
    std::vector<BrickVertexWeight> out;
    if (!has_weights || v >= weights_lookup.size()) return out;
    const uint64_t off = weights_lookup[v];
    auto u32_at = [&](uint64_t at) {
        if (at + 4 > weights.size()) {
            throw BrickGeometryError("BrickGeometry: vertex " + std::to_string(v) +
                                     "'s weights run past the " + std::to_string(weights.size()) +
                                     "-byte stream");
        }
        uint32_t x;
        std::memcpy(&x, weights.data() + at, 4);
        return x;
    };
    const uint32_t n = u32_at(off);
    if (off + 4 + uint64_t(n) * 8 > weights.size()) u32_at(weights.size()); // throws
    out.resize(n);
    for (uint32_t k = 0; k < n; ++k) {
        out[k].bone = u32_at(off + 4 + k * 8ull);
        uint32_t w = u32_at(off + 8 + k * 8ull);
        std::memcpy(&out[k].weight, &w, 4);
    }
    return out;
}

} // namespace lu::assets
