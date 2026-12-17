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
0x30    4     u32       padding1 — not read; leftover memory (see below)
0x34    4     u32       compressed_size — size of the SD0 data when compressed
0x38    32    char[32]  compressed_hash — MD5 hash of the stored SD0 data (hex ASCII)
0x58    4     u32       padding2 — not read; leftover memory
0x5C    4     u32       data_offset — absolute file offset to data in .pk file
0x60    4     u32       is_compressed — only the low byte is read: nonzero = SD0 compressed
```

## Version

PK files have a 7-byte magic header `"ndpk"` + `0x01 0xFF 0x00`, compared whole; the client has no other layout. A `file_revision` (u32) is stored at the very end of the file, after the TOC offset; the client adds one to it each time it compacts the pack.

## How the client opens and writes a pack

`PackCatalog::OpenPack` (0x01037ae0) deletes the pack file if any of these fail: the file is at
least 16 bytes, starts with the magic, its TOC offset (u32 at end − 8) is at least 7 and inside the
file, the record count is 1 to 49,999 (an empty pack is deleted), every record's data offset is
between 0 and the TOC offset, and the records' stored data plus 5 bytes each adds up to no more
than the TOC offset. It then drops every record whose key `primary.pki` gives to another pack, and
re-sorts and re-links the records if any link points past the end. When the records fill less than
a set share of the data area it compacts the pack.

`PackCatalog::CompactPack` (0x01037410) is the client's own writer: the magic, then for each record
in record order its stored bytes and a divider, then the record count, the record array as it is
in memory, the TOC offset and the revision plus one. Since the records go out as they are in memory,
the padding words and the upper bytes of `is_compressed` hold leftover bytes: in the client history
`is_compressed` takes values such as `0x1000d00` and `0x10070e00`, all meaning "compressed" or not by
the low byte alone.

Packs the patcher has added files to keep their data where it was written: in 759 of the 828 packs
of the client history the data is not in record order, and in 369 the space of replaced files is
still there between entries. `pk_parse` keeps all of it (`PkFile`: records whole, stored bytes,
gaps, divider flags) and `pk_write` gives back the same bytes for all 828; `pk_compact` writes a
pack as CompactPack does and `pk_link_tree` sorts and links records as the client does.

## Key Details

- Little-endian byte order
- Magic bytes: `6E 64 70 6B 01 FF 00` ("ndpk" + version bytes)
- Data divider after each entry: `FF 00 00 DD 00`; the client writes it and never reads it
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
- Every record of every pack in the client history matches the MD5 it gives (`uncompressed_hash` for
  stored files, `compressed_hash` for SD0 ones) and sits where `pk_link_tree` puts it

## References

- lcdr/lu_formats pk.ksy (github.com/lcdr/lu_formats)
- DarkflameServer Pack.h PackRecord (github.com/DarkflameUniverse/DarkflameServer)
- legouniverse.exe 1.10.64: PackCatalog::OpenPack 0x01037ae0, CompactPack 0x01037410,
  BuildFileSearchTreeLinks, FindFileEntryIndexByCrc 0x004b36f0
