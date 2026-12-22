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
    return psb_spawn_particle(psb, psb, decode_particle_mode(psb.flags), IDENTITY, rng);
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

TEST(PsbSimulator, EmitterMovesOnThePath) {
    auto psb = make_test_psb();
    psb.flags = 0x200;
    psb.path_flags = 1;
    psb.path_speed = 10.0f;
    PsbPathCurve path;
    path.length = 20.0f;
    path.points = {{0, 0, 0}, {10, 0, 0}, {20, 0, 0}};
    path.segments = {{0, 0, 0}, {10, 0, 0}, {10, 0, 0}};
    psb.path_curve = path;
    std::mt19937 rng(7);
    float m[16];
    std::copy(IDENTITY, IDENTITY + 16, m);
    m[12] = 5.0f;  // the path replaces it
    PsbEmitter em;
    em.update(psb, m, frame(1, 0.2f), rng);
    ASSERT_TRUE(em.pathPlace.has_value());
    EXPECT_FLOAT_EQ((*em.pathPlace)[0], 1.5f);  // 1 of 20, times 3 points, 10 apart
    em.update(psb, m, frame(1, 0.2f), rng);
    EXPECT_FLOAT_EQ((*em.pathPlace)[0], 4.5f);
    EXPECT_FLOAT_EQ((*em.lastPlace)[0], 4.5f);

    psb.flags |= 0x400 | 0x1000;  // around the X axis
    psb.path_dist_var = 2.0f;
    PsbEmitter round;
    round.update(psb, m, frame(1, 0.2f), rng);
    EXPECT_FLOAT_EQ((*round.pathPlace)[1], 0.0f);
    EXPECT_FLOAT_EQ((*round.pathPlace)[2], 2.0f);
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
    EXPECT_FLOAT_EQ(c.step, 1.0f / 240.0f);
    c.advance(0.100f);  // each 1/60 s is a step of half that
    EXPECT_EQ(c.steps, 6);
    EXPECT_FLOAT_EQ(c.step, 1.0f / 120.0f);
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

TEST(PsbSimulator, StoppedEmitterLetsParticlesFinish) {
    auto psb = make_test_psb();
    psb.life_min = 0.5f;
    psb.life_var = 0.5f;
    std::mt19937 rng(42);
    PsbEmitter em;
    for (int i = 0; i < 30; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    ASSERT_FALSE(em.particles.empty());
    const size_t before = em.particles.size();
    em.stop();
    em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    EXPECT_LE(em.particles.size(), before);
    EXPECT_TRUE(em.born.empty());
    EXPECT_FALSE(em.dead);
    for (int i = 0; i < 40; ++i) em.update(psb, IDENTITY, frame(2, 1.0f / 120), rng);
    EXPECT_TRUE(em.dead);
}

TEST(PsbSimulator, FadesWithDistance) {
    PsbFade f;
    EXPECT_TRUE(f.update(100.0f * 100, 250, 0));
    EXPECT_EQ(f.alpha, 1.0f);
    for (int i = 0; i < 30; ++i) EXPECT_TRUE(f.update(260.0f * 260, 250, 0));  // past DIST
    EXPECT_NEAR(f.alpha, 0.5f, 1e-4f);
    for (int i = 0; i < 29; ++i) f.update(0, 250, 0);  // near again
    EXPECT_TRUE(f.away);
    for (int i = 0; i < 3; ++i) f.update(0, 250, 0);
    EXPECT_EQ(f.alpha, 1.0f);
    EXPECT_FALSE(f.away);
    f.update(5.0f * 5, 250, 10);  // nearer than DMIN
    EXPECT_LT(f.alpha, 1.0f);
    EXPECT_FALSE(f.update(300.0f * 300, 250, 0));  // 1.25 * 250^2 + 10000 is about 297^2
}

TEST(PsbEffectSim, ParticlesCarryChildEmitters) {
    auto rocket = make_test_psb();
    rocket.emit_rate = 60.0f;
    rocket.max_particles = 1.0f;
    rocket.life_min = rocket.life_var = 1.0f;
    rocket.gravity = 0.0f;
    rocket.cone_radius = 0.0f;  // straight up at 5 / s
    rocket.volume_type = 8;
    PsbAsset ref;
    ref.set_key("SMOKE");
    rocket.ref_assets = {ref};
    auto smoke = make_test_psb();
    smoke.volume_type = 8;
    smoke.emit_rate = 60.0f;
    smoke.vel_min = smoke.vel_var = smoke.gravity = 0.0f;
    smoke.life_min = smoke.life_var = 0.5f;

    PsbEffectSim sim;
    sim.sources.resize(2);
    sim.sources[0].name = "rocket";
    sim.sources[0].psb = &rocket;
    sim.sources[1].name = "smoke";
    sim.sources[1].psb = &smoke;
    sim.sources[1].sub = true;  // SE
    std::mt19937 rng(1);
    sim.start();
    ASSERT_EQ(sim.running.size(), 1u);  // the sub-emitter does not start by itself
    for (int i = 0; i < 30; ++i) sim.update(frame(2, 1.0f / 120), nullptr, rng);
    ASSERT_EQ(sim.running.size(), 2u);
    const auto& child = sim.running[1];
    ASSERT_EQ(sim.running[0].emitter.particles.size(), 1u);
    EXPECT_EQ(child.particle, sim.running[0].emitter.particles[0].id);
    EXPECT_FLOAT_EQ(child.transform[13], sim.running[0].emitter.particles[0].y);
    EXPECT_GT(child.transform[13], 1.0f);
    // It leaves a trail: the smoke stays where it was made.
    ASSERT_FALSE(child.emitter.particles.empty());
    EXPECT_LT(child.emitter.particles.front().y, child.transform[13] - 1.0f);

    // Without new rockets, the last one dies and its smoke stops, finishes and goes.
    rocket.emit_rate = 0.0f;
    for (int i = 0; i < 40; ++i) sim.update(frame(2, 1.0f / 120), nullptr, rng);
    ASSERT_EQ(sim.running.size(), 2u);
    EXPECT_TRUE(sim.running[1].emitter.stopping);
    for (int i = 0; i < 60; ++i) sim.update(frame(2, 1.0f / 120), nullptr, rng);
    EXPECT_EQ(sim.running.size(), 1u);
}

// A stopped emitter's life_max only runs while it is not drawn.
TEST(PsbEffectSim, StoppedEmitterEndsOnlyWhenNotDrawn) {
    auto psb = make_test_psb();
    psb.life_min = psb.life_var = 0.5f;
    psb.flags = 0x100000;  // immortal, so its particles never end it
    for (bool drawn : {true, false}) {
        PsbEffectSim sim;
        sim.sources.resize(1);
        sim.sources[0].psb = &psb;
        sim.sources[0].dist = 250.0f;
        std::mt19937 rng(1);
        sim.start();
        const float near[3] = {0, 0, 0}, far[3] = {1000, 0, 0};
        for (int i = 0; i < 10; ++i) sim.update(frame(2, 1.0f / 120), near, rng);
        ASSERT_FALSE(sim.running[0].emitter.particles.empty());
        sim.running[0].emitter.stop();
        for (int i = 0; i < 60; ++i) sim.update(frame(2, 1.0f / 120), drawn ? near : far, rng);
        EXPECT_EQ(sim.running.size(), drawn ? 1u : 0u);
    }
}

TEST(PsbEffectSim, ChildsFirstMoveStartsAtTheBirthplace) {
    auto parent = make_test_psb();
    parent.emit_rate = 60.0f;
    parent.max_particles = 1.0f;
    parent.gravity = parent.cone_radius = 0.0f;
    parent.volume_type = 8;
    PsbAsset ref;
    ref.set_key("child");
    parent.ref_assets = {ref};
    auto child = make_test_psb();
    PsbEffectSim sim;
    sim.sources.resize(2);
    sim.sources[0].psb = &parent;
    sim.sources[1].name = "child";
    sim.sources[1].psb = &child;
    sim.sources[1].sub = true;
    std::mt19937 rng(1);
    sim.start();
    for (int i = 0; i < 10 && sim.running.size() < 2; ++i) sim.update(frame(2, 1.0f / 120), nullptr, rng);
    ASSERT_EQ(sim.running.size(), 2u);
    ASSERT_TRUE(sim.running[1].emitter.lastPlace.has_value());
    EXPECT_FLOAT_EQ((*sim.running[1].emitter.lastPlace)[1], 0.0f);
    EXPECT_GT(sim.running[1].transform[13], 0.0f);
}

TEST(PsbSimulator, GoesAlongWithTheEmitter) {
    auto psb = make_test_psb();
    psb.volume_type = 8;
    psb.vel_min = psb.vel_var = psb.gravity = 0.0f;
    std::mt19937 rng(1);
    for (uint32_t flags : {0u, 0x20000u}) {
        psb.flags = flags;
        PsbEmitter em;
        float m[16];
        std::copy(IDENTITY, IDENTITY + 16, m);
        for (int i = 0; i < 20; ++i) em.update(psb, m, frame(2, 1.0f / 120), rng);
        ASSERT_FALSE(em.particles.empty());
        const float x = em.particles[0].x;
        m[12] = 1.0f;
        em.update(psb, m, frame(2, 1.0f / 120), rng);
        // Once in each of the frame's two steps.
        EXPECT_FLOAT_EQ(em.particles[0].x - x, flags ? 2.0f : 0.0f);
    }
}

// Sprite corners worked out by the 1.10.64 client's own instructions (sub_01098560,
// 0x01098809-0x0109b85d, replayed outside the game) for random inputs.
struct CornerCase {
    int mode;
    bool rectangle, mirrored;
    float emitter[16], object[16], camera[16];  // camera: look, up, right, place
    float place[3], velocity[3];
    float numbers[5];                           // rotation, *ROTATION, size, *SCALE x and y
    float corners[12];
};

static const CornerCase kCornerCases[] = {
    {0, false, false, {0.651908f, 0.558376f, 0.513062f, 0.0f, 0.501126f, -0.825028f, 0.261154f, 0.0f, 0.569113f, 0.0868597f, -0.817659f, 0.0f, -2.68538f, 1.76624f, -2.16775f, 1.0f},
     {-0.107573f, 0.12377f, 0.986463f, 0.0f, 0.0748078f, 0.990415f, -0.116108f, 0.0f, -0.991379f, 0.061305f, -0.115801f, 0.0f, 1.22902f, 2.41787f, 2.95194f, 1.0f},
     {0.125365f, 0.967751f, 0.218501f, 0.0f, 0.907757f, -0.0230208f, -0.418865f, 0.0f, -0.400326f, 0.250856f, -0.881368f, 0.0f, -1.85586f, -15.2056f, 2.62565f, 1.0f},
     {-2.10806f, 8.8395f, -1.79438f}, {5.00357f, 2.76027f, -3.9415f}, {1.64434f, -134.388f, 0.0543484f, 2.63993f, 0.786478f},
     {-2.1204f, 8.84677f, -1.75411f, -2.24541f, 8.83061f, -1.83487f, -1.9707f, 8.84838f, -1.75389f, -2.09571f, 8.83222f, -1.83465f}},
    {1, false, false, {-0.341087f, -0.712111f, -0.613643f, 0.0f, 0.78997f, -0.570965f, 0.223488f, 0.0f, -0.509517f, -0.40853f, 0.757295f, 0.0f, -5.42046f, 7.38655f, -0.533417f, 1.0f},
     {-0.905666f, -0.407982f, -0.11541f, 0.0f, -0.217164f, 0.212574f, 0.952708f, 0.0f, -0.364154f, 0.887898f, -0.28112f, 0.0f, -2.84519f, 4.82421f, 3.72408f, 1.0f},
     {-0.318736f, 0.80045f, 0.507629f, 0.0f, -0.329944f, -0.595766f, 0.732257f, 0.0f, 0.888563f, 0.0659078f, 0.453996f, 0.0f, -12.0727f, -8.3286f, -20.0426f, 1.0f},
     {-3.65049f, 4.98986f, -4.83675f}, {0.865103f, 3.70259f, -3.02266f}, {-0.269567f, -66.3145f, 1.22899f, 2.17307f, 0.359603f},
     {-3.65049f, 5.33268f, -4.55784f, -3.65049f, 3.30442f, -2.76508f, -3.65049f, 6.67529f, -6.90842f, -3.65049f, 4.64703f, -5.11565f}},
    {2, false, false, {0.408055f, -0.625996f, 0.664545f, 0.0f, -0.912269f, -0.251323f, 0.323422f, 0.0f, -0.0354451f, -0.738218f, -0.67363f, 0.0f, 2.58389f, -1.38107f, -0.714098f, 1.0f},
     {0.150187f, 0.506002f, 0.849356f, 0.0f, -0.957202f, -0.14056f, 0.252996f, 0.0f, 0.247402f, -0.851002f, 0.463236f, 0.0f, 4.751f, -4.77134f, 2.49795f, 1.0f},
     {0.383015f, -0.455142f, 0.803832f, 0.0f, -0.918615f, -0.27923f, 0.279603f, 0.0f, 0.097195f, -0.845504f, -0.525049f, 0.0f, -18.2087f, 15.3442f, 25.7793f, 1.0f},
     {-0.962066f, 0.145587f, 1.04424f}, {-1.89853f, -2.66627f, 5.43359f}, {-6.48716f, 160.488f, 0.273391f, 1.15407f, 1.91032f},
     {-0.69153f, 0.145587f, 0.597505f, -0.692184f, 0.145587f, 1.20767f, -1.23195f, 0.145587f, 0.880798f, -1.2326f, 0.145587f, 1.49097f}},
    {3, false, false, {-0.398582f, 0.886952f, 0.233342f, 0.0f, -0.624075f, -0.0758566f, -0.777673f, 0.0f, -0.672059f, -0.455589f, 0.58376f, 0.0f, 2.00007f, -7.17357f, 2.07237f, 1.0f},
     {0.195765f, 0.748672f, -0.633377f, 0.0f, -0.383872f, 0.652838f, 0.653027f, 0.0f, 0.902396f, 0.115296f, 0.415197f, 0.0f, 4.18087f, -1.6004f, 4.24198f, 1.0f},
     {-0.0043818f, -0.00277018f, 0.999987f, 0.0f, 0.00090447f, 0.999996f, 0.00277417f, 0.0f, -0.99999f, 0.000916614f, -0.00437928f, 0.0f, -27.0869f, 29.2019f, 2.01184f, 1.0f},
     {4.34552f, 1.70077f, -0.0477226f}, {-8.02038f, -1.37854f, 4.30916f}, {-0.0901012f, 121.835f, 0.369901f, 2.24866f, 2.85944f},
     {3.95844f, 2.57352f, 0.407508f, 5.10228f, 2.04554f, -0.0652329f, 3.58875f, 1.35601f, -0.0302128f, 4.73259f, 0.828029f, -0.502953f}},
    {4, false, false, {-0.584547f, 0.79912f, -0.140402f, 0.0f, -0.433907f, -0.161673f, 0.886333f, 0.0f, 0.685587f, 0.579025f, 0.441249f, 0.0f, 5.31369f, 5.91155f, -5.95664f, 1.0f},
     {0.242838f, -0.969095f, 0.0434097f, 0.0f, -0.447052f, -0.151513f, -0.881583f, 0.0f, 0.860915f, 0.194676f, -0.470029f, 0.0f, 1.30399f, 2.8801f, -3.93369f, 1.0f},
     {-0.438109f, -0.714308f, 0.545733f, 0.0f, -0.00544958f, -0.604975f, -0.796225f, 0.0f, 0.898905f, -0.351807f, 0.261152f, 0.0f, -0.71046f, 13.7703f, -1.25745f, 1.0f},
     {3.66653f, 5.03555f, -14.366f}, {-1.29505f, -1.85259f, 0.984342f}, {-5.75208f, -81.9684f, 1.96595f, 2.62868f, 1.21171f},
     {5.7071f, 5.58544f, -13.2667f, 2.22365f, 9.99393f, -14.1679f, 5.10941f, 0.0771689f, -14.5641f, 1.62596f, 4.48566f, -15.4653f}},
    {5, false, false, {0.915648f, 0.211715f, 0.34171f, 0.0f, -0.40174f, 0.452548f, 0.796119f, 0.0f, 0.0139108f, -0.866243f, 0.499429f, 0.0f, 3.04222f, 5.24222f, 3.60564f, 1.0f},
     {0.0088496f, 0.972994f, -0.23066f, 0.0f, -0.00947302f, -0.230578f, -0.973008f, 0.0f, -0.999916f, 0.0107958f, 0.00717667f, 0.0f, 2.86023f, 2.74898f, 1.94597f, 1.0f},
     {0.0719233f, -0.957819f, -0.278225f, 0.0f, -0.979426f, -0.01509f, -0.20124f, 0.0f, 0.188553f, 0.286974f, -0.939198f, 0.0f, 26.7329f, 8.98153f, 4.83965f, 1.0f},
     {-2.1763f, 5.61253f, 1.92584f}, {1.80706f, 0.878246f, -3.8963f}, {2.01688f, 85.6178f, 2.07906f, 1.18013f, 2.56006f},
     {-1.61846f, 10.8746f, 1.35285f, -1.45254f, 5.28306f, -0.395269f, -2.90007f, 5.942f, 4.24695f, -2.73415f, 0.350417f, 2.49883f}},
    {6, false, false, {0.268433f, -0.690882f, 0.671286f, 0.0f, -0.940959f, -0.337263f, 0.029161f, 0.0f, 0.206253f, -0.639481f, -0.740624f, 0.0f, 0.542831f, -0.115494f, -0.496924f, 1.0f},
     {0.978719f, 0.203028f, -0.029795f, 0.0f, 0.174096f, -0.898415f, -0.403163f, 0.0f, -0.108622f, 0.389396f, -0.914643f, 0.0f, 3.69911f, 1.88337f, 4.76122f, 1.0f},
     {0.4854f, -0.24978f, -0.837853f, 0.0f, 0.752149f, 0.607852f, 0.254536f, 0.0f, 0.445712f, -0.753741f, 0.482923f, 0.0f, 13.8212f, -19.6904f, 16.8223f, 1.0f},
     {6.16411f, -0.810733f, 0.927275f}, {2.04496f, 4.04107f, 5.93803f}, {-0.825042f, 54.0421f, 0.586644f, 2.12068f, 1.96642f},
     {6.44401f, -0.104977f, 1.7958f, 6.50212f, -1.52931f, 1.40225f, 5.8261f, -0.0921612f, 0.452298f, 5.88421f, -1.51649f, 0.0587527f}},
    {7, false, false, {0.61857f, -0.539135f, 0.57158f, 0.0f, 0.453609f, -0.348951f, -0.820044f, 0.0f, 0.641568f, 0.766529f, 0.0287055f, 0.0f, -9.0855f, 2.73328f, -6.16007f, 1.0f},
     {-0.268663f, -0.627935f, 0.730423f, 0.0f, 0.522541f, -0.732036f, -0.437121f, 0.0f, 0.809179f, 0.264238f, 0.524793f, 0.0f, -4.58138f, -0.284145f, -2.73757f, 1.0f},
     {0.202019f, -0.818555f, 0.537733f, 0.0f, -0.941914f, -0.312799f, -0.122288f, 0.0f, 0.268302f, -0.481793f, -0.8342f, 0.0f, 5.40986f, -15.7292f, 24.1909f, 1.0f},
     {-3.12272f, 6.52909f, 1.68566f}, {-1.39979f, 5.38587f, 2.04328f}, {-5.6725f, 16.2795f, 0.881465f, 1.82651f, 2.88324f},
     {-2.71908f, 4.02446f, 1.53402f, -4.60802f, 6.25594f, 2.24367f, -1.63741f, 6.80224f, 1.12765f, -3.52635f, 9.03372f, 1.8373f}},
    {8, false, false, {-0.252495f, 0.0408174f, -0.966737f, 0.0f, 0.863737f, -0.44082f, -0.244205f, 0.0f, -0.436125f, -0.896667f, 0.0760491f, 0.0f, 5.66166f, 2.49566f, 5.40568f, 1.0f},
     {-0.386247f, 0.840866f, -0.379153f, 0.0f, -0.594027f, 0.0877052f, 0.79965f, 0.0f, 0.705653f, 0.534089f, 0.465621f, 0.0f, 3.18522f, -0.808981f, 3.1299f, 1.0f},
     {-0.425527f, -0.642461f, -0.637314f, 0.0f, 0.634172f, -0.714106f, 0.296444f, 0.0f, -0.645564f, -0.278022f, 0.711303f, 0.0f, 23.608f, -29.9432f, -23.5249f, 1.0f},
     {-2.73545f, 0.420856f, 6.42585f}, {0.50182f, -2.31369f, -3.48021f}, {6.61436f, -43.279f, 2.40479f, 2.75849f, 1.86827f},
     {0.571404f, 2.51248f, 4.2179f, -5.30383f, 6.29173f, 8.14073f, -0.167065f, -5.45002f, 4.71097f, -6.0423f, -1.67076f, 8.6338f}},
    {9, false, false, {-0.935806f, -0.0999306f, 0.338055f, 0.0f, -0.236648f, 0.888858f, -0.392339f, 0.0f, -0.261276f, -0.447153f, -0.855447f, 0.0f, -2.80139f, 6.51449f, 1.21082f, 1.0f},
     {-0.453905f, -0.621881f, 0.638149f, 0.0f, 0.109124f, -0.749582f, -0.652855f, 0.0f, 0.884343f, -0.226697f, 0.408101f, 0.0f, -2.40175f, 4.80981f, -0.036945f, 1.0f},
     {0.207871f, -0.958695f, -0.194147f, 0.0f, -0.962573f, -0.165201f, -0.214855f, 0.0f, 0.173907f, 0.231543f, -0.957154f, 0.0f, -12.4138f, 16.9024f, 19.6083f, 1.0f},
     {-8.66934f, -1.97948f, -0.198291f}, {6.00076f, 3.50924f, 3.31954f}, {-2.89536f, 38.8935f, 1.21285f, 2.00565f, 1.89079f},
     {-7.15926f, -1.37576f, 1.41854f, -9.10645f, 0.367267f, -0.666301f, -8.23223f, -4.32622f, 0.269719f, -10.1794f, -2.58319f, -1.81512f}},
    {0, true, true, {0.20283f, 0.943163f, -0.263254f, 0.0f, -0.673918f, -0.0605913f, -0.736317f, 0.0f, -0.710418f, 0.326759f, 0.623325f, 0.0f, 1.15879f, -3.7963f, 0.955955f, 1.0f},
     {0.543146f, 0.201831f, 0.81502f, 0.0f, -0.81556f, 0.357611f, 0.454947f, 0.0f, -0.199637f, -0.9118f, 0.35884f, 0.0f, 2.43473f, -3.81821f, 2.60399f, 1.0f},
     {-0.661102f, -0.185497f, -0.727004f, 0.0f, 0.63557f, -0.653401f, -0.411239f, 0.0f, -0.398742f, -0.733933f, 0.549861f, 0.0f, -27.8143f, -14.8546f, -2.66318f, 1.0f},
     {-5.18566f, -2.73869f, -2.11483f}, {-1.86119f, -0.37029f, 2.44575f}, {-0.253693f, 148.218f, 0.994409f, 1.29722f, 2.58532f},
     {-5.56049f, -2.12474f, -0.212416f, -4.25238f, -4.45633f, -2.67636f, -6.11894f, -1.02105f, -1.55331f, -4.81083f, -3.35264f, -4.01725f}},
    {1, true, true, {-0.694414f, -0.194632f, 0.692754f, 0.0f, 0.692206f, 0.0823143f, 0.716991f, 0.0f, -0.196573f, 0.977416f, 0.0775653f, 0.0f, -4.60381f, -0.195261f, 5.95535f, 1.0f},
     {-0.169507f, 0.608726f, -0.775061f, 0.0f, -0.397518f, -0.761859f, -0.511419f, 0.0f, -0.901802f, 0.221412f, 0.37112f, 0.0f, -3.03532f, -2.03551f, 3.30024f, 1.0f},
     {-0.257291f, 0.831333f, -0.492634f, 0.0f, 0.59197f, -0.267347f, -0.760327f, 0.0f, -0.763788f, -0.487249f, -0.423338f, 0.0f, 2.94572f, -0.139085f, -10.1558f, 1.0f},
     {-4.75903f, -1.81576f, 12.7592f}, {3.76042f, -0.625118f, -5.83044f}, {3.11638f, 172.327f, 2.49592f, 2.16349f, 0.3369f},
     {-4.75903f, 2.04449f, 12.936f, -4.75903f, 1.91547f, 11.7538f, -4.75903f, -5.54699f, 13.7645f, -4.75903f, -5.676f, 12.5823f}},
    {2, true, true, {-0.221684f, 0.275248f, -0.935465f, 0.0f, -0.63648f, -0.767635f, -0.0750353f, 0.0f, -0.738749f, 0.57877f, 0.345363f, 0.0f, 6.13166f, -0.352982f, 6.004f, 1.0f},
     {-0.169905f, -0.970849f, 0.169068f, 0.0f, -0.237266f, 0.206817f, 0.949174f, 0.0f, -0.956471f, 0.121156f, -0.265488f, 0.0f, 3.42063f, -2.80768f, 1.45737f, 1.0f},
     {0.742308f, 0.393045f, 0.542673f, 0.0f, 0.0323493f, -0.829966f, 0.556874f, 0.0f, 0.669277f, -0.395818f, -0.628806f, 0.0f, 7.3443f, -27.3862f, -23.5071f, 1.0f},
     {-3.49566f, -2.44112f, 3.73366f}, {3.0684f, 3.82092f, -0.929395f}, {1.40305f, -3.75129f, 2.34942f, 1.24775f, 0.356103f},
     {-2.44103f, -2.44112f, 1.85364f, -3.59217f, -2.44112f, 1.5802f, -3.39916f, -2.44112f, 5.88713f, -4.5503f, -2.44112f, 5.61368f}},
    {3, true, true, {0.575634f, 0.0135065f, 0.817596f, 0.0f, 0.778196f, 0.298f, -0.552817f, 0.0f, -0.25111f, 0.95447f, 0.161028f, 0.0f, 1.35419f, -6.1243f, 1.24115f, 1.0f},
     {-0.736342f, -0.30239f, 0.605277f, 0.0f, -0.251677f, 0.952794f, 0.169831f, 0.0f, -0.62806f, -0.0272805f, -0.777687f, 0.0f, 1.97296f, -3.48891f, 1.31346f, 1.0f},
     {-0.0992709f, -0.331431f, 0.938242f, 0.0f, -0.409593f, -0.845704f, -0.342079f, 0.0f, 0.906851f, -0.418256f, -0.0517978f, 0.0f, -21.9731f, -15.9348f, -7.72715f, 1.0f},
     {0.129072f, -10.6351f, -0.402177f}, {4.03731f, -2.83724f, -4.61106f}, {-3.65981f, 135.694f, 1.22715f, 1.1052f, 2.4301f},
     {-0.50888f, -12.3409f, 1.02932f, -0.530675f, -8.41751f, -0.517301f, 0.788819f, -12.8526f, -0.287054f, 0.767024f, -8.92923f, -1.83368f}},
    {4, true, true, {0.0782679f, -0.843997f, -0.530606f, 0.0f, 0.882738f, 0.306017f, -0.35655f, 0.0f, 0.463302f, -0.440479f, 0.768979f, 0.0f, -2.41162f, 7.32687f, -0.759814f, 1.0f},
     {-0.423188f, 0.275442f, -0.863159f, 0.0f, -0.804753f, -0.551966f, 0.218415f, 0.0f, -0.416274f, 0.787061f, 0.455248f, 0.0f, -4.70539f, 2.25007f, -4.46341f, 1.0f},
     {0.477491f, -0.611663f, -0.630769f, 0.0f, 0.0989285f, 0.750757f, -0.653128f, 0.0f, 0.873049f, 0.249462f, 0.418991f, 0.0f, 7.48785f, -8.7421f, -15.8989f, 1.0f},
     {-1.45564f, 9.12699f, -1.74436f}, {-3.35891f, -2.15716f, -1.0976f}, {4.92207f, 6.29684f, 1.50194f, 1.80512f, 2.27245f},
     {-2.31162f, 8.28777f, -4.58384f, -0.124122f, 6.57805f, -0.635499f, -2.78716f, 11.6759f, -2.85322f, -0.599666f, 9.9662f, 1.09512f}},
    {5, true, true, {-0.296653f, -0.78901f, 0.538014f, 0.0f, -0.873464f, 0.451933f, 0.181154f, 0.0f, -0.386079f, -0.416197f, -0.82324f, 0.0f, -4.75805f, -7.48542f, -7.12658f, 1.0f},
     {0.643399f, -0.0960762f, -0.759478f, 0.0f, -0.670535f, 0.407935f, -0.619655f, 0.0f, 0.369352f, 0.907942f, 0.198042f, 0.0f, -1.0449f, -4.03001f, -4.66834f, 1.0f},
     {-0.333917f, 0.312448f, 0.889312f, 0.0f, 0.241249f, -0.883712f, 0.401064f, 0.0f, 0.911207f, 0.348467f, 0.219709f, 0.0f, -4.28131f, -2.06559f, -24.0151f, 1.0f},
     {-8.3584f, -6.42553f, -8.15213f}, {-1.60806f, -4.49363f, 3.092f}, {-2.98126f, -95.3396f, 1.23099f, 0.289867f, 2.78866f},
     {-7.47224f, -4.38381f, -9.15299f, -9.28021f, -8.18508f, -6.73444f, -7.43658f, -4.66598f, -9.56982f, -9.24454f, -8.46725f, -7.15127f}},
    {6, true, true, {-0.169291f, -0.737187f, -0.654138f, 0.0f, -0.480945f, 0.641118f, -0.598046f, 0.0f, 0.860251f, 0.213361f, -0.463082f, 0.0f, 2.44739f, 2.1055f, 0.291803f, 1.0f},
     {-0.879147f, -0.0976979f, 0.466429f, 0.0f, 0.445655f, -0.515232f, 0.732071f, 0.0f, 0.168798f, 0.851464f, 0.496504f, 0.0f, -1.31032f, 4.37942f, 1.87714f, 1.0f},
     {-0.791916f, 0.244992f, 0.559328f, 0.0f, -0.0643564f, 0.877397f, -0.475428f, 0.0f, -0.60723f, -0.412495f, -0.679058f, 0.0f, -17.9387f, -28.5042f, -16.1717f, 1.0f},
     {-0.828857f, 5.70731f, -1.59379f}, {3.97178f, 1.04438f, 2.12579f}, {-4.71306f, -93.4081f, 1.69686f, 2.83335f, 2.00845f},
     {1.434f, 3.54674f, 0.858398f, -2.69507f, 2.21525f, -1.24089f, 1.03736f, 9.19937f, -1.94668f, -3.09171f, 7.86788f, -4.04597f}},
    {7, true, true, {-0.758076f, 0.65092f, -0.0403022f, 0.0f, -0.171495f, -0.258586f, -0.950643f, 0.0f, -0.629214f, -0.713748f, 0.307657f, 0.0f, -5.12826f, 8.68677f, -1.80968f, 1.0f},
     {-0.0897638f, -0.863031f, -0.497111f, 0.0f, 0.0536836f, -0.502593f, 0.862855f, 0.0f, -0.994515f, 0.0507665f, 0.0914453f, 0.0f, -0.69352f, 4.75432f, -4.93727f, 1.0f},
     {-0.0282323f, 0.893751f, 0.447673f, 0.0f, -0.870912f, 0.197823f, -0.449865f, 0.0f, -0.490628f, -0.402585f, 0.772793f, 0.0f, -25.7269f, 23.9275f, -0.530388f, 1.0f},
     {6.8631f, 11.4302f, -3.42287f}, {2.51968f, 2.97269f, 0.28794f}, {-6.28122f, -166.462f, 2.43048f, 0.702282f, 1.62416f},
     {9.84656f, 10.8722f, -3.23472f, 5.22534f, 13.9905f, -3.52616f, 8.50087f, 8.86998f, -3.31959f, 3.87964f, 11.9883f, -3.61102f}},
    {8, true, true, {0.855873f, -0.458729f, 0.238849f, 0.0f, 0.513219f, 0.696231f, -0.501865f, 0.0f, 0.0639264f, 0.552115f, 0.831314f, 0.0f, -1.48923f, 5.28779f, -6.69278f, 1.0f},
     {-0.682042f, 0.508713f, -0.525385f, 0.0f, -0.175333f, 0.583714f, 0.792803f, 0.0f, 0.709984f, 0.632843f, -0.308923f, 0.0f, -0.976425f, 0.313091f, -4.1564f, 1.0f},
     {-0.169582f, 0.132595f, -0.976555f, 0.0f, -0.975166f, -0.165811f, 0.146828f, 0.0f, -0.142455f, 0.977203f, 0.157421f, 0.0f, -0.807598f, 4.28532f, -7.40228f, 1.0f},
     {4.97401f, 1.57636f, -4.79894f}, {1.4636f, -5.8068f, -1.218f}, {-5.77311f, 98.0658f, 2.05762f, 1.07605f, 0.563478f},
     {4.77751f, 3.33233f, -4.76482f, 6.28407f, 2.74048f, -5.02644f, 3.66394f, 0.412234f, -4.57144f, 5.17051f, -0.179616f, -4.83306f}},
    {9, true, true, {-0.245606f, -0.214758f, 0.945281f, 0.0f, 0.864964f, 0.391682f, 0.313724f, 0.0f, -0.437624f, 0.894687f, 0.0895581f, 0.0f, -4.12932f, -4.3735f, -10.5099f, 1.0f},
     {0.0385849f, 0.900937f, 0.432231f, 0.0f, -0.894377f, 0.224047f, -0.38716f, 0.0f, -0.445647f, -0.371639f, 0.814422f, 0.0f, -4.18015f, -2.5515f, -4.15675f, 1.0f},
     {-0.680889f, 0.653732f, -0.33019f, 0.0f, -0.277177f, 0.187294f, 0.942387f, 0.0f, 0.677911f, 0.733182f, 0.0536733f, 0.0f, -24.0881f, -4.76532f, -11.1642f, 1.0f},
     {-8.33444f, 0.15649f, -3.72613f}, {-4.2582f, -0.466633f, -0.25241f}, {6.3667f, 82.0873f, 1.76788f, 0.949546f, 2.47381f},
     {-7.47422f, 2.81835f, -5.50001f, -8.1966f, -3.14083f, -4.01038f, -8.47229f, 3.45381f, -3.44188f, -9.19467f, -2.50537f, -1.95225f}},
};

TEST(PsbSimulator, SpriteCornersMatchTheClient) {
    for (const CornerCase& c : kCornerCases) {
        SCOPED_TRACE(c.mode);
        PsbParticle p;
        p.x = c.place[0]; p.y = c.place[1]; p.z = c.place[2];
        p.vx = c.velocity[0]; p.vy = c.velocity[1]; p.vz = c.velocity[2];
        p.rotation = c.numbers[0];
        p.mirrored = c.mirrored;
        PsbEmitterInfo info;
        info.rotation[0] = c.numbers[1];
        info.scale = {c.numbers[3], c.numbers[4], 0, 0};
        PsbCamera cam;
        for (int i = 0; i < 3; ++i) {
            cam.look[i] = c.camera[i];
            cam.up[i] = c.camera[4 + i];
            cam.right[i] = c.camera[8 + i];
            cam.place[i] = c.camera[12 + i];
        }
        float out[4][3];
        psb_sprite_corners(p, info, static_cast<ParticleMode>(c.mode), c.rectangle, c.numbers[2],
                           c.emitter, c.object, cam, out);
        for (int i = 0; i < 12; ++i) EXPECT_NEAR(out[i / 3][i % 3], c.corners[i], 2e-4f);
    }
}
