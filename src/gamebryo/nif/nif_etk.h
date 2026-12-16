#pragma once
// nif_etk.h — LU's extra text keys (.etk files).
//
// LU patched NiControllerSequence::LinkObject (0x011bd180, legouniverse.exe
// 1.10.64): once a sequence with text keys (m_spTextKeys != null) is linked,
// NiTextKeyExtraData::LoadExtraTextKeys (0x011aed80) loads an .etk for it.
// - The path is GetETKFileName (0x011ae330): sprintf "%s%s%s" of the stream's
//   reference folder (the folder of the file being read), the SEQUENCE name and
//   ".etk", then lowercased. So it follows the sequence name, not the .kf file
//   name, and a sequence embedded in a .nif gets one too. A missing file is
//   skipped.
// - The .etk's first top-level object (an NiExtraTextKeyExtraData) supplies
//   the keys. AddExtraTextKeys (0x011ae200) merges them into the sequence's
//   own keys as one time-sorted array; on equal times the .etk key comes
//   first. Each key is flagged as extra or own, and SaveBinary drops the extra
//   ones again (RemoveExtraTextKeys 0x011ae490).
// - ResourceCache::AttachKfmDependencies (0x010491b0) also lists
//   <KF folder> + lowercase(sequence name) + ".etk" for each KFM sequence, as a
//   download-only dependency.

#include "gamebryo/nif/nif_types.h"

#include <string>
#include <vector>

namespace lu::assets {

// The .etk path for a sequence: reference_folder + sequence_name + ".etk",
// lowercased. reference_folder is used as given, so it should end with a
// separator ('/' or '\\').
std::string nif_etk_path(const std::string& reference_folder, const std::string& sequence_name);

// The sequence's own text keys (its NiTextKeyExtraData), or null if it has none.
// Only a sequence with text keys gets an .etk.
const NifTextKeyExtraData* nif_sequence_text_keys(const NifFile& file, const NifControllerSequence& seq);

// The keys an .etk supplies: those of its first top-level object, or null.
const NifTextKeyExtraData* nif_etk_text_keys(const NifFile& etk);

struct NifMergedTextKey {
    float time = 0;
    std::string text;
    bool extra = false;   // from the .etk
};

// Merge as AddExtraTextKeys does: walk both arrays (each assumed in time
// order), taking the sequence's own key only when the .etk keys are used up or
// the own key is strictly earlier.
std::vector<NifMergedTextKey> nif_merge_text_keys(const std::vector<NifTextKey>& own,
                                                  const std::vector<NifTextKey>& extra);

} // namespace lu::assets
