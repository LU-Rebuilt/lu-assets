#pragma once
#include "netdevil/archive/pk/pk_types.h"

#include <cstdint>
#include <vector>

namespace lu::assets {

// The file's bytes: header, each record's stored data (and divider) at its
// data_offset, the gaps, then [u32 count][records][toc_tail][u32 toc
// offset][u32 revision]. Records may share bytes if they agree on them.
// Throws PkError if spans disagree where they overlap or leave a hole.
std::vector<uint8_t> pk_write(const PkFile& pk);

// The pack as the client compacts it (PackCatalog::CompactPack 0x01037410):
// each record's data then a divider, in record order from offset 7, no gaps,
// the records unchanged but for data_offset, and the revision one higher.
PkFile pk_compact(const PkFile& pk);

// Sort the records by key and link them into the client's search tree
// (SortFileEntriesByCrc, BuildFileSearchTreeLinks): over [begin, end) the
// middle record (begin + end) / 2 is the node, lower the tree of
// [begin, middle), upper that of [middle + 1, end), -1 for none. The root is
// record count / 2, where FindFileEntryIndexByCrc (0x004b36f0) starts.
// Stored data moves with its record.
void pk_link_tree(PkFile& pk);

// The MD5, as the 32 lower-case hex characters records keep, of `data`.
void pk_md5_hex(const std::vector<uint8_t>& data, char out[32]);

} // namespace lu::assets
