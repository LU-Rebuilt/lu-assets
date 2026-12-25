#include "common/primitives/primitives.h"
#include <gtest/gtest.h>
#include <cmath>

using namespace lu::assets;

// ── Box ──────────────────────────────────────────────────────────────────────

TEST(Primitives, BoxVertexCount) {
    auto m = generate_box(0, 0, 0, 1, 1, 1);
    EXPECT_EQ(m.vertices.size(), 8u * 3); // 8 corners, xyz each
}

TEST(Primitives, BoxIndexCount) {
    auto m = generate_box(0, 0, 0, 1, 1, 1);
    EXPECT_EQ(m.indices.size(), 36u); // 6 faces * 2 triangles * 3 indices
}

TEST(Primitives, BoxCentered) {
    auto m = generate_box(5, 10, 15, 1, 1, 1);
    // All vertices should be within ±1 of center
    for (size_t i = 0; i < m.vertices.size(); i += 3) {
        EXPECT_NEAR(m.vertices[i], 5.0f, 1.01f);
        EXPECT_NEAR(m.vertices[i+1], 10.0f, 1.01f);
        EXPECT_NEAR(m.vertices[i+2], 15.0f, 1.01f);
    }
}

// ── Sphere ───────────────────────────────────────────────────────────────────

TEST(Primitives, SphereHasVertices) {
    auto m = generate_sphere(0, 0, 0, 2.0f);
    EXPECT_GT(m.vertices.size(), 0u);
    EXPECT_GT(m.indices.size(), 0u);
}

TEST(Primitives, SphereVerticesOnSurface) {
    auto m = generate_sphere(0, 0, 0, 3.0f, 8, 12);
    for (size_t i = 0; i < m.vertices.size(); i += 3) {
        float dist = std::sqrt(m.vertices[i]*m.vertices[i] +
                               m.vertices[i+1]*m.vertices[i+1] +
                               m.vertices[i+2]*m.vertices[i+2]);
        EXPECT_NEAR(dist, 3.0f, 0.01f);
    }
}

TEST(Primitives, SphereHigherResolution) {
    auto low = generate_sphere(0, 0, 0, 1.0f, 4, 6);
    auto high = generate_sphere(0, 0, 0, 1.0f, 16, 24);
    EXPECT_GT(high.vertices.size(), low.vertices.size());
}

// ── Capsule ──────────────────────────────────────────────────────────────────

TEST(Primitives, CapsuleHasGeometry) {
    float a[3] = {0, 0, 0}, b[3] = {0, 5, 0};
    auto m = generate_capsule(a, b, 1.0f);
    EXPECT_GT(m.vertices.size(), 0u);
    EXPECT_GT(m.indices.size(), 0u);
}

TEST(Primitives, CapsuleDegenerateFallsBackToSphere) {
    float a[3] = {1, 2, 3}, b[3] = {1, 2, 3}; // same point
    auto m = generate_capsule(a, b, 2.0f);
    EXPECT_GT(m.vertices.size(), 0u); // should still produce geometry (sphere)
}

TEST(Primitives, CapsuleIndicesValid) {
    float a[3] = {0, 0, 0}, b[3] = {0, 3, 0};
    auto m = generate_capsule(a, b, 1.0f, 8, 12);
    uint32_t maxVertex = static_cast<uint32_t>(m.vertices.size() / 3);
    for (auto idx : m.indices) {
        EXPECT_LT(idx, maxVertex);
    }
}

// ── Cylinder ─────────────────────────────────────────────────────────────────

TEST(Primitives, CylinderHasGeometry) {
    float a[3] = {0, 0, 0}, b[3] = {0, 4, 0};
    auto m = generate_cylinder(a, b, 1.0f);
    EXPECT_GT(m.vertices.size(), 0u);
    EXPECT_GT(m.indices.size(), 0u);
}

TEST(Primitives, CylinderDegenerateReturnsEmpty) {
    float a[3] = {0, 0, 0}, b[3] = {0, 0, 0};
    auto m = generate_cylinder(a, b, 1.0f);
    EXPECT_TRUE(m.vertices.empty()); // zero-length cylinder
}

TEST(Primitives, CylinderIndicesValid) {
    float a[3] = {0, 0, 0}, b[3] = {5, 0, 0};
    auto m = generate_cylinder(a, b, 2.0f, 12);
    uint32_t maxVertex = static_cast<uint32_t>(m.vertices.size() / 3);
    for (auto idx : m.indices) {
        EXPECT_LT(idx, maxVertex);
    }
}

// Counter-clockwise seen from outside: every triangle's cross(b - a, c - a) points
// away from the middle. Recast takes a face as ground only that way round.
static void expect_outward(const PrimitiveMesh& m, float cx, float cy, float cz, const char* what) {
    ASSERT_FALSE(m.indices.empty()) << what;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const float* a = &m.vertices[m.indices[t] * 3];
        const float* b = &m.vertices[m.indices[t + 1] * 3];
        const float* c = &m.vertices[m.indices[t + 2] * 3];
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const float mid[3] = {(a[0] + b[0] + c[0]) / 3 - cx, (a[1] + b[1] + c[1]) / 3 - cy, (a[2] + b[2] + c[2]) / 3 - cz};
        // The triangles at a sphere's poles have no area
        EXPECT_GT(n[0] * mid[0] + n[1] * mid[1] + n[2] * mid[2], -1e-4f) << what << ", triangle " << t / 3 << " faces inward";
    }
}

TEST(Primitives, FacesPointOutward) {
    const float a[3] = {1, 2, 3}, b[3] = {4, 7, 1};
    expect_outward(generate_box(1, 2, 3, 4, 5, 6), 1, 2, 3, "box");
    expect_outward(generate_sphere(1, 2, 3, 4), 1, 2, 3, "sphere");
    expect_outward(generate_capsule(a, b, 2), 2.5f, 4.5f, 2, "capsule");
    expect_outward(generate_cylinder(a, b, 2), 2.5f, 4.5f, 2, "cylinder");
    expect_outward(generate_cylinder(b, a, 2), 2.5f, 4.5f, 2, "cylinder from the other end");
}
