# PK (NDPK) Archive Format

**Extension:** `.pk`
**Used by:** The LEGO Universe client to store game assets in packed archive files

## Overview

PK files are NetDevil's archive format for bundling game assets. Each `.pk` file contains compressed or uncompressed file data with a table of contents (TOC) at the end of the file, indexed by the pack key of each file's path (see [Pack key](#pack-key)).

## Binary Layout

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    7     u8[7]     magic — "ndpk" + 0x01 0xFF 0x00

--- File data entries, separated by 5-byte dividers ---

Each divider: FF 00 00 DD 00

--- Table of Contents (at end of file) ---

+0x00   4     u32       entry_count
+0x04   N*100 struct[]  PackIndexEntry[entry_count]
+N      4     u32       toc_offset — absolute offset to entry_count
+N+4    4     u32       file_revision
```

### PackIndexEntry (100 bytes)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       crc — pack key of the file path (see Pack key)
0x04    4     s32       lower_crc — index of the left child in a binary search tree over the records (-1: none)
0x08    4     s32       upper_crc — index of the right child (-1: none)
0x0C    4     u32       uncompressed_size — original file size in bytes
0x10    32    char[32]  uncompressed_hash — MD5 hash of uncompressed data (hex ASCII)
0x30    4     u32       padding1
0x34    4     u32       compressed_size — compressed data size (0 or same if not compressed)
0x38    32    char[32]  compressed_hash — MD5 hash of compressed data (hex ASCII)
0x58    4     u32       padding2
0x5C    4     u32       data_offset — absolute file offset to data in .pk file
0x60    4     u32       is_compressed — low byte: 1=SD0 compressed, 0=uncompressed
```

## Version

PK files have a 7-byte magic header `"ndpk"` + `0x01 0xFF 0x00` where the `0x01` byte serves as a format version indicator. A `file_revision` field (u32) is stored at the very end of the file, after the TOC offset. There is no version-conditional parsing -- all LU client PK files share the same binary layout.

## Key Details

- Little-endian byte order
- Magic bytes: `6E 64 70 6B 01 FF 00` ("ndpk" + version bytes)
- Data divider between entries: `FF 00 00 DD 00`
- Compressed entries use SD0 compression (see sd0/ module)
- Files are located by pack key, not by name (the PKI index maps key to pack)
- Records are sorted by key. `lower_crc`/`upper_crc` link them into a binary search tree whose
  root is the middle record: PackCatalog::FindFileEntryIndexByCrc (0x004b36f0) starts at
  `count / 2` and follows lower (key smaller) or upper (key larger) until it hits the key or -1.
  Every record of 1.10.64's forkpefx.pk satisfies this.

## Pack key

`pack_catalog.h` (`pack_catalog_key`). From legouniverse.exe 1.10.64:

1. NormalizeManifestPath (0x010fb880): lowercase, backslashes, and make the path start with
   `client\res\` (keep it from that text on if present, otherwise prepend it).
2. PackCatalog::ComputePackCatalogKey (0x01038140): append four NUL bytes and run an MSB-first
   CRC-32 over the result: polynomial 0x04C11DB7, initial value 0xFFFFFFFF, **no** final XOR.
   This is not zlib's `crc32` (reflected, 0xEDB88320, inverted result).
3. FileExistsInCatalog (0x0103d440) / ReadFileFromPack: primary.pki gives the pack for the key
   (FindPackIndexByKey), then the pack's own tree gives the record.

Example: `forkp/effects/celebration/celebrationSentinelSword/celebrationSentinelSword4.psb` →
`client\res\forkp\effects\celebration\celebrationsentinelsword\celebrationsentinelsword4.psb` →
`0xa172e586`.

### Key collisions

A key is 32 bits, so different paths can share one. LU's manifests have three pairs:

| Key | Paths |
|-----|-------|
| a172e586 | `forkp/effects/celebration/celebrationsentinelsword/celebrationsentinelsword4.psb`, `brickprimitives/lod2/57563.g` |
| 2d5eb8cc | `forkp/effects/racing/rgf_tiki_lap_fire/rgf_tiki_lap_fire3.psb`, `textures/ng_ninjago/ui/inventory/models/rew_ninjagomonastery_entranceleft.dds` |
| c772da69 | `brickprimitives/lod0/44042.g`, one more path no known manifest lists |

The client can reach only one file per key: the record in the pack primary.pki names. The two
files of a pair do sit in different packs (1.10.64: the .psb in forkpefx.pk, the brick in
brickp2.pk), so an extractor must walk each pack's own records and name each record by the
manifest entry whose MD5 and size match the record's `uncompressed_hash` and
`uncompressed_size` (`PackManifestIndex::resolve` in [manifest/](../manifest/)). A single
key → path map gives one of the two files the other's name or drops it.
- Verified against legouniverse.exe FUN_01037410

## References

- lcdr/lu_formats pk.ksy (github.com/lcdr/lu_formats)
- DarkflameServer Pack.h PackRecord (github.com/DarkflameUniverse/DarkflameServer)
- Ghidra RE of legouniverse.exe @ FUN_01037410
