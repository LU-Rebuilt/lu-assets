#include "lego/lxfml/lxfml_corrections.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace lu::assets {

namespace {

using Version = std::array<uint32_t, 4>;

struct Renumbered { int32_t from, to; };

// 5.0, whatever set of bricks the file was made with
constexpr Renumbered kRenumbered5[] = {
    {30007, 4215},  {30104, 60169}, {32239, 6588},  {41070, 32008}, {45173, 42060}, {46212, 2454},
    {47577, 93565}, {52035, 89536}, {57722, 71986}, {59577, 57558}, {60677, 55676}, {60700, 6015},
    {61988, 53788}, {63021, 62699}, {63153, 61804}, {64871, 32278}, {82610, 4034},  {86209, 60601},
    {86210, 60603}, {88513, 53451}, {88701, 87777}, {89500, 85961},
};
// 4.0, only when the file says which set of bricks it was made with
constexpr Renumbered kRenumbered4[] = {{71842, 22667}, {46212, 2454}};

// For files of this set of bricks or an older one: a turn about X in degrees, then a move
struct Moved {
    int32_t design;
    Version last;
    float x, y, z, turn = 0;
};
constexpr Version k68{68, 0, 0, 0}, k279{279, 0, 0, 0};
constexpr Moved kMoved5[] = {
    {30249, k68, 0, 0, -0.4f},          {32059, k68, 0, 0, -0.4f},
    {6131, k279, 0, 0.367f, 0.097f, 15}, {30273, k279, 0, 0.96f, 0},   {87556, k279, 0, -0.054f, 0},
    {30124, k279, 0, 0.1285f, 0},       {30172, k279, 0, 0.193f, 0.05f, 9}, {30325, k279, 0, 0.263f, 0},
    {40238, k279, 0, 0.17f, 0},         {6088, k279, 0, 0.105f, 0},   {3896, k279, 0, 0.96f, 0},
    {30167, k279, 0, 0.239f, 0},        {30114, k279, 0, 0.174f, 0},  {30105, k279, 0, -0.11f, 0},
    {71966, k279, 0, 0.128f, 0},        {30138, k279, 0, 0.204f, 0},  {85945, k279, 0, 0.14f, 0.002f},
    {30408, k279, 0, 0.27f, 0},
};
// 4.0: these are for sets of bricks before the one named
struct MovedBefore { int32_t design; Version first_without; };
constexpr MovedBefore kMoved4[] = {{30363, {38, 0, 0, 0}}, {30499, {38, 0, 0, 0}}, {2460, {38, 3, 0, 0}}, {3788, {39, 0, 0, 0}}};
constexpr float kMove4 = -0.8f;  // along X

template <size_t N>
void renumber(int32_t& design, const Renumbered (&table)[N]) {
    for (const auto& r : table)
        if (r.from == design) { design = r.to; return; }
}

// Turns points about X (+Y towards +Z), moves them, then puts them where the bone is.
void place_inside(LxfmlBone& bone, float x, float y, float z, float turn) {
    const float angle = turn * 3.14159265358979323846f / 180.0f, c = std::cos(angle), s = std::sin(angle);
    if (!bone.has_transformation) {  // an axis and an angle, as the client turns it into a matrix
        float length = std::sqrt(bone.ax * bone.ax + bone.ay * bone.ay + bone.az * bone.az);
        if (length < 1e-8f) length = 1;
        const float ax = bone.ax / length, ay = bone.ay / length, az = bone.az / length;
        const float a = bone.angle * 3.14159265358979323846f / 180.0f, k = std::cos(a), q = std::sin(a), t = 1 - k;
        const float m[12] = {k + ax * ax * t,      ay * ax * t + az * q, az * ax * t - ay * q,
                             ax * ay * t - az * q, k + ay * ay * t,      az * ay * t + ax * q,
                             ax * az * t + ay * q, ay * az * t - ax * q, k + az * az * t,
                             bone.tx,              bone.ty,              bone.tz};
        std::copy(std::begin(m), std::end(m), bone.transform);
        bone.has_transformation = true;
    }
    const float offset[12] = {1, 0, 0, 0, c, s, 0, -s, c, x, y, z};
    float out[12];
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 3; ++col)
            out[row * 3 + col] = offset[row * 3] * bone.transform[col] + offset[row * 3 + 1] * bone.transform[3 + col] +
                                 offset[row * 3 + 2] * bone.transform[6 + col] + (row == 3 ? bone.transform[9 + col] : 0.0f);
    std::copy(std::begin(out), std::end(out), bone.transform);
}

} // namespace

std::array<uint32_t, 4> lxfml_brick_set(const LxfmlFile& file) {
    Version v{};
    size_t part = 0;
    for (char ch : file.meta.brick_set_version) {
        if (ch == '.') {
            if (++part == v.size()) break;
        } else if (ch >= '0' && ch <= '9' && v[part] < 100000000) {
            v[part] = v[part] * 10 + static_cast<uint32_t>(ch - '0');
        } else {
            break;
        }
    }
    return v;
}

LxfmlBrick lxfml_client_brick(const LxfmlFile& file, const LxfmlBrick& brick) {
    LxfmlBrick out = brick;
    const bool five = file.version_major == 5 && file.version_minor == 0, four = file.version_major == 4 && file.version_minor == 0;
    const Version set = lxfml_brick_set(file);
    const bool known = set[0] != 0;
    if (!five && !(four && known)) return out;

    for (auto& part : out.parts) {
        if (five) renumber(part.design_id, kRenumbered5);
        else renumber(part.design_id, kRenumbered4);
        if (!known || part.bones.empty()) continue;
        if (five) {
            for (const auto& m : kMoved5)
                if (m.design == part.design_id && set <= m.last) place_inside(part.bones[0], m.x, m.y, m.z, m.turn);
        } else {
            for (const auto& m : kMoved4)
                if (m.design == part.design_id && set < m.first_without) place_inside(part.bones[0], kMove4, 0, 0, 0);
        }
    }
    if (five) renumber(out.design_id, kRenumbered5);
    else renumber(out.design_id, kRenumbered4);
    return out;
}

} // namespace lu::assets
