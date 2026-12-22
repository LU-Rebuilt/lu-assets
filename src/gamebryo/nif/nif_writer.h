#pragma once
#include "gamebryo/nif/nif_types.h"

namespace lu::assets {

// Serialize a NifFile back to the Gamebryo NIF container format (.nif, .kf, .etk — all
// share this container). Byte-identical to the source file for any NifFile nif_parse
// produced that was left untouched: the header fields are written as read, and every
// block from block_data. Block sizes are recomputed from it.
//
// To change a block, use nif_set_object or nif_set_block. If `objects` and block_data
// disagree about a block, one was changed without the other, and this throws NifError
// rather than drop the change. The typed views (nodes, meshes, ...) are not written; see
// NifFile. A NifFile with no `objects` is written from block_data alone.
//
// Throws NifError for what LU's files cannot hold: a version without a block-size table
// (before 20.2.0.7), a user version other than 0, an endian flag other than 1, or a
// block type or root that points at nothing.
std::vector<uint8_t> nif_write(const NifFile& nif);

// Replace block i with `object` (usually an edited copy of nif.objects[i]): updates
// objects[i] and block_data[i]. The object's type must be the block's type. Throws
// NifError if it does not encode. Does not refresh the typed views.
void nif_set_object(NifFile& nif, size_t i, NifObject object);

// Replace block i's bytes: updates block_data[i] and objects[i]. Throws NifError if the
// bytes do not decode as the block's type. Does not refresh the typed views.
void nif_set_block(NifFile& nif, size_t i, std::vector<uint8_t> bytes);

} // namespace lu::assets
