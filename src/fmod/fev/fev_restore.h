#pragma once
#include "fmod/fev/fev_types.h"

#include <cstddef>

namespace lu::assets {

// Designer keeps 6 digits of a number when it saves a project, so effect curve points that
// have more come out rounded when the saved project is built. This gives them back.
//
// Every curve of `built` is compared with the curve of the same event, layer and effect in
// `original`. A point there that is exactly an original point rounded to 6 digits becomes that
// original point again. All else stays: points and curves that were added, moved or edited.
// Returns the number of points changed.
size_t fev_restore_rounded_points(FevFile& built, const FevFile& original);

} // namespace lu::assets
