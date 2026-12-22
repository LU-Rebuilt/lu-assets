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
//   sub_01098560  a sprite's corners
//   sub_010d2f40  child emitters
//
// PsbEmitter runs one emitter; PsbEffectSim runs a whole effect, with child emitters and
// fading by distance.

#include "forkparticle/psb/psb_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace lu::assets {

// Match client's ForkParticle constants from Ghidra RE
constexpr float PSB_SIZE_SCALE = 0.5f;       // DOUBLE_015fcc48
constexpr float PSB_DEG_TO_RAD = 3.14159265f / 180.0f;
constexpr float PSB_PI = 3.14159265f;

// Which way a sprite faces: the emitter instance's +0x20, set from the .psb's flags by
// sub_010cdbf0 when the effect's FACING is >= 0, and used by sub_01098560. Every mode draws a
// flat sprite. "Object" is what the effect is attached to.
enum class ParticleMode : int {
    Billboard = 0,      // faces the camera
    FacingX = 1,        // 0x8       faces +X, width along +Y
    FacingY = 2,        // 0x10      faces -Y (flat), width along +X
    FacingObjectX = 3,  // 0x20      faces -(the X parts of the object's axes), width along +Y
    FlatOnEmitter = 4,  // 0x40      faces the emitter's Y, width along its Z
    AwayFromEmitter = 5,// 0x80000   faces away from the emitter's place
    AlongVelocity = 6,  // 0x4000000 height along the velocity, turned to the camera
    Upright = 7,        // 0x800000  faces the camera's level direction, width along its right
    UprightY = 8,       // 0x1000000 the same, but always upright
    Upright2 = 9,       // 0x2000000 the same code as 7
};

inline ParticleMode decode_particle_mode(uint32_t flags) {
    if      (flags & 0x8)       return ParticleMode::FacingX;
    else if (flags & 0x10)      return ParticleMode::FacingY;
    else if (flags & 0x20)      return ParticleMode::FacingObjectX;
    else if (flags & 0x40)      return ParticleMode::FlatOnEmitter;
    else if (flags & 0x80000)   return ParticleMode::AwayFromEmitter;
    else if (flags & 0x4000000) return ParticleMode::AlongVelocity;
    else if (flags & 0x800000)  return ParticleMode::Upright;
    else if (flags & 0x1000000) return ParticleMode::UprightY;
    else if (flags & 0x2000000) return ParticleMode::Upright2;
    return ParticleMode::Billboard;
}

struct PsbParticle {
    uint32_t id = 0;                  // unique within its emitter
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
    bool mirrored = false;            // RSX: drawn with its width negated
    // Path followers only (flags & 0x100)
    float pathOffset[3] = {};         // distance from the path
    float pathSpin = 0;               // angle around it (flags & 0x400)
};

// The shared fixed step (sub_010d3260). advance() takes a frame's time in seconds. Every
// 1/60 s that passes is run as a step of only 1/120 s, so effects play at half the pace
// their files give. (That LU's own frame time is in real seconds was not traced.)
struct PsbClock {
    static constexpr float kStep = 1.0f / 60.0f;  // 0x0188c88c. Half of it: 0x0188c504
    float pending = 0.0f;
    int steps = 0;         // steps to run this frame; 0 = nothing moves
    float step = kStep * 0.5f;  // their length: a single step is run as two halves

    void advance(float seconds);
};

// One running emitter.
struct PsbEmitter {
    std::vector<PsbParticle> particles;
    bool loop = false;            // the effect file's LOOP
    bool dead = false;            // the track ended without LOOP: LU removes the emitter
    bool rsx = false;             // the effect file's RSX: half the particles are mirrored
    ParticleMode mode = ParticleMode::Billboard;  // decode_particle_mode() if FACING >= 0
    float emissionScale = 1.0f;   // multiplies the emission rate. Not in LU: for previews

    // The emitter's values now: the file's, or the animation track's.
    const PsbEmitterInfo& info(const PsbFile& psb) const {
        return trackInfo ? *trackInfo : static_cast<const PsbEmitterInfo&>(psb);
    }

    // Start again with no particles (sub_0109c760).
    void restart();

    // No more new particles; dead once the last is gone. PsbEffectSim also ends one that
    // has not been drawn for the longest lifetime.
    void stop() { stopping = true; }

    // One frame. transform: 4x4 column-major emitter matrix.
    void update(const PsbFile& psb, const float transform[16], const PsbClock& clock,
                std::mt19937& rng);

    bool stopping = false;
    float stoppingFor = 0.0f;     // seconds since it was last drawn; see PsbEffectSim
    std::vector<uint32_t> born;   // ids of the particles the last update() spawned
    std::vector<std::array<float, 3>> bornAt;  // and where
    uint32_t nextId = 1;
    std::optional<std::array<float, 3>> lastPlace;  // where it was at the last update()
    float carry = 0.0f;           // fraction of a particle not spawned yet
    float trackFrame = 0.0f;
    std::optional<PsbEmitterInfo> trackInfo;
    float pathAlong = 0.0f;       // flags & 0x200: how far along the path curve
    float pathAngle = 0.0f;       // flags & 0x400: angle around it
    std::optional<std::array<float, 3>> pathPlace;  // where that put the emitter

private:
    void move_on_path(const PsbFile& psb, const PsbEmitterInfo& now, float m[16], float dt);
};

// The emission volume a file uses: the low byte of 0xe8, or 12 (path) with flags & 0x8000.
int psb_emission_volume(const PsbEmitterInfo& file);

// The track's values at a frame number (sub_010a2920): the key's, or a blend of two keys
// for the fields the track's flags name.
PsbEmitterInfo psb_track_info(const PsbAnimTrack& track, float frame);

// Spawn a single particle (sub_01097c60). info: the emitter's values now. psb: the file,
// for its volume and path. moved: how far the emitter moved since the last update; particles
// with flags & 0x20000 go along with it.
PsbParticle psb_spawn_particle(const PsbFile& psb, const PsbEmitterInfo& info,
                               ParticleMode mode, const float transform[16], std::mt19937& rng,
                               const float moved[3] = nullptr);

// One physics step for one particle (sub_01093fc0). emitter: the emitter's position.
void psb_physics_step(PsbParticle& p, const PsbEmitterInfo& info, const float emitter[3],
                      float dt, std::mt19937& rng);

// Particle color at normalized age t (0 = birth, 1 = death). 3-phase lerp (FUN_0109bb30).
PsbColor psb_lerp_color(const PsbEmitterInfo& info, float t);

// Particle size at normalized age t, times 0.5.
float psb_lerp_size(const PsbParticle& p, const PsbEmitterInfo& info, float t);

// Emitter rotation to add to each particle's, in radians (*ROTATION, sub_01092450).
float psb_emitter_rotation(const PsbEmitterInfo& info, ParticleMode mode);

// Texture frame, out of `frames`, at the particle's shownAge.
int psb_texture_index(const PsbEmitterInfo& info, const PsbParticle& p, int frames);

// Fading with the distance to the camera (sub_010d3260). LU changes alpha once per drawn
// frame, whatever the frame rate.
struct PsbFade {
    float alpha = 1.0f;    // multiplies all four color channels
    bool away = false;     // too far or too near at the last update, or still fading back in

    // distance2: squared. dist and dmin: the effect's DIST and DMIN. False: beyond the limit
    // (1.25 DIST^2 + 10000), where LU neither draws nor updates the emitter.
    bool update(float distance2, float dist, float dmin);
};

// The camera, in world space. right = look x up.
struct PsbCamera {
    float look[3] = {0, 0, -1}, up[3] = {0, 1, 0}, right[3] = {1, 0, 0}, place[3] = {};
};

// Rectangles reach their corners; other sprites are diamonds, standing on a corner
// (frkPPropertyGetShape 0x007cead0).
bool psb_is_rectangle(const PsbEmitterInfo& file);

// A sprite's four corners (sub_01098560). size: psb_lerp_size(). emitter and object: 4x4
// column-major matrices, the emitter's in world space. The corners' texture coordinates are
// (u0,v0) (u0,v1) (u1,v0) (u1,v1); as a quad, draw them in the order 0 1 3 2.
void psb_sprite_corners(const PsbParticle& p, const PsbEmitterInfo& info, ParticleMode mode,
                        bool rectangle, float size, const float emitter[16],
                        const float object[16], const PsbCamera& camera, float out[4][3]);

// One emitter line of an effect.
struct PsbEffectSource {
    std::string name;              // EMITTERNAME; child emitters are found by it, any case
    const PsbFile* psb = nullptr;  // not owned; null when it has none
    std::array<float, 16> transform{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};  // column-major
    bool sub = false;              // SE: does not start with the effect, only as a child
    bool loop = false, rsx = false;
    ParticleMode mode = ParticleMode::Billboard;
    float dist = 250.0f, dmin = 0.0f;
};

// An effect that is playing. When an emitter's file has a reference asset, each particle it
// spawns starts a copy of the emitter that asset names. The copy sits on the particle, keeps
// its own rotation, and stops when the particle dies.
class PsbEffectSim {
public:
    struct Running {
        size_t source = 0;
        PsbEmitter emitter;
        PsbFade fade;
        bool visible = true;                 // false: beyond the distance limit
        std::array<float, 16> transform{};
        uint32_t id = 0, parent = 0;         // parent: the Running it was started by, or 0
        uint32_t particle = 0;               // the particle it sits on, or 0
    };

    std::vector<PsbEffectSource> sources;
    std::vector<Running> running;
    float emissionScale = 1.0f;              // as in PsbEmitter
    bool forceLoop = false;                  // for previews: every emitter loops

    void start();                            // from the beginning
    // One frame. camera: its place, or null for no fading.
    void update(const PsbClock& clock, const float* camera, std::mt19937& rng);

private:
    void add(size_t source, uint32_t parent, uint32_t particle, const float* place,
             const std::array<float, 3>* birthplace);
    uint32_t nextId_ = 1;
};

} // namespace lu::assets
