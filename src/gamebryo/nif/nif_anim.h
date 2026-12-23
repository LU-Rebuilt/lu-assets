#pragma once
#include "gamebryo/nif/nif_types.h"

#include <cstdint>
#include <vector>

namespace lu::assets {

// ============================================================================
// Keyframe evaluation for NiTransformData / NiFloatData, as Gamebryo does it.
// ============================================================================
//
// Semantics follow the Gamebryo animation key classes (NiAnimation in the SDK):
//   - Outside the key range the first or last key's value is used here. The game does not hold
//     it, but no .kf of 1.10.64 is played there.
//   - Between two keys the time is normalized to u in [0, 1] over that interval.
//   - LINEAR (1): lerp for floats and vectors; slerp along the shorter arc for
//     quaternions (NiRotKey::FillDerivedVals flips a key whose dot product with
//     the previous one is negative).
//   - QUADRATIC (2) floats and vectors: the cubic Hermite curve through the two
//     values with slopes key0.out_tangent and key1.in_tangent, in units of the
//     normalized interval (NiInterpScalar::Bezier, NiBezPosKey):
//         A = 3(Q - P) - (dQ + 2 dP),  B = dP + dQ - 2(Q - P),
//         value = P + (dP + (A + B u) u) u
//   - CONST (5): key0's value until the next key's time (NiStepFloatKey).
//   - XYZ_ROTATION (4): each axis is a float key group, evaluated as above and
//     composed as Rz * Ry * Rx (NiEulerRotKey::Interpolate). An axis with no
//     keys contributes 0.
// QUADRATIC (squad) and TBC rotations and TBC floats/vectors do not occur in LU's
// files; evaluating them throws NifError.

// Evaluate a float key group of the given key type at time t. Returns `fallback`
// when there are no keys.
float nif_sample_float_keys(const std::vector<NifKeyFloat>& keys, uint32_t key_type, float t,
                            float fallback);

// Evaluate a vector key group (translations) at time t.
Vec3 nif_sample_vec3_keys(const std::vector<NifKeyVec3>& keys, uint32_t key_type, float t,
                          const Vec3& fallback);

// Evaluate the rotation of a NiTransformData (quaternion or XYZ keys) at time t.
Quat nif_sample_rotation(const NifTransformData& data, float t, const Quat& fallback);

// Convenience: translation and scale channels of a NiTransformData.
Vec3 nif_sample_translation(const NifTransformData& data, float t, const Vec3& fallback);
float nif_sample_scale(const NifTransformData& data, float t, float fallback);

// True if the NiTransformData has rotation keys of either kind.
bool nif_has_rotation_keys(const NifTransformData& data);

// Every key time in the transform data's channels (rotation, including each XYZ
// axis, translation, scale), unsorted and possibly repeated.
std::vector<float> nif_key_times(const NifTransformData& data);

} // namespace lu::assets
