#pragma once
#include "forkparticle/peb/peb_types.h"

#include <vector>

namespace lu::assets {

// Byte-identical to the source for any version 110 PebFile the parser returned. Throws
// PebError for version 114.
std::vector<uint8_t> peb_write(const PebFile& f);

// After adding or removing assets, forces or animation keys: bring the counts and the
// animation track's offsets up to date.
void peb_relayout(PebEmitter& e);

// The .psb Particle Studio exports from an emitter. Its bounding box stays as in the
// project; the editor measures it while exporting.
PsbFile peb_to_psb(const PebEmitter& e);

// The effect .txt that goes with the exported emitters: their names and transforms, and
// the client's defaults for everything else, which a project does not hold.
EffectFile peb_to_effect(const PebFile& f);

} // namespace lu::assets
