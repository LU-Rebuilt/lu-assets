#pragma once
// psb_simulator.h — what LEGO Universe does with a .psb at run time.
//
// Read from the 1.10.64 client; README.md in this folder ("Frame order", "Emitter start and
// end", "Emission volumes", "Path followers") has the full description.
//   sub_010d3260  every emitter, once a frame: the fixed step
//   sub_010a2920  the animation track
//   sub_010d2f90  spawning
//   sub_01097c60  a new particle; sub_01097af0 its place and direction
//   sub_0109bb30  the per-particle update; sub_01093fc0 its physics
//   sub_010a1c80  particles that follow the path curve
//
// Not covered: child emitters (reference assets), RSX mirroring and distance fading.

#include "forkparticle/psb/psb_types.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace lu::assets {

// Match client's ForkParticle constants from Ghidra RE
constexpr float PSB_SIZE_SCALE = 0.5f;       // DOUBLE_015fcc48
constexpr float PSB_DEG_TO_RAD = 3.14159265f / 180.0f;
constexpr float PSB_PI = 3.14159265f;

// Particle rendering mode — decoded from PSB flags (PSB+0x68) by FUN_010cdbf0.
// This is NOT the same as blend_mode (EBLENDMODE at PSB+0x10C).
//
// RE SOURCE: FUN_010cdbf0 (legouniverse.exe), RenderParticleDLL.dll,
//            GeomObjectDLL.dll (.PAX DirectX mesh loading)
//
// Modes 0-5: Sprite-based (billboard quads rendered by RenderParticleDLL.dll)
// Modes 6-9: Model-based (3D meshes in .PAX format rendered by GeomObjectDLL.dll)
//
// Billboard modes (0,1,3,4): camera-facing quad with per-particle rotation.
//   Modes 1,4,8 negate the emitter's initial rotation (PSB+0x98) — FUN_01092450.
//
// Velocity-aligned modes (2,5): quad stretches along velocity direction to
//   create streak/spark effects. Spin is negated — FUN_01097c60.
//   Mode 5 is often paired with flags & 0x100 which skips drag/forces.
//
// Model modes (6-9): each particle renders a DirectX .x mesh (.PAX file)
//   instead of a billboard quad. Loaded by GeomObjectDLL.dll.
enum class ParticleMode : int {
    Billboard = 0,          // Camera-facing billboard (default)
    BillboardNeg = 1,       // Camera-facing, negated initial rotation
    VelocityStreak = 2,     // Quad stretched along velocity direction (sparks, streaks)
    BillboardAlt = 3,       // Billboard variant
    BillboardNeg2 = 4,      // Camera-facing, negated initial rotation
    VelocityStreakNoDrag = 5,// Velocity-aligned, often skips drag (flags & 0x100)
    Model1 = 6,             // 3D mesh particle (GeomObjectDLL, .PAX format)
    Model2 = 7,             // 3D mesh variant
    Model3 = 8,             // 3D mesh, negated rotation
    Model4 = 9,             // 3D mesh variant
};

// Decode particle rendering mode from PSB flags — matches FUN_010cdbf0
inline ParticleMode decode_particle_mode(uint32_t flags) {
    if      (flags & 0x8)       return ParticleMode::BillboardNeg;
    else if (flags & 0x10)      return ParticleMode::VelocityStreak;
    else if (flags & 0x20)      return ParticleMode::BillboardAlt;
    else if (flags & 0x40)      return ParticleMode::BillboardNeg2;
    else if (flags & 0x80000)   return ParticleMode::VelocityStreakNoDrag;
    else if (flags & 0x4000000) return ParticleMode::Model1;
    else if (flags & 0x800000)  return ParticleMode::Model2;
    else if (flags & 0x1000000) return ParticleMode::Model3;
    else if (flags & 0x2000000) return ParticleMode::Model4;
    return ParticleMode::Billboard;
}

struct PsbParticle {
    float x = 0, y = 0, z = 0;       // position
    float vx = 0, vy = 0, vz = 0;    // velocity
    float age = 0;                    // elapsed time since birth (increases)
    float maxLife = 0;                // lifetime at death
    float shownAge = 0;               // the age its size, colour and frame are drawn for: LU
                                      // works those out before it advances the age
    float rotation = 0;               // current rotation angle (radians). Starts at spinRate
    float spinRate = 0;               // radians/s: *PROTMIN / *PROTVAR are used as they are
    // Per-particle randomized sizes (client: FUN_01097c60)
    float sizeStart = 0;              // lerp(iscale_var, initial_scale, random)
    float sizeMid = 0;                // lerp(tscale_var, trans_scale, random)
    float sizeEnd = 0;                // lerp(fscale_var, final_scale, random)
    int texStartIdx = 0;              // first texture frame
    // Path followers only (flags & 0x100)
    float pathOffset[3] = {};         // distance from the path
    float pathSpin = 0;               // angle around it (flags & 0x400)
};

// The shared fixed step (sub_010d3260). advance() takes a frame's time in seconds.
struct PsbClock {
    static constexpr float kStep = 1.0f / 60.0f;  // 0x0188c88c
    float pending = 0.0f;
    int steps = 0;         // steps to run this frame; 0 = nothing moves
    float step = kStep;    // their length: one whole step is run as two halves

    void advance(float seconds);
};

// One running emitter.
struct PsbEmitter {
    std::vector<PsbParticle> particles;
    bool loop = false;            // the effect file's LOOP
    bool dead = false;            // the track ended without LOOP: LU removes the emitter
    float emissionScale = 1.0f;   // multiplies the emission rate. Not in LU: for previews

    // The emitter's values now: the file's, or the animation track's.
    const PsbEmitterInfo& info(const PsbFile& psb) const {
        return trackInfo ? *trackInfo : static_cast<const PsbEmitterInfo&>(psb);
    }

    // Start again with no particles (sub_0109c760).
    void restart();

    // One frame. transform: 4x4 column-major emitter matrix.
    void update(const PsbFile& psb, const float transform[16], const PsbClock& clock,
                std::mt19937& rng);

    float carry = 0.0f;           // fraction of a particle not spawned yet
    float trackFrame = 0.0f;
    std::optional<PsbEmitterInfo> trackInfo;
};

// The emission volume a file uses: the low byte of 0xe8, or 12 (path) with flags & 0x8000.
int psb_emission_volume(const PsbEmitterInfo& file);

// The track's values at a frame number (sub_010a2920): the key's, or a blend of two keys
// for the fields the track's flags name.
PsbEmitterInfo psb_track_info(const PsbAnimTrack& track, float frame);

// Spawn a single particle (sub_01097c60). info: the emitter's values now. psb: the file,
// for its volume and path.
PsbParticle psb_spawn_particle(const PsbFile& psb, const PsbEmitterInfo& info,
                               const float transform[16], std::mt19937& rng);

// One physics step for one particle (sub_01093fc0). emitter: the emitter's position.
void psb_physics_step(PsbParticle& p, const PsbEmitterInfo& info, const float emitter[3],
                      float dt, std::mt19937& rng);

// Particle color at normalized age t (0 = birth, 1 = death). 3-phase lerp (FUN_0109bb30).
PsbColor psb_lerp_color(const PsbEmitterInfo& info, float t);

// Particle size at normalized age t, times 0.5. A sprite reaches this times info.scale[0]
// to each side, and times info.scale[1] up and down (sub_01098560, sub_01092450).
float psb_lerp_size(const PsbParticle& p, const PsbEmitterInfo& info, float t);

// Emitter rotation to add to each particle's, in radians (*ROTATION, sub_01092450).
float psb_emitter_rotation(const PsbEmitterInfo& info);

// Texture frame, out of `frames`, at the particle's shownAge.
int psb_texture_index(const PsbEmitterInfo& info, const PsbParticle& p, int frames);

} // namespace lu::assets
