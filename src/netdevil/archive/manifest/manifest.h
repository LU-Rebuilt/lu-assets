#pragma once
// manifest.h — the patcher's file manifests (versions/trunk.txt, hotfix.txt, frontend.txt).
//
// Text, one section per "[name]" line. Lines in the [files] section are
//   path,size,md5,compressed_size,compressed_md5,line_md5
// path is relative to the install folder ("client/res/..."); size and md5 describe the file
// as installed, the compressed pair its .sd0 download. In a pack record (PackIndexEntry)
// uncompressed_size and uncompressed_hash hold the same size and MD5, which is what lets a
// tool tell apart two paths that share a pack key (pack_catalog.h).

#include "netdevil/archive/pk/pk_types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lu::assets {

struct ManifestFile {
    std::string path;            // as written in the manifest
    uint64_t size = 0;
    std::string md5;             // lowercase hex
    uint64_t compressed_size = 0;
    std::string compressed_md5;  // lowercase hex
};

// The [files] entries of a manifest, in file order. Malformed lines are skipped.
std::vector<ManifestFile> manifest_parse(std::string_view text);

// Maps pack records to manifest paths.
class PackManifestIndex {
public:
    explicit PackManifestIndex(std::vector<ManifestFile> files);

    // The manifest entry a pack record holds. Among the paths with the record's key, the
    // one whose MD5 and size match the record wins. If none match and only one path has
    // the key, that path is returned (`verified` false). nullptr when no path has the key,
    // or when several do and none matches.
    const ManifestFile* resolve(const PackIndexEntry& record, bool* verified = nullptr) const;

    // Every manifest entry with this key (more than one for a key collision).
    std::vector<const ManifestFile*> candidates(uint32_t key) const;

    size_t size() const { return files_.size(); }

private:
    std::vector<ManifestFile> files_;
    std::unordered_multimap<uint32_t, size_t> by_key_;
};

} // namespace lu::assets
