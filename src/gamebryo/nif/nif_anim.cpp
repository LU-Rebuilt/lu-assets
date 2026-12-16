#include "gamebryo/nif/nif_anim.h"

#include <cmath>
#include <string>

namespace lu::assets {

namespace {

// Locate the interval [i, i+1] containing t and its normalized position u.
// Precondition: keys.size() >= 2 and keys.front().time <= t <= keys.back().time.
template <class K>
size_t find_interval(const std::vector<K>& keys, float t, float& u) {
    size_t i = 0;
    while (i + 2 < keys.size() && t > keys[i + 1].time) ++i;
    const float span = keys[i + 1].time - keys[i].time;
    u = span > 0.0f ? (t - keys[i].time) / span : 0.0f;
    return i;
}

[[noreturn]] void unsupported(const char* what, uint32_t key_type) {
    throw NifError(std::string("NIF animation: ") + what + " key type " +
                   std::to_string(key_type) + " cannot be evaluated (not used in LU's files)");
}

float bezier(float u, float p, float dp, float q, float dq) {
    const float a = 3.0f * (q - p) - (dq + 2.0f * dp);
    const float b = dp + dq - 2.0f * (q - p);
    return p + (dp + (a + b * u) * u) * u;
}

float dot(const Quat& a, const Quat& b) { return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z; }

Quat slerp(const Quat& p, Quat q, float u) {
    float c = dot(p, q);
    if (c < 0.0f) {
        q = {-q.x, -q.y, -q.z, -q.w};
        c = -c;
    }
    float s0 = 1.0f - u, s1 = u;
    if (c < 0.9995f) {
        const float angle = std::acos(c);
        const float inv = 1.0f / std::sin(angle);
        s0 = std::sin((1.0f - u) * angle) * inv;
        s1 = std::sin(u * angle) * inv;
    }
    Quat r{s0 * p.x + s1 * q.x, s0 * p.y + s1 * q.y, s0 * p.z + s1 * q.z, s0 * p.w + s1 * q.w};
    const float len = std::sqrt(dot(r, r));
    if (len > 0.0f) {
        r.x /= len; r.y /= len; r.z /= len; r.w /= len;
    }
    return r;
}

} // namespace

float nif_sample_float_keys(const std::vector<NifKeyFloat>& keys, uint32_t key_type, float t,
                            float fallback) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().time) return keys.front().value;
    if (t >= keys.back().time) return keys.back().value;
    float u;
    const size_t i = find_interval(keys, t, u);
    const NifKeyFloat& a = keys[i];
    const NifKeyFloat& b = keys[i + 1];
    switch (key_type) {
    case 1: return a.value + (b.value - a.value) * u;
    case 2: return bezier(u, a.value, a.out_tangent, b.value, b.in_tangent);
    case 5: return u < 1.0f ? a.value : b.value;
    default: unsupported("float", key_type);
    }
}

Vec3 nif_sample_vec3_keys(const std::vector<NifKeyVec3>& keys, uint32_t key_type, float t,
                          const Vec3& fallback) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().time) return keys.front().value;
    if (t >= keys.back().time) return keys.back().value;
    float u;
    const size_t i = find_interval(keys, t, u);
    const NifKeyVec3& a = keys[i];
    const NifKeyVec3& b = keys[i + 1];
    switch (key_type) {
    case 1:
        return {a.value.x + (b.value.x - a.value.x) * u, a.value.y + (b.value.y - a.value.y) * u,
                a.value.z + (b.value.z - a.value.z) * u};
    case 2:
        return {bezier(u, a.value.x, a.out_tangent.x, b.value.x, b.in_tangent.x),
                bezier(u, a.value.y, a.out_tangent.y, b.value.y, b.in_tangent.y),
                bezier(u, a.value.z, a.out_tangent.z, b.value.z, b.in_tangent.z)};
    case 5: return u < 1.0f ? a.value : b.value;
    default: unsupported("vector", key_type);
    }
}

Quat nif_sample_rotation(const NifTransformData& data, float t, const Quat& fallback) {
    if (data.num_rotation_keys == 0) return fallback;
    if (data.rotation_key_type == 4) {
        const std::vector<NifKeyFloat>* axes[3] = {&data.euler_x_keys, &data.euler_y_keys,
                                                   &data.euler_z_keys};
        float s[3], c[3];
        for (int i = 0; i < 3; ++i) {
            const float angle = nif_sample_float_keys(*axes[i], data.euler_key_types[i], t, 0.0f);
            s[i] = std::sin(angle * 0.5f);
            c[i] = std::cos(angle * 0.5f);
        }
        // Rz * Ry * Rx, multiplied out (NiEulerRotKey::Interpolate).
        Quat q;
        q.w = c[2] * c[1] * c[0] + s[2] * s[1] * s[0];
        q.x = c[2] * c[1] * s[0] - s[2] * s[1] * c[0];
        q.y = c[2] * s[1] * c[0] + s[2] * c[1] * s[0];
        q.z = -c[2] * s[1] * s[0] + s[2] * c[1] * c[0];
        return q;
    }
    const auto& keys = data.rotation_keys;
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().time) return keys.front().value;
    if (t >= keys.back().time) return keys.back().value;
    if (data.rotation_key_type != 1) unsupported("rotation", data.rotation_key_type);
    float u;
    const size_t i = find_interval(keys, t, u);
    return slerp(keys[i].value, keys[i + 1].value, u);
}

Vec3 nif_sample_translation(const NifTransformData& data, float t, const Vec3& fallback) {
    return nif_sample_vec3_keys(data.translation_keys, data.translation_key_type, t, fallback);
}

float nif_sample_scale(const NifTransformData& data, float t, float fallback) {
    return nif_sample_float_keys(data.scale_keys, data.scale_key_type, t, fallback);
}

bool nif_has_rotation_keys(const NifTransformData& data) {
    return !data.rotation_keys.empty() || !data.euler_x_keys.empty() ||
           !data.euler_y_keys.empty() || !data.euler_z_keys.empty();
}

std::vector<float> nif_key_times(const NifTransformData& data) {
    std::vector<float> times;
    for (const auto& k : data.rotation_keys) times.push_back(k.time);
    for (const auto* axis : {&data.euler_x_keys, &data.euler_y_keys, &data.euler_z_keys})
        for (const auto& k : *axis) times.push_back(k.time);
    for (const auto& k : data.translation_keys) times.push_back(k.time);
    for (const auto& k : data.scale_keys) times.push_back(k.time);
    return times;
}

} // namespace lu::assets
