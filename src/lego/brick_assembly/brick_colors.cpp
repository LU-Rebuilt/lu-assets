#include "lego/brick_assembly/brick_colors.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace lu::assets {

namespace {

using T = BrickMaterialType;

// Sorted by ID. Names are from the CDClient's BrickColors table, where it has the color.
constexpr BrickMaterial kMaterials[] = {
    {1, 244, 244, 244, 255, T::Plastic},  // White
    {2, 138, 146, 141, 255, T::Plastic},
    {3, 255, 214, 127, 255, T::Plastic},
    {4, 242, 112, 94, 255, T::Plastic},
    {5, 217, 187, 123, 255, T::Plastic},  // Brick Yellow
    {6, 173, 217, 168, 255, T::Plastic},
    {7, 255, 133, 0, 255, T::Plastic},
    {8, 140, 0, 255, 255, T::Plastic},
    {9, 246, 169, 187, 255, T::Plastic},
    {10, 255, 255, 189, 150, T::Plastic},
    {11, 171, 217, 255, 255, T::Plastic},
    {12, 216, 109, 44, 255, T::Plastic},
    {13, 255, 128, 20, 255, T::Plastic},
    {14, 120, 252, 120, 255, T::Plastic},
    {15, 255, 242, 48, 255, T::Plastic},
    {16, 255, 135, 156, 255, T::Plastic},
    {17, 255, 148, 148, 255, T::Plastic},
    {18, 214, 114, 64, 255, T::Plastic},  // Nougat
    {19, 207, 138, 71, 255, T::Plastic},
    {20, 233, 233, 233, 150, T::Plastic},  // Nature (transparent)
    {21, 222, 0, 13, 255, T::Plastic},  // Bright Red
    {22, 208, 80, 152, 255, T::Plastic},
    {23, 0, 87, 168, 255, T::Plastic},  // Bright Blue
    {24, 254, 196, 0, 255, T::Plastic},  // Bright yellow
    {25, 84, 51, 36, 255, T::Plastic},
    {26, 50, 50, 50, 255, T::Plastic},  // Black
    {27, 84, 89, 85, 255, T::Plastic},
    {28, 0, 123, 40, 255, T::Plastic},  // Dark green
    {29, 127, 196, 117, 255, T::Plastic},
    {36, 253, 195, 131, 255, T::Plastic},
    {37, 0, 150, 36, 255, T::Plastic},  // Bright green
    {38, 168, 61, 21, 255, T::Plastic},  // Dark orange
    {39, 175, 190, 214, 255, T::Plastic},
    {40, 238, 238, 238, 150, T::Plastic},  // Transparent
    {41, 224, 42, 41, 150, T::Plastic},  // Transparent Red
    {42, 182, 224, 239, 150, T::Plastic},  // Transparent Light blue
    {43, 80, 177, 232, 150, T::Plastic},  // Transparent Blue
    {44, 249, 239, 105, 150, T::Plastic},  // Transparent Yellow
    {45, 151, 203, 217, 255, T::Plastic},
    {47, 231, 102, 72, 150, T::Plastic},  // Transparent Fluorescent Reddish orange
    {48, 99, 178, 110, 150, T::Plastic},  // Transparent Green
    {49, 250, 237, 91, 150, T::Plastic},  // Transparent Fluorescent Green
    {50, 229, 223, 211, 255, T::Plastic},
    {100, 249, 183, 165, 255, T::Plastic},
    {101, 240, 109, 97, 255, T::Plastic},
    {102, 71, 140, 198, 255, T::Plastic},  // Medium blue
    {103, 188, 180, 165, 255, T::Plastic},
    {104, 103, 31, 129, 255, T::Plastic},
    {105, 245, 134, 36, 255, T::Plastic},
    {106, 231, 99, 24, 255, T::Plastic},  // Bright orange
    {107, 6, 157, 159, 255, T::Plastic},
    {108, 86, 71, 47, 255, T::Plastic},
    {109, 0, 20, 20, 255, T::Plastic},
    {110, 38, 70, 154, 255, T::Plastic},
    {111, 189, 173, 162, 150, T::Plastic},  // Transparent Brown
    {112, 72, 97, 172, 255, T::Plastic},
    {113, 238, 157, 195, 150, T::Plastic},  // Transparent Medium reddish violet
    {114, 254, 0, 254, 150, T::Plastic},
    {115, 183, 212, 37, 255, T::Plastic},
    {116, 0, 170, 164, 255, T::Plastic},
    {117, 247, 247, 247, 150, T::Plastic},
    {118, 156, 214, 204, 255, T::Plastic},
    {119, 149, 185, 11, 255, T::Plastic},  // Bright yellowish green
    {120, 216, 228, 141, 255, T::Plastic},  // Light yellowish green
    {121, 248, 154, 57, 255, T::Plastic},
    {122, 254, 203, 152, 255, T::Plastic},
    {123, 238, 84, 52, 255, T::Plastic},
    {124, 156, 0, 107, 255, T::Plastic},  // Bright reddish violet
    {125, 249, 167, 119, 255, T::Plastic},
    {126, 156, 149, 199, 150, T::Plastic},  // Transparent Bright bluish violet
    {127, 222, 172, 102, 255, T::Plastic},
    {128, 173, 97, 64, 255, T::Plastic},
    {129, 67, 84, 147, 255, T::Glitter},
    {131, 141, 148, 150, 255, T::Plastic},  // Silver plastic
    {133, 239, 88, 40, 255, T::Plastic},
    {134, 205, 221, 52, 255, T::Plastic},
    {135, 94, 116, 140, 255, T::Plastic},  // Sand blue
    {136, 117, 101, 125, 255, T::Plastic},
    {137, 244, 129, 71, 255, T::Plastic},
    {138, 141, 116, 82, 255, T::Plastic},  // Sand yellow
    {139, 116, 73, 48, 255, T::Plastic},  // Copper
    {140, 0, 37, 65, 255, T::Plastic},  // Earth blue
    {141, 0, 52, 22, 255, T::Plastic},  // Earth green
    {143, 206, 227, 246, 150, T::Plastic},  // Transparent Fluorescent Blue
    {145, 91, 117, 144, 255, T::Steel},
    {146, 129, 117, 144, 255, T::Steel},
    {147, 131, 114, 79, 255, T::Steel},
    {148, 73, 63, 59, 255, T::Steel},  // Dark grey metallic
    {149, 10, 19, 39, 255, T::Steel},
    {150, 152, 155, 153, 255, T::Steel},
    {151, 95, 130, 101, 255, T::Plastic},  // Sand green
    {153, 136, 96, 94, 255, T::Plastic},
    {154, 128, 8, 27, 255, T::Plastic},  // Dark red
    {157, 255, 246, 92, 150, T::Plastic},
    {158, 241, 142, 187, 150, T::Plastic},
    {168, 96, 86, 76, 255, T::Steel},
    {176, 148, 81, 72, 255, T::Plastic},
    {178, 171, 103, 58, 255, T::Plastic},
    {179, 115, 114, 113, 255, T::Plastic},
    {180, 221, 152, 46, 255, T::Plastic},
    {182, 236, 118, 14, 150, T::Plastic},  // Transparent bright orange
    {183, 246, 242, 223, 255, T::Plastic},
    {184, 214, 0, 38, 255, T::Plastic},
    {185, 0, 89, 163, 255, T::Plastic},
    {186, 0, 142, 60, 255, T::Plastic},
    {187, 87, 57, 44, 255, T::Plastic},
    {188, 0, 158, 206, 255, T::Plastic},
    {189, 172, 130, 71, 255, T::Plastic},
    {190, 255, 207, 11, 255, T::Plastic},
    {191, 244, 155, 0, 255, T::Plastic},  // Flame yellowish orange
    {192, 91, 28, 12, 255, T::Plastic},  // Reddish brown
    {193, 236, 68, 29, 255, T::Plastic},
    {194, 156, 146, 145, 255, T::Plastic},  // Medium stone grey
    {195, 28, 88, 167, 255, T::Plastic},
    {196, 14, 62, 154, 255, T::Plastic},
    {197, 49, 43, 135, 255, T::Plastic},
    {198, 138, 18, 168, 255, T::Plastic},
    {199, 76, 81, 86, 255, T::Plastic},  // Dark stone grey
    {200, 106, 121, 68, 255, T::Plastic},
    {208, 228, 228, 218, 255, T::Plastic},  // Light stone grey
    {209, 164, 118, 36, 255, T::Plastic},
    {210, 70, 138, 95, 255, T::Plastic},
    {211, 63, 182, 169, 255, T::Plastic},
    {212, 135, 192, 234, 255, T::Plastic},  // Light Royal blue
    {213, 71, 111, 182, 255, T::Plastic},
    {216, 135, 43, 23, 255, T::Plastic},
    {217, 123, 93, 65, 255, T::Plastic},
    {218, 142, 85, 151, 255, T::Plastic},
    {219, 86, 78, 157, 255, T::Plastic},
    {220, 145, 149, 202, 255, T::Plastic},
    {221, 222, 55, 139, 255, T::Plastic},  // Bright purple
    {222, 238, 157, 195, 255, T::Plastic},  // Light purple
    {223, 241, 120, 128, 255, T::Plastic},
    {224, 243, 201, 136, 255, T::Plastic},
    {225, 250, 169, 100, 255, T::Plastic},
    {226, 255, 228, 104, 255, T::Plastic},  // Cool yellow
    {227, 201, 231, 136, 150, T::Plastic},
    {228, 85, 165, 175, 150, T::Plastic},
    {229, 172, 212, 222, 150, T::Plastic},
    {230, 236, 163, 201, 150, T::Plastic},
    {231, 252, 183, 109, 150, T::Plastic},
    {232, 119, 201, 216, 255, T::Plastic},
    {233, 96, 186, 118, 255, T::Plastic},
    {234, 251, 232, 144, 150, T::Plastic},
    {236, 141, 115, 179, 150, T::Plastic},
    {268, 44, 21, 119, 255, T::Plastic},  // Medium lilac
    {269, 62, 149, 182, 255, T::Plastic},
    {283, 245, 193, 137, 255, T::Plastic},  // Flesh ?
    {284, 224, 208, 229, 150, T::Plastic},
    {285, 228, 214, 218, 150, T::Plastic},
    {294, 254, 252, 213, 150, T::Plastic},  // Phosphorescent White replace 50
    {296, 173, 173, 173, 255, T::Plastic},
    {297, 170, 127, 46, 255, T::Plastic},  // Warm gold
    {298, 118, 118, 118, 255, T::Steel},
    {308, 53, 33, 0, 255, T::Plastic},  // dark brown flesh ?
    {311, 175, 210, 70, 150, T::Plastic},
    {312, 170, 125, 85, 255, T::Plastic},
    {315, 140, 140, 140, 255, T::Plastic},
    {316, 62, 60, 57, 255, T::Plastic},
    {321, 70, 155, 195, 255, T::Plastic},
    {322, 104, 195, 226, 255, T::Plastic},
    {323, 211, 242, 234, 255, T::Plastic},
    {324, 160, 110, 185, 255, T::Plastic},
    {325, 205, 164, 222, 255, T::Plastic},
    {326, 226, 249, 154, 255, T::Plastic},
};

float linear(uint8_t v) {
    const float x = static_cast<float>(v) / 255.0f;
    return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
}

} // anonymous namespace

const BrickMaterial* brick_material(int material_id) {
    const auto it = std::lower_bound(std::begin(kMaterials), std::end(kMaterials), material_id,
                                     [](const BrickMaterial& m, int id) { return m.id < id; });
    return it != std::end(kMaterials) && it->id == material_id ? it : nullptr;
}

BrickColor brick_color_lookup(int material_id) {
    const BrickMaterial* m = brick_material(material_id);
    if (!m) return {1.0f, 1.0f, 1.0f, 1.0f};
    return {linear(m->r), linear(m->g), linear(m->b), static_cast<float>(m->a) / 255.0f};
}

} // namespace lu::assets
