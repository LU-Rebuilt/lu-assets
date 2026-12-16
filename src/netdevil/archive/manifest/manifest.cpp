#include "netdevil/archive/manifest/manifest.h"
#include "netdevil/archive/pk/pack_catalog.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>

namespace lu::assets {

namespace {

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

bool to_u64(std::string_view s, uint64_t& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

} // namespace

std::vector<ManifestFile> manifest_parse(std::string_view text) {
    std::vector<ManifestFile> out;
    bool in_files = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) eol = text.size();
        std::string_view line = text.substr(pos, eol - pos);
        pos = eol + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        if (line.front() == '[') { in_files = line == "[files]"; continue; }
        if (!in_files) continue;

        std::vector<std::string_view> f;
        size_t s = 0;
        while (true) {
            size_t c = line.find(',', s);
            f.push_back(line.substr(s, c == std::string_view::npos ? std::string_view::npos : c - s));
            if (c == std::string_view::npos) break;
            s = c + 1;
        }
        if (f.size() < 3 || f[0].empty()) continue;
        ManifestFile m;
        m.path = std::string(f[0]);
        if (!to_u64(f[1], m.size)) continue;
        m.md5 = lower(f[2]);
        if (f.size() >= 5) {
            to_u64(f[3], m.compressed_size);
            m.compressed_md5 = lower(f[4]);
        }
        out.push_back(std::move(m));
    }
    return out;
}

PackManifestIndex::PackManifestIndex(std::vector<ManifestFile> files) : files_(std::move(files)) {
    by_key_.reserve(files_.size());
    for (size_t i = 0; i < files_.size(); ++i) by_key_.emplace(pack_catalog_key(files_[i].path), i);
}

std::vector<const ManifestFile*> PackManifestIndex::candidates(uint32_t key) const {
    std::vector<const ManifestFile*> out;
    auto [b, e] = by_key_.equal_range(key);
    for (auto it = b; it != e; ++it) out.push_back(&files_[it->second]);
    std::sort(out.begin(), out.end());  // manifest order
    return out;
}

const ManifestFile* PackManifestIndex::resolve(const PackIndexEntry& record, bool* verified) const {
    if (verified) *verified = false;
    auto cands = candidates(record.crc);
    if (cands.empty()) return nullptr;
    std::string md5 = lower(std::string_view(record.uncompressed_hash, strnlen(record.uncompressed_hash, 32)));
    for (const ManifestFile* m : cands) {
        if (m->md5 == md5 && m->size == record.uncompressed_size) {
            if (verified) *verified = true;
            return m;
        }
    }
    return cands.size() == 1 ? cands[0] : nullptr;
}

} // namespace lu::assets
