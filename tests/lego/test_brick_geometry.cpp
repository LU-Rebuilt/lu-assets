#include <gtest/gtest.h>
#include "lego/brick_geometry/brick_geometry_reader.h"
#include "lego/brick_geometry/brick_geometry_writer.h"
#include "lego/brick_geometry/brick_connectivity.h"

#include <cstring>
#include <vector>

using namespace lu::assets;

namespace {

struct GFileBuilder {
    std::vector<uint8_t> data;
    void u32(uint32_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    void f32(float v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
};

// Build a .g file with 3 vertices, 3 indices (one triangle). options controls which
// optional blocks are present, per the real bit layout: 0x01 UVs, 0x02 normals.
std::vector<uint8_t> build_triangle_g(uint32_t options = 0x02) {
    GFileBuilder b;

    b.u32(BRICK_GEOM_MAGIC); // magic
    b.u32(3);                 // vertex_count
    b.u32(3);                 // index_count
    b.u32(options);           // options

    // Vertex positions (3 vertices) — always present.
    b.f32(0.0f); b.f32(0.0f); b.f32(0.0f);  // v0
    b.f32(1.0f); b.f32(0.0f); b.f32(0.0f);  // v1
    b.f32(0.0f); b.f32(1.0f); b.f32(0.0f);  // v2

    // Vertex normals (3 vertices, all pointing +Z) — gated by 0x02.
    if (options & 0x02) {
        b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
        b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
        b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
    }

    // UVs — gated by 0x01.
    if (options & 0x01) {
        b.f32(0.0f); b.f32(0.0f);  // v0 UV
        b.f32(1.0f); b.f32(0.0f);  // v1 UV
        b.f32(0.0f); b.f32(1.0f);  // v2 UV
    }

    // Triangle indices — always present.
    b.u32(0); b.u32(1); b.u32(2);

    return b.data;
}

} // anonymous namespace

TEST(BrickGeometry, ParseTriangleNormalsOnly) {
    auto data = build_triangle_g(0x02);
    auto geom = brick_geometry_parse(data);

    EXPECT_EQ(geom.options, 0x02u);
    EXPECT_FALSE(geom.has_uvs);
    EXPECT_TRUE(geom.has_normals);
    EXPECT_FALSE(geom.has_round_edge_data);
    EXPECT_FALSE(geom.has_average_normals);

    ASSERT_EQ(geom.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(geom.vertices[0].position.x, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[0].position.y, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[0].position.z, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[1].position.x, 1.0f);
    EXPECT_FLOAT_EQ(geom.vertices[2].position.y, 1.0f);

    // Normals
    EXPECT_FLOAT_EQ(geom.vertices[0].normal.z, 1.0f);
    EXPECT_FLOAT_EQ(geom.vertices[1].normal.z, 1.0f);

    // UVs should be default (0,0)
    EXPECT_FLOAT_EQ(geom.vertices[0].u, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[0].v, 0.0f);

    ASSERT_EQ(geom.indices.size(), 3u);
    EXPECT_EQ(geom.indices[0], 0u);
    EXPECT_EQ(geom.indices[1], 1u);
    EXPECT_EQ(geom.indices[2], 2u);
}

TEST(BrickGeometry, ParseTriangleWithUVsAndNormals) {
    auto data = build_triangle_g(0x03); // normals + UVs
    auto geom = brick_geometry_parse(data);

    EXPECT_EQ(geom.options, 0x03u);
    EXPECT_TRUE(geom.has_uvs);
    EXPECT_TRUE(geom.has_normals);

    ASSERT_EQ(geom.vertices.size(), 3u);

    // Verify UV values
    EXPECT_FLOAT_EQ(geom.vertices[0].u, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[0].v, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[1].u, 1.0f);
    EXPECT_FLOAT_EQ(geom.vertices[1].v, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[2].u, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[2].v, 1.0f);

    // Positions should still be correct
    EXPECT_FLOAT_EQ(geom.vertices[1].position.x, 1.0f);
}

TEST(BrickGeometry, ParseTriangleNoNormalsNoUVs) {
    auto data = build_triangle_g(0x00);
    auto geom = brick_geometry_parse(data);

    EXPECT_FALSE(geom.has_uvs);
    EXPECT_FALSE(geom.has_normals);
    ASSERT_EQ(geom.vertices.size(), 3u);
    // Normals default to zero since the block is absent.
    EXPECT_FLOAT_EQ(geom.vertices[0].normal.z, 0.0f);
}

TEST(BrickGeometry, InvalidMagicThrows) {
    GFileBuilder b;
    b.u32(0xDEADBEEF); // wrong magic
    b.u32(0);           // vertex_count
    b.u32(0);           // index_count
    b.u32(0);           // options

    EXPECT_THROW(brick_geometry_parse(b.data), BrickGeometryError);
}

TEST(BrickGeometry, MagicConstantValue) {
    EXPECT_EQ(BRICK_GEOM_MAGIC, 1111961649u);
    EXPECT_EQ(BRICK_GEOM_MAGIC, 0x42473031u);
}

TEST(BrickGeometry, EmptyDataThrows) {
    std::vector<uint8_t> empty;
    EXPECT_THROW(brick_geometry_parse(empty), std::out_of_range);
}

TEST(BrickGeometry, RoundEdgeDataOptionBitFlag) {
    // A triangle with the 0x10 round-edge block: data words + one value per index.
    GFileBuilder b;
    b.u32(BRICK_GEOM_MAGIC);
    b.u32(3);      // vertex_count
    b.u32(3);      // index_count
    b.u32(0x12);   // normals (0x02) + round-edge data (0x10)

    b.f32(0.0f); b.f32(0.0f); b.f32(0.0f);
    b.f32(1.0f); b.f32(0.0f); b.f32(0.0f);
    b.f32(0.0f); b.f32(1.0f); b.f32(0.0f);
    b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
    b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
    b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
    b.u32(0); b.u32(1); b.u32(2);

    b.u32(2);          // data word count
    b.u32(5); b.u32(7); // data words
    b.u32(0); b.u32(1); b.u32(0); // per-index values (3 entries, one per triangle index)

    auto geom = brick_geometry_parse(b.data);
    EXPECT_TRUE(geom.has_round_edge_data);
    EXPECT_FALSE(geom.has_average_normals);
    ASSERT_EQ(geom.round_edge_data.data.size(), 2u);
    EXPECT_EQ(geom.round_edge_data.data[0], 5u);
    EXPECT_EQ(geom.round_edge_data.data[1], 7u);
    ASSERT_EQ(geom.round_edge_data.indices.size(), 3u);
    EXPECT_EQ(geom.round_edge_data.indices[1], 1u);
}

TEST(BrickGeometry, RoundTripByteIdenticalNoOptionalBlocks) {
    auto data = build_triangle_g(0x00);
    auto geom = brick_geometry_parse(data);
    EXPECT_EQ(brick_geometry_write(geom), data);
}

TEST(BrickGeometry, RoundTripByteIdenticalWithUVsAndNormals) {
    auto data = build_triangle_g(0x03);
    auto geom = brick_geometry_parse(data);
    EXPECT_EQ(brick_geometry_write(geom), data);
}

TEST(BrickGeometry, RoundTripByteIdenticalWithRoundEdgeData) {
    GFileBuilder b;
    b.u32(BRICK_GEOM_MAGIC);
    b.u32(3);
    b.u32(3);
    b.u32(0x12);
    b.f32(0.0f); b.f32(0.0f); b.f32(0.0f);
    b.f32(1.0f); b.f32(0.0f); b.f32(0.0f);
    b.f32(0.0f); b.f32(1.0f); b.f32(0.0f);
    b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
    b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
    b.f32(0.0f); b.f32(0.0f); b.f32(1.0f);
    b.u32(0); b.u32(1); b.u32(2);
    b.u32(2);
    b.u32(5); b.u32(7);
    b.u32(0); b.u32(1); b.u32(0);

    auto geom = brick_geometry_parse(b.data);
    EXPECT_EQ(brick_geometry_write(geom), b.data);
}

TEST(BrickGeometry, RoundTripByteIdenticalWithConnectivityFaces) {
    GFileBuilder b;
    b.u32(BRICK_GEOM_MAGIC);
    b.u32(1);
    b.u32(0);
    b.u32(0x08); // connectivity-dependent faces only
    b.f32(0.0f); b.f32(0.0f); b.f32(0.0f); // 1 vertex position, no normals/uvs
    // no indices (index_count=0)
    b.u32(3);          // face count
    b.u32(4);          // stream size
    b.data.push_back(1); b.data.push_back(2); b.data.push_back(3); b.data.push_back(4);

    auto geom = brick_geometry_parse(b.data);
    EXPECT_TRUE(geom.has_connectivity_faces);
    EXPECT_EQ(geom.connectivity_face_count, 3u);
    ASSERT_EQ(geom.connectivity_faces.size(), 4u);
    EXPECT_EQ(brick_geometry_write(geom), b.data);
}

// 0x04: weights stream [u32 n][n x (u32 bone, f32 weight)] per vertex, located by the
// per-vertex byte offsets that follow it (LEGO::SkinGeometry, legouniverse.exe 1.10.64).
TEST(BrickGeometry, WeightsDecodePerVertex) {
    GFileBuilder b;
    b.u32(BRICK_GEOM_MAGIC);
    b.u32(2);
    b.u32(0);
    b.u32(0x04);
    b.f32(0.0f); b.f32(0.0f); b.f32(0.0f);
    b.f32(1.0f); b.f32(0.0f); b.f32(0.0f);
    b.u32(32);                                  // stream size
    b.u32(1); b.u32(0); b.f32(1.0f);            // vertex 0 at offset 0: bone 0, 1.0
    b.u32(2); b.u32(1); b.f32(0.75f); b.u32(2); b.f32(0.25f); // vertex 1 at offset 12
    b.u32(0); b.u32(12);                        // per-vertex offsets

    auto geom = brick_geometry_parse(b.data);
    ASSERT_TRUE(geom.has_weights);
    auto w0 = geom.vertex_weights(0);
    ASSERT_EQ(w0.size(), 1u);
    EXPECT_EQ(w0[0].bone, 0u);
    EXPECT_FLOAT_EQ(w0[0].weight, 1.0f);
    auto w1 = geom.vertex_weights(1);
    ASSERT_EQ(w1.size(), 2u);
    EXPECT_EQ(w1[0].bone, 1u);
    EXPECT_FLOAT_EQ(w1[0].weight, 0.75f);
    EXPECT_EQ(w1[1].bone, 2u);
    EXPECT_FLOAT_EQ(w1[1].weight, 0.25f);
    EXPECT_EQ(brick_geometry_write(geom), b.data);

    geom.weights_lookup[1] = 28;  // n=... read past the 32-byte stream
    EXPECT_THROW(geom.vertex_weights(1), BrickGeometryError);
}

// Pre-BG01 (0.179.12 COP brick database): three (vertex, index) count pairs, options,
// then the shared arrays. Two sections here: 3 vertices / 3 indices, and 1 / 3.
std::vector<uint8_t> build_pre_bg01(uint32_t options) {
    GFileBuilder b;
    b.u32(3); b.u32(3); b.u32(0); b.u32(0); b.u32(1); b.u32(3); b.u32(options);
    for (int v = 0; v < 4; ++v) { b.f32(float(v)); b.f32(0.0f); b.f32(0.0f); }
    for (int v = 0; v < 4; ++v) { b.f32(0.0f); b.f32(1.0f); b.f32(0.0f); }
    if (options & 1) for (int v = 0; v < 4; ++v) { b.f32(0.5f); b.f32(float(v)); }
    b.u32(0); b.u32(1); b.u32(2); b.u32(1); b.u32(3); b.u32(2);
    return b.data;
}

TEST(BrickGeometry, PreBg01SectionedRoundTrips) {
    for (uint32_t options : {2u, 3u}) {
        auto data = build_pre_bg01(options);
        auto geom = brick_geometry_parse(data);
        EXPECT_EQ(geom.format, BrickGeometryFormat::PRE_BG01);
        ASSERT_EQ(geom.vertices.size(), 4u);
        ASSERT_EQ(geom.indices.size(), 6u);
        EXPECT_EQ(geom.section_counts[2][0], 1u);
        EXPECT_EQ(geom.section_counts[2][1], 3u);
        EXPECT_FLOAT_EQ(geom.vertices[3].position.x, 3.0f);
        EXPECT_FLOAT_EQ(geom.vertices[3].normal.y, 1.0f);
        // The arrays hold the last section first.
        EXPECT_EQ(geom.section_vertices(2), (std::pair<uint32_t, uint32_t>{0, 1}));
        EXPECT_EQ(geom.section_vertices(0), (std::pair<uint32_t, uint32_t>{1, 3}));
        EXPECT_EQ(geom.section_indices(2), (std::pair<uint32_t, uint32_t>{0, 3}));
        EXPECT_EQ(geom.section_indices(0), (std::pair<uint32_t, uint32_t>{3, 3}));
        EXPECT_EQ(geom.has_uvs, options == 3);
        EXPECT_EQ(brick_geometry_write(geom), data);
    }
}

TEST(BrickGeometry, PreBg01PlainRoundTrips) {
    GFileBuilder b;
    b.u32(3); b.u32(3); b.u32(2);
    for (int v = 0; v < 3; ++v) { b.f32(float(v)); b.f32(0.0f); b.f32(0.0f); }
    for (int v = 0; v < 3; ++v) { b.f32(0.0f); b.f32(0.0f); b.f32(1.0f); }
    b.u32(0); b.u32(1); b.u32(2);
    auto geom = brick_geometry_parse(b.data);
    EXPECT_EQ(geom.format, BrickGeometryFormat::PRE_BG01_PLAIN);
    EXPECT_EQ(geom.vertices.size(), 3u);
    EXPECT_EQ(brick_geometry_write(geom), b.data);
}

TEST(BrickGeometry, PreBg01WithWrongSizeThrows) {
    auto data = build_pre_bg01(2);
    data.push_back(0);
    EXPECT_THROW(brick_geometry_parse(data), BrickGeometryError);
}

TEST(BrickGeometry, TrailingBytesThrow) {
    auto data = build_triangle_g(0x02);
    data.push_back(0);
    EXPECT_THROW(brick_geometry_parse(data), BrickGeometryError);
}

TEST(BrickGeometry, PreBg01SectionMismatchRefusesToWrite) {
    auto geom = brick_geometry_parse(build_pre_bg01(2));
    geom.indices.push_back(0);
    EXPECT_THROW(brick_geometry_write(geom), BrickGeometryError);
}

TEST(BrickGeometryFromMesh, ComputesFlatTriangleNormal) {
    // A single triangle in the XY plane; the +Z face normal should be computed for
    // all three vertices since no normals are supplied.
    std::vector<Vec3> positions = {
        {0.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
    };
    std::vector<std::pair<float, float>> uvs = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}};
    std::vector<uint32_t> indices = {0, 1, 2};

    auto geom = brick_geometry_from_mesh(positions, {}, uvs, indices);

    EXPECT_TRUE(geom.has_normals);
    EXPECT_TRUE(geom.has_uvs);
    ASSERT_EQ(geom.vertices.size(), 3u);
    for (const auto& v : geom.vertices) {
        EXPECT_NEAR(v.normal.x, 0.0f, 1e-5f);
        EXPECT_NEAR(v.normal.y, 0.0f, 1e-5f);
        EXPECT_NEAR(v.normal.z, 1.0f, 1e-5f);
    }
    EXPECT_FLOAT_EQ(geom.vertices[1].u, 1.0f);
}

TEST(BrickGeometryFromMesh, UsesSuppliedNormalsVerbatim) {
    std::vector<Vec3> positions = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
    };
    std::vector<Vec3> normals = {
        {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, -1.0f},
    };
    std::vector<uint32_t> indices = {0, 1, 2};

    auto geom = brick_geometry_from_mesh(positions, normals, {}, indices);
    ASSERT_EQ(geom.vertices.size(), 3u);
    for (const auto& v : geom.vertices) {
        EXPECT_FLOAT_EQ(v.normal.z, -1.0f);
    }
    // No UVs supplied — default to zero.
    EXPECT_FLOAT_EQ(geom.vertices[0].u, 0.0f);
    EXPECT_FLOAT_EQ(geom.vertices[0].v, 0.0f);
}

TEST(BrickGeometryFromMesh, WriteThenParseRoundTrips) {
    std::vector<Vec3> positions = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f},
    };
    std::vector<std::pair<float, float>> uvs = {
        {0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f},
    };
    std::vector<uint32_t> indices = {0, 1, 2, 1, 3, 2};

    auto geom = brick_geometry_from_mesh(positions, {}, uvs, indices);
    auto data = brick_geometry_write(geom);
    auto reparsed = brick_geometry_parse(data);

    EXPECT_EQ(reparsed.options, geom.options);
    ASSERT_EQ(reparsed.vertices.size(), geom.vertices.size());
    ASSERT_EQ(reparsed.indices.size(), geom.indices.size());
    for (size_t i = 0; i < geom.vertices.size(); i++) {
        EXPECT_FLOAT_EQ(reparsed.vertices[i].position.x, geom.vertices[i].position.x);
        EXPECT_FLOAT_EQ(reparsed.vertices[i].normal.z, geom.vertices[i].normal.z);
        EXPECT_FLOAT_EQ(reparsed.vertices[i].u, geom.vertices[i].u);
    }
    // Second write must be byte-identical to the first (deterministic serialization).
    EXPECT_EQ(brick_geometry_write(reparsed), data);
}

// ---- Connectivity-dependent faces (0x08) ----

TEST(BrickConnectivity, EncodeThenDecode) {
    for (uint32_t options : {0x02u, 0x03u}) {
        BrickGeometry g;
        g.options = options;
        g.has_normals = true;
        g.has_uvs = options & 1;
        BrickFacePart main;
        main.vertex_count = 3;
        main.index_count = 3;
        BrickFacePart under;
        under.kind = BrickPartKind::Underside;
        under.first_vertex = 3;
        under.groups = {{{1, {{8, {1, 0, 1}}}}, {1, {{6, {1, 0, 1}}, {4, {2, 0, 1}}}}}, {}};
        under.has_replacement = true;
        under.replacement.vertices.resize(3);
        under.replacement.vertices[1].position.x = 1.5f;
        if (g.has_uvs) under.replacement.vertices[2].v = 0.25f;
        under.replacement.indices = {0, 1, 2};
        under.replacement.average_normal_indices = {4, 5, 6};
        under.replacement.round_edge_indices = {7, 8, 9};
        brick_set_connectivity_faces(g, {main, under});
        EXPECT_EQ(g.connectivity_face_count, 2u);
        EXPECT_EQ(g.options, options | 0x08);
        auto parts = brick_connectivity_faces(g);
        ASSERT_EQ(parts.size(), 2u);
        EXPECT_EQ(parts[0].kind, BrickPartKind::Main);
        EXPECT_FALSE(parts[0].has_replacement);
        ASSERT_EQ(parts[1].groups.size(), 2u);
        ASSERT_EQ(parts[1].groups[0].size(), 2u);
        EXPECT_EQ(parts[1].groups[0][1].points[1].point, 4u);
        EXPECT_EQ(parts[1].replacement.vertices[1].position.x, 1.5f);
        EXPECT_EQ(parts[1].replacement.vertices[2].v, g.has_uvs ? 0.25f : 0.0f);
        EXPECT_EQ(parts[1].replacement.average_normal_indices, (std::vector<uint32_t>{4, 5, 6}));
        EXPECT_EQ(parts[1].replacement.round_edge_indices, (std::vector<uint32_t>{7, 8, 9}));
        auto bytes = g.connectivity_faces;
        brick_set_connectivity_faces(g, parts);
        EXPECT_EQ(g.connectivity_faces, bytes);

        g.connectivity_faces.pop_back();
        EXPECT_THROW(brick_connectivity_faces(g), BrickGeometryError);
        g.connectivity_faces = bytes;
        g.connectivity_face_count = 3;
        EXPECT_THROW(brick_connectivity_faces(g), BrickGeometryError);
    }
}

TEST(BrickConnectivity, WhatIsShown) {
    BrickFacePart part;
    auto none = [](uint32_t, uint32_t) { return -1; };
    EXPECT_EQ(brick_part_shown(part, none), BrickPartShown::Full);
    // A stud: hidden under kinds 1 and 2, kept under kind 0.
    part.groups = {{{0, {{4, {2, 0, 0}}}}}};
    EXPECT_EQ(brick_part_shown(part, none), BrickPartShown::Full);
    EXPECT_EQ(brick_part_shown(part, [](uint32_t, uint32_t) { return 1; }), BrickPartShown::Hidden);
    EXPECT_EQ(brick_part_shown(part, [](uint32_t, uint32_t) { return 0; }), BrickPartShown::Full);
    // The underside of a brick turned by 45 degrees on the stud below: not hidden.
    part.groups = {{{1, {{8, {1, 0, 1}}}}}};
    EXPECT_EQ(brick_part_shown(part, [](uint32_t, uint32_t) { return 1; }), BrickPartShown::Hidden);
    EXPECT_EQ(brick_part_shown(part, [](uint32_t, uint32_t) { return BRICK_ATTACHED_ASKEW; }), BrickPartShown::Replacement);
    // Two groups: the one that shows less decides.
    part.groups = {{{1, {{6, {1, 0, 1}}, {8, {1, 0, 1}}}}}, {{1, {{9, {1, 0, 0}}}}}};
    auto on = [](int six, int eight, int nine) {
        return [=](uint32_t, uint32_t p) { return p == 6 ? six : p == 8 ? eight : nine; };
    };
    EXPECT_EQ(brick_part_shown(part, on(1, 2, -1)), BrickPartShown::Replacement);
    EXPECT_EQ(brick_part_shown(part, on(1, 1, -1)), BrickPartShown::Hidden);
    EXPECT_EQ(brick_part_shown(part, on(1, -1, 0)), BrickPartShown::Replacement);
}
