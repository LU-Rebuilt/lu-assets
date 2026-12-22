#include "forkparticle/psb/psb_simulator.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>

using namespace lu::assets;

static PsbFile make_test_psb() {
    PsbFile psb{};
    psb.life_min = 2.0f;             // *PLIFEMIN: minimum lifetime
    psb.life_var = 2.0f;             // *PLIFEVAR: same as min for deterministic tests
    psb.emit_rate = 10.0f;           // *ERATE: emission rate
    psb.vel_min = 5.0f;              // *PVELMIN: minimum velocity
    psb.vel_var = 5.0f;              // *PVELVAR: same as min for deterministic tests
    psb.cone_radius = 30.0f;         // *ECONERAD: emission cone radius
    psb.gravity = -9.8f;             // *EGRAVITY: negative = downward (Y-up)
    psb.initial_scale = 1.0f;        // *PISCALE: scale at birth (max)
    psb.trans_scale = 0.75f;         // *PTSCALE: scale at midlife (max)
    psb.final_scale = 0.5f;          // *PFSCALE: scale at death (max)
    psb.iscale_var = 1.0f;           // *ISCALEMIN: scale at birth (min)
    psb.tscale_var = 0.75f;          // *TSCALEMIN: scale at midlife (min)
    psb.fscale_var = 0.5f;           // *FSCALEMIN: scale at death (min)
    psb.scale_ratio = 0.5f;          // *PSCALERATIO: midlife transition point
    psb.initial_color = {1, 0, 0, 1};   // *PICOLOR
    psb.trans_color_1 = {0, 1, 0, 1};   // *PTCOLOR1
    psb.trans_color_2 = {0, 0, 1, 1};   // *PTCOLOR2
    psb.final_color = {0, 0, 0, 0};     // *PFCOLOR
    psb.tint = {1, 1, 1, 1};            // *TINT: no tint
    psb.color_ratio_1 = 0.3f;        // *PCOLORRATIO
    psb.color_ratio_2 = 0.7f;        // *PCOLORRATIO2
    psb.time_delta_mult = 1.0f;      // *TDELTAMULT
    psb.max_particles = 100.0f;      // *EMAXPARTICLE
    return psb;
}

static const float IDENTITY[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};

static PsbParticle spawn(const PsbFile& psb, std::mt19937& rng) {
    return psb_spawn_particle(psb, psb, IDENTITY, rng);
}

static PsbClock frame(int steps, float step) {
    PsbClock c;
    c.steps = steps;
    c.step = step;
    return c;
}

TEST(PsbSimulator, SpawnParticleHasLife) {
    auto psb = make_test_psb();
    std::mt19937 rng(42);
    auto p = spawn(psb, rng);
    EXPECT_FLOAT_EQ(p.maxLife, 2.0f); // life_min == life_var so always 2.0
    EXPECT_FLOAT_EQ(p.age, 0.0f);     // age starts at 0
}

TEST(PsbSimulator, SpawnParticleHasPerParticleSize) {
    auto psb = make_test_psb();
    psb.iscale_var = 0.5f;   // min for birth
    psb.initial_scale = 2.0f; // max for birth
    std::mt19937 rng(42);
    auto p = spawn(psb, rng);
    EXPECT_GE(p.sizeStart, 0.5f);
    EXPECT_LE(p.sizeStart, 2.0f);
}

TEST(PsbSimulator, SpinIsRadians) {
    auto psb = make_test_psb();
    psb.rot_min = psb.rot_var = 3.0f;
    psb.flags = 0x200000;  // always positive
    std::mt19937 rng(42);
    auto p = spawn(psb, rng);
    EXPECT_FLOAT_EQ(p.spinRate, 3.0f);
    EXPECT_FLOAT_EQ(p.rotation, 3.0f);
}

// Where each emission volume puts particles, and which way they go (sub_01097af0).
TEST(PsbSimulator, EmissionVolumes) {
    auto psb = make_test_psb();
    psb.plane_w = 4.0f; psb.plane_h = 6.0f; psb.plane_d = 10.0f;
    psb.cone_radius = 5.0f;
    psb.vel_min = psb.vel_var = 1.0f;
    std::mt19937 rng(7);
    const float eps = 1e-3f;
    for (int volume : {0, 1, 2, 3, 4, 5, 6, 7, 8}) {
        psb.volume_type = static_cast<uint32_t>(volume);
        for (int i = 0; i < 500; ++i) {
            const auto p = spawn(psb, rng);
            SCOPED_TRACE(volume);
            const float ell = p.x*p.x/16 + p.y*p.y/100 + p.z*p.z/36;
            const float around = std::sqrt(p.x*p.x/16 + p.z*p.z/100);  // cones and cylinders
            switch (volume) {
                case 0: case 4:  // y takes D, z takes H
                    EXPECT_LE(std::abs(p.x), 2 + eps);
                    EXPECT_LE(std::abs(p.y), 5 + eps);
                    EXPECT_LE(std::abs(p.z), 3 + eps);
                    break;
                case 1: EXPECT_NEAR(ell, 1.0f, eps); break;
                case 5: EXPECT_LE(ell, 1.0f + eps); break;
                case 2: EXPECT_NEAR(around, 1.0f - p.y / 6, eps); break;
                case 6: EXPECT_LE(around, 1.0f + eps); break;
                case 3: EXPECT_NEAR(around, 1.0f, eps); break;
                case 7: EXPECT_LE(around, 1.0f + eps); break;
                default: EXPECT_EQ(p.x*p.x + p.y*p.y + p.z*p.z, 0.0f); break;
            }
            if (volume == 2 || volume == 3 || volume == 6 || volume == 7) {
                EXPECT_GE(p.y, 0.0f);
                EXPECT_LE(p.y, 6 + eps);
            }
            const bool cone = volume == 0 || volume == 2 || volume == 4 || volume == 6 || volume == 8;
            if (cone) {  // spreads by at most cone_radius over a distance of 10
                EXPECT_LE(std::hypot(p.vx, p.vz) / p.vy, 0.5f + eps);
            } else {     // straight out from the emitter
                const float len = std::sqrt(p.x*p.x + p.y*p.y + p.z*p.z);
                if (len > 0.01f) {
                    EXPECT_NEAR(p.vx, p.x / len, eps);
                    EXPECT_NEAR(p.vy, p.y / len, eps);
                    EXPECT_NEAR(p.vz, p.z / len, eps);
                }
            }
        }
    }
}

TEST(PsbSimulator, ArcVolume) {
    auto psb = make_test_psb();
    psb.volume_type = 10;
    psb.plane_w = 4.0f; psb.plane_h = 90.0f; psb.plane_d = 90.0f;  // H and D are degrees
    std::mt19937 rng(7);
    for (int i = 0; i < 500; ++i) {
        const auto p = spawn(psb, rng);
        EXPECT_NEAR(p.x*p.x + p.y*p.y + p.z*p.z, 16.0f, 1e-3f);
        EXPECT_GE(std::min({p.x, p.y, p.z}), -1e-3f);  // one eighth of the sphere
    }
}

TEST(PsbSimulator, PathVolume) {
    auto psb = make_test_psb();
    psb.volume_type = 9;
    psb.flags = 0x8000;  // overrules the volume
    psb.path_flags = 2;
    PsbPathCurve path;
    path.length = 10.0f;
    path.points = {{0, 0, 0}, {10, 0, 0}};
    path.segments = {{0, 0, 0}, {10, 0, 0}};
    psb.path_curve = path;
    EXPECT_EQ(psb_emission_volume(psb), 12);
    std::mt19937 rng(7);
    for (int i = 0; i < 100; ++i) {
        const auto p = spawn(psb, rng);
        EXPECT_GE(p.x, 0.0f);
        EXPECT_LE(p.x, 10.0f);
        EXPECT_FLOAT_EQ(p.y, 0.0f);
    }
}

TEST(PsbSimulator, GravityShowsInTheNextStep) {
    auto psb = make_test_psb();
    psb.gravity = -10.0f;
    std::mt19937 rng(42);
    const float centre[3] = {};
    PsbParticle p;
    psb_physics_step(p, psb, centre, 0.5f, rng);
    EXPECT_FLOAT_EQ(p.vy, -5.0f);
    EXPECT_FLOAT_EQ(p.y, 0.0f);
    psb_physics_step(p, psb, centre, 0.5f, rng);
    EXPECT_FLOAT_EQ(p.y, -2.5f);
}

TEST(PsbSimulator, DragSlowsBeforeTheMove) {
    auto psb = make_test_psb();
    psb.gravity = 0.0f;
    psb.drag = -1.0f;
    std::mt19937 rng(42);
    const float centre[3] = {};
    PsbParticle p;
    p.vx = 10.0f;
    psb_physics_step(p, psb, centre, 0.5f, rng);
    EXPECT_FLOAT_EQ(p.vx, 5.0f);
    EXPECT_FLOAT_EQ(p.x, 2.5f);
}

TEST(PsbSimulator, PointForces) {
    auto psb = make_test_psb();
    psb.gravity = 0.0f;
    PsbForce f;
    f.position = {2, 0, 0};
    f.strength = 4.0f;
    f.radius = 3.0f;
    std::mt19937 rng(42);
    const float centre[3] = {10, 0, 0};  // forces are relative to the emitter
    for (float type : {0.0f, 1.0f}) {
        f.type = type;
        psb.forces = {f};
        PsbParticle p;
        p.x = 10.0f;
        psb_physics_step(p, psb, centre, 1.0f, rng);
        EXPECT_FLOAT_EQ(p.vx, type == 1.0f ? 2.0f : -2.0f);  // 4 * 2 / 2²
    }
    psb.forces[0].radius = 1.0f;  // out of reach
    PsbParticle p;
    p.x = 10.0f;
    psb_physics_step(p, psb, centre, 1.0f, rng);
    EXPECT_FLOAT_EQ(p.vx, 0.0f);
}

TEST(PsbSimulator, ClockRunsWholeSteps) {
    PsbClock c;
    c.advance(0.010f);
    EXPECT_EQ(c.steps, 0);
    c.advance(0.010f);  // one step is run as two halves
    EXPECT_EQ(c.steps, 2);
    EXPECT_FLOAT_EQ(c.step, 1.0f / 120.0f);
    c.advance(0.100f);
    EXPECT_EQ(c.steps, 6);
    EXPECT_FLOAT_EQ(c.step, 1.0f / 60.0f);
}

TEST(PsbSimulator, EmitterRateAndCap) {
    auto psb = make_test_psb();
    psb.life_min = psb.life_var = 100.0f;
    std::mt19937 rng(42);
    PsbEmitter em;
    for (int i = 0; i < 60; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    EXPECT_NEAR(static_cast<double>(em.particles.size()), 10.0, 1.0);  // 10/s for 1 s
    psb.max_particles = 12.0f;
    for (int i = 0; i < 600; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    EXPECT_EQ(em.particles.size(), 12u);
}

TEST(PsbSimulator, NoBurstOrPreStart) {
    auto psb = make_test_psb();
    psb.num_burst = 50;
    psb.sim_life = 5.0f;
    std::mt19937 rng(42);
    PsbEmitter em;
    em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    EXPECT_TRUE(em.particles.empty());
}

TEST(PsbSimulator, ParticlesDie) {
    auto psb = make_test_psb();
    std::mt19937 rng(42);
    PsbEmitter em;
    em.update(psb, IDENTITY, frame(30, 1.0f / 60), rng);
    EXPECT_FALSE(em.particles.empty());
    psb.emit_rate = 0.0f;
    for (int i = 0; i < 130; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    EXPECT_TRUE(em.particles.empty());
}

static PsbFile make_tracked_psb() {
    auto psb = make_test_psb();
    PsbAnimTrack track;
    track.fps = 30.0f;
    track.flags = 0x800;  // blend the emission rate
    PsbAnimKey a, b;
    a.info = psb;
    b.info = psb;
    b.frame = 30;
    a.info.emit_rate = 100.0f;
    b.info.emit_rate = 0.0f;
    b.info.gravity = 5.0f;  // not named by the flags
    track.keys = {a, b};
    psb.anim_track = {track};
    return psb;
}

TEST(PsbSimulator, TrackBlendsNamedFields) {
    auto psb = make_tracked_psb();
    auto info = psb_track_info(psb.anim_track[0], 15.0f);
    EXPECT_FLOAT_EQ(info.emit_rate, 50.0f);
    EXPECT_FLOAT_EQ(info.gravity, -9.8f);
    psb.anim_track[0].flags = 0;  // steps from key to key
    EXPECT_FLOAT_EQ(psb_track_info(psb.anim_track[0], 15.0f).emit_rate, 100.0f);
}

TEST(PsbSimulator, TrackEndNeedsLoop) {
    const auto psb = make_tracked_psb();  // one second long
    for (bool loop : {false, true}) {
        std::mt19937 rng(42);
        PsbEmitter em;
        em.loop = loop;
        for (int i = 0; i < 50; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
        EXPECT_FALSE(em.particles.empty());
        EXPECT_FALSE(em.dead);
        for (int i = 0; i < 20; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
        EXPECT_EQ(em.dead, !loop);
        EXPECT_EQ(em.particles.empty(), !loop);
    }
}

TEST(PsbSimulator, FollowsPath) {
    auto psb = make_test_psb();
    psb.volume_type = 8;
    psb.flags = 0x100;
    psb.path_flags = 1;
    psb.vel_min = psb.vel_var = 5.0f;
    psb.gravity = -100.0f;  // path followers ignore it
    PsbPathCurve path;
    path.length = 20.0f;
    path.points = {{0, 0, 0}, {10, 0, 0}};
    path.segments = {{0, 0, 0}, {10, 0, 0}};
    psb.path_curve = path;
    std::mt19937 rng(42);
    PsbEmitter em;
    for (int i = 0; i < 60; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    ASSERT_FALSE(em.particles.empty());
    for (const auto& p : em.particles) {
        EXPECT_NEAR(p.x, p.age * 5.0f, 0.1f);
        EXPECT_NEAR(p.y, 0.0f, 1e-4f);
    }
}

TEST(PsbSimulator, ColorLerpAtBirth) {
    auto psb = make_test_psb();
    auto c = psb_lerp_color(psb, 0.0f);
    EXPECT_NEAR(c.r, 1.0f, 0.01f);
    EXPECT_NEAR(c.g, 0.0f, 0.01f);
}

TEST(PsbSimulator, ColorLerpAtDeath) {
    auto psb = make_test_psb();
    auto c = psb_lerp_color(psb, 1.0f);
    EXPECT_NEAR(c.a, 0.0f, 0.1f);
}

TEST(PsbSimulator, SizeLerpWithPerParticleValues) {
    auto psb = make_test_psb();
    PsbParticle p;
    p.sizeStart = 1.0f;
    p.sizeMid = 0.75f;
    p.sizeEnd = 0.5f;
    float s0 = psb_lerp_size(p, psb, 0.0f);
    float s1 = psb_lerp_size(p, psb, 1.0f);
    EXPECT_GT(s0, s1); // shrinking particle
    EXPECT_NEAR(s0, 0.5f, 0.01f); // sizeStart * SIZE_SCALE
    EXPECT_NEAR(s1, 0.25f, 0.01f); // sizeEnd * SIZE_SCALE
}

TEST(PsbSimulator, TextureIndexSingle) {
    auto psb = make_test_psb();
    PsbParticle p;
    p.age = 0.0f;
    p.texStartIdx = 0;
    EXPECT_EQ(psb_texture_index(psb, p, 1), 0);
}

TEST(PsbSimulator, TextureFlipbook) {
    auto psb = make_test_psb();
    psb.anim_speed = 10.0f;
    PsbParticle p;
    p.shownAge = 0.55f;
    EXPECT_EQ(psb_texture_index(psb, p, 4), 0);  // no flipbook flag
    psb.flags = 0x2;
    EXPECT_EQ(psb_texture_index(psb, p, 4), 1);  // frame 5, wrapped
    psb.flags = 0x40002;
    EXPECT_EQ(psb_texture_index(psb, p, 4), 3);  // plays once
}
