#pragma once
// psb_writer.h — write PSB emitter files.

#include "forkparticle/psb/psb_types.h"

#include <cstdint>
#include <vector>

namespace lu::assets {

// Serialize a PsbFile. Every structure is written at the offset stored in the model, so
// psb_write(psb_parse(f)) == f for every LU file. Throws PsbError if a count disagrees with
// its array, or if a structure would start before the end of the info.
std::vector<uint8_t> psb_write(const PsbFile& psb);

// Recompute every count and offset from the arrays, in MediaFX's export order
// (FUN_00417570): info, custom data, path curve (header, points, segments), animation
// track, assets, emission assets, forces, reference assets, shader assets. Inside the track:
// the 0x40-byte header, the key-offset table, then each key (frame, info, assets, emission
// assets, forces). A key's custom data offset is 0 when it has none, as in LU's files.
// Values that are not file offsets are left alone: the heap addresses in current_asset,
// path_points_offset and asset data_pointer. Every LU file already has this layout, except
// 6 whose first animation key's forces overlap the next key; relayout gives those keys
// their own space.
void psb_relayout(PsbFile& psb);

// Write the convenience views `textures` and `texture_uv_rects` back into `assets`, for
// tools that edit those lists (one texture and one rect per asset). A record whose key and
// shown rect already match is left untouched, so an unedited file still writes byte for
// byte. New records are type 1 (texture). Returns true if the number of assets changed:
// the file then needs psb_relayout(). Throws PsbError if the two lists differ in length,
// or if the file has non-texture assets (the views then do not map one to one).
bool psb_apply_texture_views(PsbFile& psb);

} // namespace lu::assets
