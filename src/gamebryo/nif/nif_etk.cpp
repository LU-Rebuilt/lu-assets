#include "gamebryo/nif/nif_etk.h"

#include <cctype>

namespace lu::assets {

std::string nif_etk_path(const std::string& reference_folder, const std::string& sequence_name) {
    std::string s = reference_folder + sequence_name + ".etk";
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const NifTextKeyExtraData* nif_sequence_text_keys(const NifFile& file, const NifControllerSequence& seq) {
    if (seq.text_keys_ref < 0) return nullptr;
    for (const auto& t : file.text_key_data)
        if (t.block_index == static_cast<uint32_t>(seq.text_keys_ref)) return &t;
    return nullptr;
}

const NifTextKeyExtraData* nif_etk_text_keys(const NifFile& etk) {
    if (etk.roots.empty() || etk.roots[0] < 0) return nullptr;
    for (const auto& t : etk.text_key_data)
        if (t.block_index == static_cast<uint32_t>(etk.roots[0])) return &t;
    return nullptr;
}

std::vector<NifMergedTextKey> nif_merge_text_keys(const std::vector<NifTextKey>& own,
                                                  const std::vector<NifTextKey>& extra) {
    std::vector<NifMergedTextKey> out;
    out.reserve(own.size() + extra.size());
    size_t j = 0, i = 0;  // j: own, i: extra (as in 0x011ae200)
    while (j < own.size() || i < extra.size()) {
        if (i >= extra.size() || (j < own.size() && own[j].time < extra[i].time)) {
            out.push_back({own[j].time, own[j].text, false});
            ++j;
        } else {
            out.push_back({extra[i].time, extra[i].text, true});
            ++i;
        }
    }
    return out;
}

} // namespace lu::assets
