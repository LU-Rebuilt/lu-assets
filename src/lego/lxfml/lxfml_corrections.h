#pragma once
#include "lego/lxfml/lxfml_types.h"

#include <array>

namespace lu::assets {

// The version of the set of bricks a file was made with: "38.3" is 38, 3, 0, 0. All 0 without one.
std::array<uint32_t, 4> lxfml_brick_set(const LxfmlFile& file);

// A brick of file.bricks as the 1.10.64 client places it. When it loads a model of version 5.0 or
// 4.0 it gives some designs the number of their successor, and moves some whose shape was drawn
// about another point later, if the file was made with an older set of bricks. LxfmlFile has what
// is in the file; use this to draw a model as the game shows it. Other versions come back as they
// are: the client does not read them.
//
// Not done here, because it needs the brick's primitive: the client gives a part with one bone the
// bones of its primitive when that has more.
LxfmlBrick lxfml_client_brick(const LxfmlFile& file, const LxfmlBrick& brick);

} // namespace lu::assets
