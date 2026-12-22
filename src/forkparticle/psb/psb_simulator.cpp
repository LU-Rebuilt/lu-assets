#include "forkparticle/psb/psb_simulator.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

namespace lu::assets {

namespace {

struct V3 { float x = 0, y = 0, z = 0; };

float rand01(std::mt19937& rng) {
    return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
}
float lerp(float a, float b, float t) { return a + (b - a) * t; }

V3 normalized(V3 v) {
    const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= 0.0f) return {};
    return {v.x / len, v.y / len, v.z / len};
}
V3 rotate(const float m[16], V3 v) {
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z, m[1] * v.x + m[5] * v.y + m[9] * v.z,
            m[2] * v.x + m[6] * v.y + m[10] * v.z};
}
V3 transform_point(const float m[16], V3 v) {
    const V3 r = rotate(m, v);
    return {r.x + m[12], r.y + m[13], r.z + m[14]};
}

// frkVec3 * the matrix sub_007c6c10 builds from three angles. sub_010a1c80 has the same
// matrix written out.
V3 rotate_euler(V3 v, float ax, float ay, float az) {
    const float cx = std::cos(ax), sx = std::sin(ax);
    const float cy = std::cos(ay), sy = std::sin(ay);
    const float cz = std::cos(az), sz = std::sin(az);
    return {v.x * (cy * cz) + v.y * (cx * sz + sx * sy * cz) + v.z * (sx * sz - cx * sy * cz),
            v.x * (-cy * sz) + v.y * (cx * cz - sx * sy * sz) + v.z * (sx * cz + cx * sy * sz),
            v.x * sy + v.y * (-sx * cy) + v.z * (cx * cy)};
}

// v * the axis-angle matrix of sub_007c6a80: a turn by -angle.
V3 rotate_axis(V3 v, V3 axis, float angle) {
    const V3 k = normalized(axis);
    const float c = std::cos(angle), s = -std::sin(angle);
    const float d = (k.x * v.x + k.y * v.y + k.z * v.z) * (1.0f - c);
    return {v.x * c + (k.y * v.z - k.z * v.y) * s + k.x * d,
            v.y * c + (k.z * v.x - k.x * v.z) * s + k.y * d,
            v.z * c + (k.x * v.y - k.y * v.x) * s + k.z * d};
}

// A random place around the path, in the XZ plane, between the two distances.
V3 path_offset(const PsbEmitterInfo& info, std::mt19937& rng) {
    const float angle = rand01(rng) * 6.282f;
    float dist = lerp(info.path_dist_min, info.path_dist_var, rand01(rng));
    if (static_cast<int>(dist * 100.0f) % 2 == 0) dist = -dist;
    return {std::sin(angle) * dist, 0.0f, std::cos(angle) * dist};
}

V3 at(const std::vector<std::array<float, 3>>& v, size_t i) {
    // LU reads segment i + 1, one past the end for the last point.
    if (i >= v.size()) return {};
    return {v[i][0], v[i][1], v[i][2]};
}

// sub_01097af0: a place in the emission volume, and a direction.
void emission_place(const PsbFile& psb, const PsbEmitterInfo& info, std::mt19937& rng,
                    V3& pos, V3& dir) {
    auto r = [&] { return rand01(rng); };
    const float w = info.plane_w, h = info.plane_h, d = info.plane_d;
    const float two_pi = 2.0f * PSB_PI;

    // Around +Y, with cone_radius the spread at a distance of 10.
    auto cone = [&] {
        const float a = r() * two_pi, q = r() * info.cone_radius;
        dir = normalized({q * std::cos(a), 10.0f, q * std::sin(a)});
    };
    auto ellipsoid = [&](float ew, float eh, float ed, float theta, float phi) {
        pos = {ew * std::sin(theta) * std::cos(phi), ed * std::cos(theta),
               eh * std::sin(theta) * std::sin(phi)};
        dir = normalized(pos);
    };

    const int volume = psb_emission_volume(psb);
    switch (volume) {
        case 0:    // box
        case 4:
            pos.x = (r() - 0.5f) * w;
            pos.z = (r() - 0.5f) * h;
            pos.y = (r() - 0.5f) * d;
            cone();
            break;
        case 1:    // ellipsoid surface
        case 5: {  // filled
            const bool fill = volume == 5;
            const float ew = fill ? r() * w : w, eh = fill ? r() * h : h, ed = fill ? r() * d : d;
            const float phi = r() * PSB_PI, theta = r() * two_pi;
            ellipsoid(ew, eh, ed, theta, phi);
            break;
        }
        case 2:    // cone surface, narrowing upwards
        case 6: {  // filled
            const bool fill = volume == 6;
            const float cw = fill ? r() * w : w, cd = fill ? r() * d : d, ch = fill ? r() * h : h;
            const float up = r(), a = r() * two_pi;
            pos = {cw * (1.0f - up) * std::cos(a), up * ch, cd * (1.0f - up) * std::sin(a)};
            cone();
            break;
        }
        case 3:    // cylinder surface
        case 7: {  // filled
            const bool fill = volume == 7;
            const float cw = fill ? r() * w : w, cd = fill ? r() * d : d, ch = fill ? r() * h : h;
            const float up = r(), a = r() * two_pi;
            pos = {cw * std::cos(a), up * ch, cd * std::sin(a)};
            dir = normalized(pos);
            break;
        }
        case 8:    // point
            cone();
            break;
        case 10:   // arc surface
        case 11: { // filled
            const bool fill = volume == 11;
            const float rx = fill ? r() * w : w, rz = fill ? r() * w : w, ry = fill ? r() * w : w;
            const float phi = r() * h * PSB_DEG_TO_RAD, theta = r() * d * PSB_DEG_TO_RAD;
            ellipsoid(rx, rz, ry, theta, phi);
            break;
        }
        case 12: { // along the path curve
            if (!(psb.path_flags & 3) || !psb.path_curve || psb.path_curve->points.empty()) break;
            const auto& path = *psb.path_curve;
            const size_t i = rng() % path.points.size();
            const float t = r();
            const V3 point = at(path.points, i), seg = at(path.segments, i + 1);
            V3 off;
            if (psb.path_flags & 1)
                off = rotate_euler(path_offset(info, rng), seg.y, seg.z, seg.x);
            pos = {off.x + point.x + seg.x * t, off.y + point.y + seg.y * t,
                   off.z + point.z + seg.z * t};
            dir = {0.0f, info.vel_min * 0.1f + (info.vel_var - info.vel_min) * r(), 0.0f};
            break;
        }
        default:   // LU's switch does nothing
            break;
    }
}

// A place on the curve: `along` counts points, its fraction is the way to the next one.
V3 on_curve(const PsbPathCurve& path, size_t i, float t) {
    const V3 point = at(path.points, i), seg = at(path.segments, i + 1);
    return {point.x + seg.x * t, point.y + seg.y * t, point.z + seg.z * t};
}

// sub_010a1c80: put a particle on the path curve, at the distance it has travelled.
void follow_path(PsbParticle& p, const PsbFile& psb, const PsbEmitterInfo& info,
                 const float m[16], float dt) {
    if (!(psb.path_flags & 3) || !psb.path_curve || psb.path_curve->points.empty()) return;
    const auto& path = *psb.path_curve;
    const float speed = std::sqrt(p.vx * p.vx + p.vy * p.vy + p.vz * p.vz);
    const V3 old{p.x, p.y, p.z};

    float along = path.length == 0.0f ? 0.0f : p.age * speed / path.length;
    if (along > 1.0f) along -= std::floor(along);
    along *= static_cast<float>(path.points.size());
    size_t i = static_cast<size_t>(std::max(along, 0.0f));
    const float t = along - static_cast<float>(i);
    if (i >= path.points.size()) i = 0;
    const V3 seg = at(path.segments, i + 1);
    V3 pos = on_curve(path, i, t);

    V3 off{p.pathOffset[0], p.pathOffset[1], p.pathOffset[2]};
    if (info.flags & 0x400) {  // turn around the path
        p.pathSpin += speed * dt;
        const float s = std::sin(p.pathSpin), c = std::cos(p.pathSpin);
        if (info.flags & 0x800) off = rotate_axis(off, seg, p.pathSpin);
        else if (info.flags & 0x1000) off = {0.0f, s * off.y, c * off.z};
        else if (info.flags & 0x2000) off = {s * off.x, 0.0f, c * off.z};
        else if (info.flags & 0x4000) off = {s * off.x, c * off.y, 0.0f};
        else off = {};
    } else {
        off = rotate_euler(off, seg.x, seg.y, seg.z);
    }
    pos = transform_point(m, {pos.x + off.x, pos.y + off.y, pos.z + off.z});
    p.x = pos.x; p.y = pos.y; p.z = pos.z;

    // The velocity turns to where it went, at the same speed.
    const V3 dir = normalized({pos.x - old.x, pos.y - old.y, pos.z - old.z});
    p.vx = dir.x * speed; p.vy = dir.y * speed; p.vz = dir.z * speed;
}

} // namespace

int psb_emission_volume(const PsbEmitterInfo& file) {
    return (file.flags & 0x8000) ? 12 : static_cast<int>(file.volume_type & 0xff);
}

PsbEmitterInfo psb_track_info(const PsbAnimTrack& track, float frame) {
    if (track.keys.empty()) return {};
    size_t i = 0;
    while (i + 2 < track.keys.size() &&
           static_cast<uint32_t>(std::max(frame, 0.0f)) >= track.keys[i + 1].frame)
        ++i;
    PsbEmitterInfo out = track.keys[i].info;
    if ((track.flags & 0xffff00) == 0 || i + 1 >= track.keys.size()) return out;

    const PsbEmitterInfo& a = track.keys[i].info;
    const PsbEmitterInfo& b = track.keys[i + 1].info;
    const float span = static_cast<float>(track.keys[i + 1].frame) - static_cast<float>(track.keys[i].frame);
    const float t = span > 0.0f ? (frame - static_cast<float>(track.keys[i].frame)) / span : 0.0f;
    auto mix = [&](uint32_t bit, auto... fields) {
        if (track.flags & bit) ((out.*fields = lerp(a.*fields, b.*fields, t)), ...);
    };
    using I = PsbEmitterInfo;
    mix(0x100, &I::cone_radius);
    mix(0x200, &I::gravity);
    mix(0x400, &I::plane_w, &I::plane_h, &I::plane_d);
    mix(0x800, &I::emit_rate);
    mix(0x1000, &I::life_min, &I::life_var);
    mix(0x2000, &I::rot_min, &I::rot_var);
    mix(0x4000, &I::drag);
    mix(0x8000, &I::max_particles);
    for (size_t k = 0; k < 3; ++k) {
        if (track.flags & 0x10000) out.rotation[k] = lerp(a.rotation[k], b.rotation[k], t);
        if (track.flags & 0x20000) out.scale[k] = lerp(a.scale[k], b.scale[k], t);
    }
    if (track.flags & 0x40000)
        out.tint = {lerp(a.tint.r, b.tint.r, t), lerp(a.tint.g, b.tint.g, t),
                    lerp(a.tint.b, b.tint.b, t), lerp(a.tint.a, b.tint.a, t)};
    return out;
}

PsbParticle psb_spawn_particle(const PsbFile& psb, const PsbEmitterInfo& info,
                               ParticleMode mode, const float m[16], std::mt19937& rng,
                               const float moved[3]) {
    PsbParticle p{};
    V3 pos, dir;
    emission_place(psb, info, rng, pos, dir);
    // The first physics steps add this move; LU takes it off once, before the matrix.
    if (moved && (info.flags & 0x20000)) pos = {pos.x - moved[0], pos.y - moved[1], pos.z - moved[2]};

    const float speed = lerp(info.vel_min, info.vel_var, rand01(rng));
    const V3 vel = rotate(m, {dir.x * speed, dir.y * speed, dir.z * speed});
    p.vx = vel.x; p.vy = vel.y; p.vz = vel.z;

    // Every "variation" is the other end of the range, not an amount to add.
    float spin = lerp(info.rot_min, info.rot_var, rand01(rng));
    if (info.flags & 0x400000) spin = -spin;                              // always negative
    else if (!(info.flags & 0x200000) && rand01(rng) >= 0.5f) spin = -spin;  // either way
    if (mode == ParticleMode::FacingY || mode == ParticleMode::AwayFromEmitter)
        spin = -spin;
    p.spinRate = p.rotation = spin;

    p.maxLife = lerp(info.life_min, info.life_var, rand01(rng));
    if (p.maxLife <= 0.0f) p.maxLife = -p.maxLife;

    p.sizeStart = lerp(info.iscale_var, info.initial_scale, rand01(rng));
    p.sizeMid = lerp(info.tscale_var, info.trans_scale, rand01(rng));
    p.sizeEnd = lerp(info.fscale_var, info.final_scale, rand01(rng));

    const V3 world = transform_point(m, pos);
    p.x = world.x; p.y = world.y; p.z = world.z;

    // A random texture (0x1), or a flipbook (0x2) with a random first frame (0x4).
    if ((info.flags & 1) || (info.flags & 6) == 6)
        p.texStartIdx = static_cast<int>(rand01(rng) * static_cast<float>(info.num_assets));

    if (info.flags & 0x100) {
        const V3 off = path_offset(info, rng);
        p.pathOffset[0] = off.x; p.pathOffset[1] = off.y; p.pathOffset[2] = off.z;
    }
    return p;
}

void psb_physics_step(PsbParticle& p, const PsbEmitterInfo& info, const float emitter[3],
                      float dt, std::mt19937& rng) {
    float ax = p.vx * info.drag, ay = p.vy * info.drag, az = p.vz * info.drag;
    for (const PsbForce& f : info.forces) {
        if (f.strength == 0.0f) continue;
        const float dx = f.position[0] - (p.x - emitter[0]);
        const float dy = f.position[1] - (p.y - emitter[1]);
        const float dz = f.position[2] - (p.z - emitter[2]);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > f.radius * f.radius || d2 == 0.0f) continue;
        if (f.type == 0.0f || f.type == 1.0f) {  // repel, attract
            const float k = (f.type == 0.0f ? -f.strength : f.strength) / d2;
            ax += dx * k; ay += dy * k; az += dz * k;
        } else if (f.type == 2.0f) {             // turbulence
            ax += (rand01(rng) * 2.0f - 1.0f) * f.strength;
            ay += (rand01(rng) * 2.0f - 1.0f) * f.strength;
            az += (rand01(rng) * 2.0f - 1.0f) * f.strength;
        }
    }
    p.vx += ax * dt; p.vy += ay * dt; p.vz += az * dt;
    const float mx = p.vx * dt, my = p.vy * dt, mz = p.vz * dt;
    p.vy += info.gravity * dt;  // after the move is worked out: it shows in the next step
    p.x += mx; p.y += my; p.z += mz;
}

void PsbClock::advance(float seconds) {
    pending += std::min(seconds, 5.0f);
    steps = 0;
    step = kStep * 0.5f;
    if (pending > kStep) {
        steps = static_cast<int>(pending / kStep);
        pending -= static_cast<float>(steps) * kStep;
    }
    if (steps == 1) {
        steps = 2;
        step = kStep * 0.25f;
    }
}

void PsbEmitter::restart() {
    particles.clear();
    born.clear();
    bornAt.clear();
    dead = stopping = false;
    stoppingFor = 0.0f;
    carry = 0.0f;
    trackFrame = 0.0f;
    trackInfo.reset();
    pathAlong = pathAngle = 0.0f;
}

// sub_0109c210
void PsbEmitter::move_on_path(const PsbFile& psb, const PsbEmitterInfo& now, float m[16], float dt) {
    if (!(now.flags & 0x200) || !(psb.path_flags & 3) || !psb.path_curve || psb.path_curve->points.empty()) return;
    const PsbPathCurve& path = *psb.path_curve;
    const float count = static_cast<float>(path.points.size());
    const float half = dt * 0.5f * now.path_speed;  // added before and after

    pathAlong += half;
    float along = pathAlong;
    if (!(psb.path_flags & 4)) {  // a distance; with 4 it counts points
        along = path.length == 0.0f ? 0.0f : along / path.length;
        if (along > 1.0f) along -= std::trunc(along);
        along *= count;
    }
    const float t = along - std::trunc(along);
    // The last point goes back to the first.
    const bool past = !(along >= 0.0f && along < count - 1.0f);
    const size_t i = past ? 0 : static_cast<size_t>(along);
    if (past && (psb.path_flags & 4)) pathAlong = 0.0f;

    V3 pos = on_curve(path, i, t);
    if (now.flags & 0x400) {  // circle the path
        const float r = now.path_dist_var, s = std::sin(pathAngle) * r, c = std::cos(pathAngle) * r;
        V3 off;
        if (now.flags & 0x800) off = rotate_axis({r, 0.0f, 0.0f}, at(path.segments, i + 1), pathAngle);
        else if (now.flags & 0x1000) off = {0.0f, s, c};
        else if (now.flags & 0x2000) off = {s, 0.0f, c};
        else if (now.flags & 0x4000) off = {s, c, 0.0f};
        pos = {pos.x + off.x, pos.y + off.y, pos.z + off.z};
        pathAngle += half;
    }
    // Only turned by the emitter's matrix: it replaces the emitter's own place.
    pos = rotate(m, pos);
    m[12] = pos.x; m[13] = pos.y; m[14] = pos.z;
    pathPlace = {pos.x, pos.y, pos.z};
    pathAlong += half;
}

void PsbEmitter::update(const PsbFile& psb, const float transform[16], const PsbClock& clock,
                        std::mt19937& rng) {
    born.clear();
    bornAt.clear();
    if (dead) return;
    float m[16];
    std::copy(transform, transform + 16, m);
    if (pathPlace) std::copy(pathPlace->begin(), pathPlace->end(), m + 12);
    const std::array<float, 3> place{m[12], m[13], m[14]};
    if (!lastPlace) lastPlace = place;

    if (psb.anim_track.empty() || psb.anim_track[0].keys.empty()) {
        trackInfo.reset();
    } else {
        // The track runs in plain time, without time_delta_mult.
        const PsbAnimTrack& track = psb.anim_track[0];
        trackFrame += static_cast<float>(clock.steps) * clock.step * track.fps;
        if (trackFrame >= static_cast<float>(track.keys.back().frame)) {
            const bool again = loop && !stopping;
            restart();
            dead = !again;
            if (dead) return;
        }
        trackInfo = psb_track_info(track, trackFrame);
    }
    if (clock.steps == 0) return;

    const PsbEmitterInfo& now = info(psb);
    // Since the last update; a path adds to it.
    float moved[3] = {place[0] - (*lastPlace)[0], place[1] - (*lastPlace)[1], place[2] - (*lastPlace)[2]};
    const bool goes_along = (now.flags & 0x20000) != 0;
    const float dt = clock.step * now.time_delta_mult;
    const bool follows_path = (now.flags & 0x100) != 0;

    for (int s = 1; s <= clock.steps; ++s) {
        const float wanted = stopping ? 0.0f : now.emit_rate * emissionScale * dt;
        int count = static_cast<int>(wanted);
        carry += wanted - static_cast<float>(count);
        if (carry >= 1.0f) { carry -= 1.0f; ++count; }
        count = std::min(count, static_cast<int>(now.max_particles) - static_cast<int>(particles.size()));
        for (int i = 0; i < count; ++i) {
            particles.push_back(psb_spawn_particle(psb, now, mode, m, rng, moved));
            particles.back().id = nextId++;
            born.push_back(particles.back().id);
            bornAt.push_back({particles.back().x, particles.back().y, particles.back().z});
            particles.back().mirrored = rsx && rand01(rng) < 0.5f;
        }
        move_on_path(psb, now, m, dt);
        for (int k = 0; k < 3; ++k) moved[k] = m[12 + k] - (*lastPlace)[k];

        if (s == clock.steps) break;  // the last step is the update below
        for (PsbParticle& p : particles) {
            p.age += dt;
            if (follows_path) follow_path(p, psb, now, m, dt);
            else p.rotation += p.spinRate * dt;
        }
    }

    std::erase_if(particles, [&](const PsbParticle& p) { return p.age + dt >= p.maxLife; });
    const float centre[3] = {m[12], m[13], m[14]};
    for (PsbParticle& p : particles) {
        p.rotation += p.spinRate * dt;
        p.shownAge = p.age;
        p.age += dt;
        if ((now.flags & 0x100000) && p.age + dt >= p.maxLife) p.age = 0.0f;  // immortal
        if (!follows_path)
            for (int s = 0; s < clock.steps; ++s) {
                psb_physics_step(p, now, centre, dt, rng);
                // LU adds the emitter's whole move in every step, not its share of it.
                if (goes_along) { p.x += moved[0]; p.y += moved[1]; p.z += moved[2]; }
            }
    }
    lastPlace = {m[12], m[13], m[14]};
    if (stopping && particles.empty()) dead = true;
}

bool PsbFade::update(float distance2, float dist, float dmin) {
    const float far2 = dist * dist, near2 = dmin * dmin;
    if (distance2 >= 1.25f * far2 + 10000.0f) return false;
    constexpr float kChange = 1.0f / 60.0f;
    if (distance2 > far2 || (near2 != 0.0f && distance2 < near2)) {
        away = true;
        alpha = std::max(alpha - kChange, 0.0f);
    } else if (away) {
        alpha = std::min(alpha + kChange, 1.0f);
        if (alpha == 1.0f) away = false;
    }
    return true;
}

void PsbEffectSim::add(size_t source, uint32_t parent, uint32_t particle, const float* place,
                       const std::array<float, 3>* birthplace) {
    const PsbEffectSource& s = sources[source];
    Running r;
    r.source = source;
    r.transform = s.transform;
    if (place) std::copy(place, place + 3, r.transform.begin() + 12);
    r.id = nextId_++;
    r.parent = parent;
    r.particle = particle;
    // Its first frame moves it from the particle's birthplace (sub_01092970).
    if (birthplace) r.emitter.lastPlace = *birthplace;
    r.emitter.rsx = s.rsx;
    r.emitter.mode = s.mode;
    running.push_back(std::move(r));
}

void PsbEffectSim::start() {
    running.clear();
    for (size_t i = 0; i < sources.size(); ++i)
        if (sources[i].psb && !sources[i].sub) add(i, 0, 0, nullptr, nullptr);
}

void PsbEffectSim::update(const PsbClock& clock, const float* camera, std::mt19937& rng) {
    // Starting a child adds to `running`; it first moves in the next frame.
    const size_t count = running.size();
    struct Start { size_t source; uint32_t parent, particle; float place[3]; std::array<float, 3> birthplace; };
    std::vector<Start> starts;

    for (size_t i = 0; i < count; ++i) {
        Running& r = running[i];
        const PsbEffectSource& s = sources[r.source];
        if (!s.psb) { r.emitter.dead = true; continue; }
        PsbEmitter& e = r.emitter;
        e.loop = s.loop || (forceLoop && !r.parent);
        e.emissionScale = emissionScale;
        if (e.dead) {
            if (!e.loop || e.stopping) continue;
            e.restart();
        }

        // A stopped emitter goes after life_max seconds without being drawn (0x010d3eb8);
        // drawing it sets the time back to 0 (0x010d4607).
        if (e.stopping) {
            e.stoppingFor += static_cast<float>(clock.steps) * clock.step;
            if (e.stoppingFor > e.info(*s.psb).life_var) {
                e.particles.clear();
                e.dead = true;
                continue;
            }
        }

        // Faded out: start over, or go (sub_0109c830).
        if (r.fade.away && r.fade.alpha == 0.0f) {
            if (e.stopping || (!s.psb->anim_track.empty() && !e.loop)) {
                e.particles.clear();
                e.dead = true;
                continue;
            }
            e.restart();
        }
        if (camera) {
            const float dx = camera[0] - r.transform[12], dy = camera[1] - r.transform[13],
                        dz = camera[2] - r.transform[14];
            r.visible = r.fade.update(dx * dx + dy * dy + dz * dz, s.dist, s.dmin);
            if (!r.visible) continue;
        }
        e.stoppingFor = 0.0f;
        e.update(*s.psb, r.transform.data(), clock, rng);

        if (e.born.empty() || s.psb->ref_assets.empty()) continue;
        // LU looks at the first reference asset only.
        const std::string want = s.psb->ref_assets[0].key_string();
        auto same = [&](const std::string& name) {
            return name.size() == want.size() && std::equal(name.begin(), name.end(), want.begin(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            });
        };
        const auto child = std::find_if(sources.begin(), sources.end(),
                                        [&](const PsbEffectSource& c) { return c.psb && same(c.name); });
        if (child == sources.end()) continue;
        for (const PsbParticle& p : e.particles) {
            const auto born = std::find(e.born.begin(), e.born.end(), p.id);
            if (born != e.born.end())
                starts.push_back({static_cast<size_t>(child - sources.begin()), r.id, p.id, {p.x, p.y, p.z},
                                  e.bornAt[static_cast<size_t>(born - e.born.begin())]});
        }
    }

    // Children sit on their particle, and stop when it is gone.
    std::map<uint32_t, const Running*> by_id;
    for (const Running& r : running) by_id[r.id] = &r;
    for (Running& r : running) {
        if (!r.particle) continue;
        const auto parent = by_id.find(r.parent);
        const PsbParticle* p = nullptr;
        if (parent != by_id.end())
            for (const PsbParticle& q : parent->second->emitter.particles)
                if (q.id == r.particle) p = &q;
        if (p) {
            r.transform[12] = p->x; r.transform[13] = p->y; r.transform[14] = p->z;
        } else {
            r.particle = 0;
            r.emitter.stop();
        }
    }
    std::erase_if(running, [&](const Running& r) {
        return r.emitter.dead && (r.parent || !(sources[r.source].loop || forceLoop));
    });
    for (const Start& s : starts) add(s.source, s.parent, s.particle, s.place, &s.birthplace);
}

// Client color interpolation: FUN_0109bb30 (legouniverse.exe)
PsbColor psb_lerp_color(const PsbEmitterInfo& psb, float t) {
    float cr1 = psb.color_ratio_1;
    float cr2 = psb.color_ratio_2;
    if (cr1 <= 0.0f) cr1 = 0.001f;
    if (cr2 <= cr1) cr2 = cr1 + 0.001f;

    auto mix = [&](const PsbColor& a, const PsbColor& b, float s) {
        return PsbColor{lerp(a.r, b.r, s) * psb.tint.r, lerp(a.g, b.g, s) * psb.tint.g,
                        lerp(a.b, b.b, s) * psb.tint.b, lerp(a.a, b.a, s) * psb.tint.a};
    };
    if (t < cr1) return mix(psb.initial_color, psb.trans_color_1, t / cr1);
    if (t < cr2) return mix(psb.trans_color_1, psb.trans_color_2, (t - cr1) / (cr2 - cr1));
    return mix(psb.trans_color_2, psb.final_color,
               std::min((t - cr2) / std::max(1.0f - cr2, 0.001f), 1.0f));
}

// Client size interpolation: FUN_0109bb30
float psb_lerp_size(const PsbParticle& p, const PsbEmitterInfo& psb, float t) {
    const float ratio = psb.scale_ratio;
    const float size = t < ratio
        ? lerp(p.sizeStart, p.sizeMid, t / ratio)
        : lerp(p.sizeMid, p.sizeEnd, ratio < 1.0f ? (t - ratio) / (1.0f - ratio) : 0.0f);
    return size * PSB_SIZE_SCALE;
}

float psb_emitter_rotation(const PsbEmitterInfo& info, ParticleMode mode) {
    const float angle = info.rotation[0] * PSB_DEG_TO_RAD;
    switch (mode) {
        case ParticleMode::Billboard:
        case ParticleMode::FacingX:
        case ParticleMode::FlatOnEmitter:
        case ParticleMode::UprightY:
            return -angle;
        default:
            return angle;
    }
}

bool psb_is_rectangle(const PsbEmitterInfo& file) {
    return (file.flags & 0x8000000) || ((file.volume_type >> 8) & 0xff) == 1;
}

void psb_sprite_corners(const PsbParticle& p, const PsbEmitterInfo& info, ParticleMode mode,
                        bool rectangle, float size, const float m[16], const float object[16],
                        const PsbCamera& cam, float out[4][3]) {
    auto cross = [](V3 a, V3 b) {
        return V3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    const V3 look{cam.look[0], cam.look[1], cam.look[2]};
    const V3 up{cam.up[0], cam.up[1], cam.up[2]};
    const V3 emitter_y{m[4], m[5], m[6]}, emitter_z{m[8], m[9], m[10]};

    V3 n, w;  // the way it faces, and along its width
    switch (mode) {
        case ParticleMode::Billboard:
            n = normalized({cam.place[0] - p.x, cam.place[1] - p.y, cam.place[2] - p.z});
            w = normalized(cross(up, n));
            break;
        case ParticleMode::FacingX: n = {1, 0, 0}; w = {0, 1, 0}; break;
        case ParticleMode::FacingY: n = {0, -1, 0}; w = {1, 0, 0}; break;
        case ParticleMode::FacingObjectX:
            // LU keeps this matrix the other way round from the emitter's, and takes its
            // first row: the X parts of the object's axes, not its X axis.
            n = {-object[0], -object[4], -object[8]};
            w = {0, 1, 0};
            break;
        case ParticleMode::FlatOnEmitter: n = emitter_y; w = emitter_z; break;
        case ParticleMode::AwayFromEmitter:
            n = normalized({p.x - m[12], p.y - m[13], p.z - m[14]});
            w = normalized(cross(emitter_z, n));
            break;
        case ParticleMode::AlongVelocity: {
            // Not normalized: it gets narrower as it flies towards the camera.
            const V3 v = normalized({p.vx, p.vy, p.vz});
            w = cross(v, look);
            n = cross(w, v);
            break;
        }
        case ParticleMode::Upright:
        case ParticleMode::Upright2:
            n = normalized({-look.x, 0, -look.z});
            w = {cam.right[0], cam.right[1], cam.right[2]};
            break;
        case ParticleMode::UprightY:
            n = normalized({-look.x, 0, -look.z});
            w = normalized(cross({0, 1, 0}, n));
            break;
    }

    // Turn the width around the way it faces. LU uses this full form, and it matters: the two
    // are not always at right angles or of length 1.
    const float a = p.rotation + psb_emitter_rotation(info, mode);
    const float c = std::cos(a), s = std::sin(a);
    const V3 side = cross(n, w);
    const float along = (n.x * w.x + n.y * w.y + n.z * w.z) * (1.0f - c);
    const V3 turned{w.x * c - side.x * s + n.x * along, w.y * c - side.y * s + n.y * along,
                    w.z * c - side.z * s + n.z * along};
    // Then the height is squared up to unit length, and the width follows from it.
    const V3 hh = normalized(cross(n, turned));
    const V3 ww = cross(hh, n);
    const float half_w = size * info.scale[0] * (p.mirrored ? -1.0f : 1.0f);
    const float half_h = size * info.scale[1];

    static constexpr float kRectangle[4][2] = {{-0.7071f, 0.7071f}, {-0.7071f, -0.7071f},
                                               {0.7071f, 0.7071f}, {0.7071f, -0.7071f}};
    static constexpr float kDiamond[4][2] = {{0, 1}, {-1, 0}, {1, 0}, {0, -1}};
    for (int i = 0; i < 4; ++i) {
        const float x = (rectangle ? kRectangle : kDiamond)[i][0];
        const float y = (rectangle ? kRectangle : kDiamond)[i][1];
        out[i][0] = p.x + ww.x * x * half_w + hh.x * y * half_h;
        out[i][1] = p.y + ww.y * x * half_w + hh.y * y * half_h;
        out[i][2] = p.z + ww.z * x * half_w + hh.z * y * half_h;
    }
}

// Client texture animation: FUN_0109bb30
int psb_texture_index(const PsbEmitterInfo& info, const PsbParticle& p, int frames) {
    if (frames <= 1) return 0;
    int frame = p.texStartIdx;
    if ((info.flags & 3) == 2) {  // a flipbook; 0x1 overrules it
        frame += static_cast<int>(info.anim_speed * p.shownAge);
        if (info.flags & 0x40000) return std::clamp(frame, 0, frames - 1);  // plays once
    }
    return std::max(frame, 0) % frames;
}

} // namespace lu::assets
