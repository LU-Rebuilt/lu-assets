#pragma once
// brick_colors.h — LEGO material ID -> color, as the client has it.
//
// The table is Materials.xml of 1.10.64's res/brickdb.zip, which the client loads
// (legouniverse.exe 0x95cec9, 0x959b20). Its values are ordinary 8-bit sRGB; the lookup
// returns linear light, for shading.

#include <cstdint>

namespace lu::assets {

struct BrickColor {
    float r, g, b, a;  // linear; alpha as stored
};

enum class BrickMaterialType { Plastic, Steel, Glitter };  // "shinyPlastic", "shinySteel", "glitter"

struct BrickMaterial {
    int id;
    uint8_t r, g, b, a;  // sRGB; alpha 150 for the transparent ones
    BrickMaterialType type;
};

// The material, or null for an ID the client's file does not have.
const BrickMaterial* brick_material(int material_id);

// The material's color. Unknown IDs, such as the 0 some models have, give white, as in the
// client (0xb75f32).
BrickColor brick_color_lookup(int material_id);

} // namespace lu::assets
