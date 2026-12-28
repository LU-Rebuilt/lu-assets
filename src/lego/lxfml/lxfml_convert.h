#pragma once
#include "lego/lxfml/lxfml_types.h"

namespace lu::assets {

// Upconvert a parsed LXFML file to the modern v5 "Bricks" format
// (versionMajor="5"), the layout the LU client and current LDD use. Accepts a file
// in any format:
//   - Bricks (v5): returned as it is (already v5).
//   - Scene (v4): each Part's angle-axis placement, inside the placement of its Group, is
//     converted to a v5 Bone 4x3 transformation matrix. SubMaterials and Decorations become
//     the lists of the v5 Part.
//   - Models (v2): each Brick's placement, inside those of its Groups and Model, is converted
//     the same way. Each of them turns about its own rotPiv point.
//
// The geometry conversion reuses the exact angle-axis -> matrix math the parser
// already applies when it flattens v2/v4 files into the unified `bricks` vector for
// rendering (see lxfml_reader.cpp), so no new 3D math is introduced here.
//
// This is a one-directional, intentionally lossy transform: v4/v2 carry structure a
// flat v5 brick list can't represent (Scene Groups/Joints, assembly grouping, GroupSystems,
// BuildingInstructions). Those are dropped, as they are from the flattened `bricks` view. What's
// kept is the placed bricks (design IDs, materials, decorations, transforms) plus Meta/Cameras.
// A camera's `orthographic` is dropped too: the client's v5 loader reads it as a number into the field of
// view (0x96a17e), so "true" would set that to 0.
//
// Returns a new LxfmlFile with format == Bricks. Throws LxfmlError if the input has
// no placement data to convert (format == None).
LxfmlFile lxfml_upconvert_to_v5(const LxfmlFile& src);

} // namespace lu::assets
