#pragma once

#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace lu::assets {

// References:
//   - lcdr/lu_formats pk.ksy, sd0.ksy (github.com/lcdr/lu_formats) — archive and compression specs

// PK (NDPK) archive format types.
//
// Binary format from legouniverse.exe 1.10.64 (OpenPack 0x01037ae0, CompactPack 0x01037410):
// - 7-byte header: "ndpk" + 01 FF 00 (DAT_01514e48)
// - File data entries with 5-byte dividers (FF 00 00 DD 00) between them
// - TOC at end of file:
//     [u32 entry_count]
//     [entry_count * 100 bytes: PackIndexEntry array]
//     [u32 toc_offset]   (offset to entry_count)
//     [u32 file_revision]

struct PkError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline constexpr uint8_t PK_MAGIC[] = {0x6E, 0x64, 0x70, 0x6B, 0x01, 0xFF, 0x00};
inline constexpr size_t PK_HEADER_SIZE = 7;
inline constexpr size_t PK_ENTRY_SIZE = 100; // Confirmed from RE: local_670 * 100

// 5-byte divider between data entries (DAT_01514e50)
inline constexpr uint8_t PK_DATA_DIVIDER[] = {0xFF, 0x00, 0x00, 0xDD, 0x00};

// Pack index entry layout (100 bytes total, packed), as the client reads and
// writes it whole.
//   +0x00 (0):  u32 crc             - CRC32 hash of the file path
//   +0x04 (4):  s32 lower_crc       - search tree: index of the record with smaller keys (-1 none)
//   +0x08 (8):  s32 upper_crc       - search tree: index of the record with larger keys (-1 none)
//   +0x0C (12): u32 uncompressed_size - Original file size in bytes
//   +0x10 (16): char[32] uncompressed_hash - MD5 hash of uncompressed data (hex ASCII)
//   +0x30 (48): u32 padding1        - not read; leftover memory
//   +0x34 (52): u32 compressed_size  - SD0 data size when compressed
//   +0x38 (56): char[32] compressed_hash - MD5 hash of compressed data (hex ASCII)
//   +0x58 (88): u32 padding2        - not read; leftover memory
//   +0x5C (92): u32 data_offset     - Absolute file offset to data in .pk file
//   +0x60 (96): u32 is_compressed   - low byte nonzero = SD0; upper bytes leftover memory
struct PackIndexEntry {
    uint32_t crc;          // pack key of the path (pack_catalog.h)
    int32_t lower_crc;     // binary search tree over the sorted records: left child index, -1 none
    int32_t upper_crc;     // right child index, -1 none (FindFileEntryIndexByCrc 0x004b36f0)
    uint32_t uncompressed_size;
    char uncompressed_hash[32];
    uint32_t padding1;
    uint32_t compressed_size;
    char compressed_hash[32];
    uint32_t padding2;
    uint32_t data_offset;
    uint32_t is_compressed;
};

static_assert(sizeof(PackIndexEntry) == 100, "PackIndexEntry must be exactly 100 bytes");

// A whole .pk file, kept so pk_write gives back the same bytes.
//
// Records are kept whole, padding included: the client writes them from its
// in-memory array (CompactPack 0x01037410), so the padding words and the upper
// bytes of is_compressed hold whatever that memory held. Packs the patcher has
// added to over time keep their data where it was written, not in record
// order, and the space of replaced files stays behind as gaps (369 of the 828
// packs in the client history have some).
struct PkFile {
    std::vector<PackIndexEntry> records;  // in file order
    // Each record's bytes as stored: SD0 when (is_compressed & 0xFF) != 0.
    std::vector<std::vector<uint8_t>> stored;
    // Whether the 5 bytes after a record's data are a divider (FF 00 00 DD
    // 00). The client writes one after every record and never reads them;
    // every pack in the client history has them. Empty means all do.
    std::vector<uint8_t> divider;
    // Bytes of the data area (between the header and the TOC) that no
    // record's data or divider covers, by offset.
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> gaps;
    // Bytes between the last record and the final 8 bytes, which the client
    // never reads (none in the client history).
    std::vector<uint8_t> toc_tail;
    uint32_t revision = 0;  // u32 at the end of the file
};

} // namespace lu::assets
