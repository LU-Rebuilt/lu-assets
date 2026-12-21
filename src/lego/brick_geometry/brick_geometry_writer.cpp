#include "lego/brick_geometry/brick_geometry_writer.h"
#include "common/binary_writer/binary_writer.h"

#include <cmath>
#include <string>

namespace lu::assets {

namespace {

Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

Vec3 normalized(const Vec3& v) {
    float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-12f) return {0.0f, 0.0f, 0.0f};
    return {v.x / len, v.y / len, v.z / len};
}

} // namespace

std::vector<uint8_t> brick_geometry_write(const BrickGeometry& geom) {
    BinaryWriter w;

    const auto nv = static_cast<uint32_t>(geom.vertices.size());
    const auto ni = static_cast<uint32_t>(geom.indices.size());
    if (geom.format == BrickGeometryFormat::PRE_BG01) {
        uint64_t v = 0, i = 0;
        for (const auto& s : geom.section_counts) { v += s[0]; i += s[1]; }
        if (v != nv || i != ni) {
            throw BrickGeometryError("BrickGeometry: section counts add up to " + std::to_string(v) +
                                     " vertices / " + std::to_string(i) + " indices, the mesh has " +
                                     std::to_string(nv) + " / " + std::to_string(ni));
        }
        for (const auto& s : geom.section_counts) { w.write_u32(s[0]); w.write_u32(s[1]); }
        w.write_u32(geom.options);
    } else if (geom.format == BrickGeometryFormat::PRE_BG01_PLAIN) {
        w.write_u32(nv);
        w.write_u32(ni);
        w.write_u32(geom.options);
    } else {
        w.write_u32(BRICK_GEOM_MAGIC);
        w.write_u32(nv);
        w.write_u32(ni);
        w.write_u32(geom.options);
    }
    if (geom.format != BrickGeometryFormat::BG01 &&
        (geom.has_weights || geom.has_connectivity_faces || geom.has_round_edge_data ||
         geom.has_average_normals ||
         (geom.options & ~3u))) {
        throw BrickGeometryError("BrickGeometry: the pre-BG01 format has only positions, normals and UVs");
    }

    for (const auto& v : geom.vertices) {
        w.write_f32(v.position.x);
        w.write_f32(v.position.y);
        w.write_f32(v.position.z);
    }
    if (geom.has_normals) {
        for (const auto& v : geom.vertices) {
            w.write_f32(v.normal.x);
            w.write_f32(v.normal.y);
            w.write_f32(v.normal.z);
        }
    }
    if (geom.has_uvs) {
        for (const auto& v : geom.vertices) {
            w.write_f32(v.u);
            w.write_f32(v.v);
        }
    }
    for (uint32_t idx : geom.indices) {
        w.write_u32(idx);
    }

    const auto per_index = [&](const std::vector<uint32_t>& v, const char* block) {
        if (v.size() != ni) {
            throw BrickGeometryError(std::string("BrickGeometry: the ") + block + " block has " +
                                     std::to_string(v.size()) + " per-index values for " +
                                     std::to_string(ni) + " indices");
        }
        for (uint32_t x : v) w.write_u32(x);
    };

    if (geom.has_round_edge_data) {
        w.write_u32(static_cast<uint32_t>(geom.round_edge_data.data.size()));
        for (uint32_t x : geom.round_edge_data.data) w.write_u32(x);
        per_index(geom.round_edge_data.indices, "round-edge");
    }

    if (geom.has_average_normals) {
        w.write_u32(static_cast<uint32_t>(geom.average_normals.normals.size()));
        for (const auto& n : geom.average_normals.normals) {
            w.write_f32(n.x);
            w.write_f32(n.y);
            w.write_f32(n.z);
        }
        per_index(geom.average_normals.indices, "average-normal");
    }

    if (geom.has_weights) {
        if (geom.weights_lookup.size() != nv) {
            throw BrickGeometryError("BrickGeometry: the weights block has " +
                                     std::to_string(geom.weights_lookup.size()) +
                                     " per-vertex offsets for " + std::to_string(nv) + " vertices");
        }
        w.write_u32(static_cast<uint32_t>(geom.weights.size()));
        w.write_bytes(geom.weights.data(), geom.weights.size());
        for (uint32_t o : geom.weights_lookup) w.write_u32(o);
    }

    if (geom.has_connectivity_faces) {
        w.write_u32(geom.connectivity_face_count);
        w.write_u32(static_cast<uint32_t>(geom.connectivity_faces.size()));
        w.write_bytes(geom.connectivity_faces.data(), geom.connectivity_faces.size());
    }

    return std::move(w.data());
}

BrickGeometry brick_geometry_from_mesh(const std::vector<Vec3>& positions,
                                        const std::vector<Vec3>& normals,
                                        const std::vector<std::pair<float, float>>& uvs,
                                        const std::vector<uint32_t>& indices) {
    BrickGeometry geom;
    geom.has_uvs = true;
    geom.has_normals = true;
    geom.options = 0x01 | 0x02;
    geom.indices = indices;

    std::vector<Vec3> computed_normals;
    const std::vector<Vec3>* final_normals = &normals;
    if (normals.empty()) {
        computed_normals.assign(positions.size(), Vec3{0.0f, 0.0f, 0.0f});
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            uint32_t ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
            Vec3 face_normal = cross(sub(positions[ib], positions[ia]),
                                      sub(positions[ic], positions[ia]));
            computed_normals[ia] = add(computed_normals[ia], face_normal);
            computed_normals[ib] = add(computed_normals[ib], face_normal);
            computed_normals[ic] = add(computed_normals[ic], face_normal);
        }
        for (auto& n : computed_normals) n = normalized(n);
        final_normals = &computed_normals;
    }

    geom.vertices.resize(positions.size());
    for (size_t i = 0; i < positions.size(); i++) {
        geom.vertices[i].position = positions[i];
        geom.vertices[i].normal = (*final_normals)[i];
        if (i < uvs.size()) {
            geom.vertices[i].u = uvs[i].first;
            geom.vertices[i].v = uvs[i].second;
        }
    }

    return geom;
}

} // namespace lu::assets
