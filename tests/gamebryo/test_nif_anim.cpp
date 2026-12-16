// Tests for nif_anim: Gamebryo key evaluation (linear, quadratic, step, XYZ rotation).
#include <gtest/gtest.h>
#include "gamebryo/nif/nif_anim.h"

#include <cmath>

using namespace lu::assets;

namespace {

NifKeyFloat fkey(float t, float v, float in = 0, float out = 0) {
    NifKeyFloat k{};
    k.time = t;
    k.value = v;
    k.in_tangent = in;
    k.out_tangent = out;
    return k;
}

} // namespace

TEST(NifAnim, FloatLinearAndClamp) {
    std::vector<NifKeyFloat> keys = {fkey(0, 0), fkey(1, 10), fkey(3, 30)};
    EXPECT_FLOAT_EQ(nif_sample_float_keys(keys, 1, -5, 99), 0);
    EXPECT_FLOAT_EQ(nif_sample_float_keys(keys, 1, 0.5f, 99), 5);
    EXPECT_FLOAT_EQ(nif_sample_float_keys(keys, 1, 2, 99), 20);
    EXPECT_FLOAT_EQ(nif_sample_float_keys(keys, 1, 9, 99), 30);
    EXPECT_FLOAT_EQ(nif_sample_float_keys({}, 1, 1, 99), 99);
}

// Quadratic keys: the cubic through P and Q with slopes key0.out and key1.in, over
// the normalized interval. Zero tangents give smoothstep; matching linear tangents
// (Q - P) give a straight line.
TEST(NifAnim, FloatQuadratic) {
    std::vector<NifKeyFloat> flat = {fkey(0, 0, 0, 0), fkey(2, 1, 0, 0)};
    EXPECT_NEAR(nif_sample_float_keys(flat, 2, 0.5f, 0), 0.15625f, 1e-6f); // 3u^2-2u^3, u=.25
    EXPECT_NEAR(nif_sample_float_keys(flat, 2, 1.0f, 0), 0.5f, 1e-6f);
    std::vector<NifKeyFloat> line = {fkey(0, 0, 0, 1), fkey(2, 1, 1, 0)};
    EXPECT_NEAR(nif_sample_float_keys(line, 2, 0.5f, 0), 0.25f, 1e-6f);
    // Only key0.out and key1.in matter for the interval.
    std::vector<NifKeyFloat> other = {fkey(0, 0, 50, 1), fkey(2, 1, 1, -50)};
    EXPECT_NEAR(nif_sample_float_keys(other, 2, 0.5f, 0), 0.25f, 1e-6f);
}

TEST(NifAnim, FloatStep) {
    std::vector<NifKeyFloat> keys = {fkey(0, 1), fkey(1, 2)};
    EXPECT_FLOAT_EQ(nif_sample_float_keys(keys, 5, 0.99f, 0), 1);
    EXPECT_FLOAT_EQ(nif_sample_float_keys(keys, 5, 1.0f, 0), 2);
}

TEST(NifAnim, UnsupportedTypesThrow) {
    std::vector<NifKeyFloat> keys = {fkey(0, 1), fkey(1, 2)};
    EXPECT_THROW(nif_sample_float_keys(keys, 3, 0.5f, 0), NifError);
}

TEST(NifAnim, Vec3Quadratic) {
    NifKeyVec3 a{}, b{};
    a.time = 0; a.value = {0, 0, 0}; a.out_tangent = {1, 0, 0};
    b.time = 1; b.value = {1, 2, 0}; b.in_tangent = {1, 0, 0};
    Vec3 v = nif_sample_vec3_keys({a, b}, 2, 0.5f, {});
    EXPECT_NEAR(v.x, 0.5f, 1e-6f);
    EXPECT_NEAR(v.y, 1.0f, 1e-6f); // zero tangents in y: smoothstep midpoint
}

TEST(NifAnim, QuaternionSlerp) {
    NifTransformData td;
    td.num_rotation_keys = 2;
    td.rotation_key_type = 1;
    NifKeyQuat a{}, b{};
    a.time = 0; a.value = {0, 0, 0, 1};
    const float h = std::sqrt(0.5f);
    b.time = 1; b.value = {0, 0, h, h}; // 90 degrees about Z
    td.rotation_keys = {a, b};
    Quat q = nif_sample_rotation(td, 0.5f, {});
    EXPECT_NEAR(q.w, std::cos(M_PI / 8), 1e-5);
    EXPECT_NEAR(q.z, std::sin(M_PI / 8), 1e-5);
    // The opposite-sign key takes the short way round.
    td.rotation_keys[1].value = {0, 0, -h, -h};
    q = nif_sample_rotation(td, 0.5f, {});
    EXPECT_NEAR(std::abs(q.w), std::cos(M_PI / 8), 1e-5);
    EXPECT_NEAR(std::abs(q.z), std::sin(M_PI / 8), 1e-5);
}

// XYZ rotation: Rz * Ry * Rx of the per-axis angles.
TEST(NifAnim, XyzRotation) {
    NifTransformData td;
    td.num_rotation_keys = 1;
    td.rotation_key_type = 4;
    td.euler_x_keys = {fkey(0, static_cast<float>(M_PI / 2))};
    td.euler_key_types[0] = 1;
    Quat q = nif_sample_rotation(td, 0, {});
    EXPECT_NEAR(q.w, std::cos(M_PI / 4), 1e-6);
    EXPECT_NEAR(q.x, std::sin(M_PI / 4), 1e-6);
    EXPECT_NEAR(q.y, 0, 1e-6);
    EXPECT_NEAR(q.z, 0, 1e-6);

    // X then Z: q = qz * qx.
    td.euler_z_keys = {fkey(0, static_cast<float>(M_PI / 2))};
    td.euler_key_types[2] = 1;
    q = nif_sample_rotation(td, 0, {});
    const double c = std::cos(M_PI / 4), s = std::sin(M_PI / 4);
    // qz = (c, 0, 0, s), qx = (c, s, 0, 0): product (w, x, y, z) = (c*c, c*s, s*s, s*c)
    EXPECT_NEAR(q.w, c * c, 1e-6);
    EXPECT_NEAR(q.x, c * s, 1e-6);
    EXPECT_NEAR(q.y, s * s, 1e-6);
    EXPECT_NEAR(q.z, s * c, 1e-6);
    EXPECT_TRUE(nif_has_rotation_keys(td));
    EXPECT_EQ(nif_key_times(td).size(), 2u);
}

// --- .etk lookup and merge (nif_etk.h) ---
#include "gamebryo/nif/nif_etk.h"

TEST(NifEtk, PathFollowsSequenceName) {
    EXPECT_EQ(lu::assets::nif_etk_path("res/Mesh/Env/", "Rocket_Freeze"), "res/mesh/env/rocket_freeze.etk");
}

TEST(NifEtk, MergeIsTimeOrderedWithEtkFirstOnTies) {
    using lu::assets::NifTextKey;
    std::vector<NifTextKey> own = {{0.0f, "start"}, {1.0f, "hit"}, {2.0f, "end"}};
    std::vector<NifTextKey> extra = {{1.0f, "NDAE: {x}"}, {1.5f, "AttachNode: a"}};
    auto m = lu::assets::nif_merge_text_keys(own, extra);
    ASSERT_EQ(m.size(), 5u);
    EXPECT_EQ(m[0].text, "start");
    EXPECT_EQ(m[1].text, "NDAE: {x}");
    EXPECT_TRUE(m[1].extra);
    EXPECT_EQ(m[2].text, "hit");
    EXPECT_FALSE(m[2].extra);
    EXPECT_EQ(m[3].text, "AttachNode: a");
    EXPECT_EQ(m[4].text, "end");
}
