# PKI (Pack Index) Format

**Extension:** `.pki` (typically `primary.pki`)
**Used by:** The LEGO Universe client to locate files across multiple `.pk` pack archives

## Overview

The PKI file is a master index that maps pack keys of file paths (see [pk/README.md](../pk/README.md#pack-key)) to the specific `.pk` pack file that contains them. The client reads `primary.pki` at startup to know which pack to open for any given asset.

## Binary Layout

```
Offset  Size     Type      Field
------  ----     ----      -----
0x00    4        u32       version (3 in shipped client)

--- Pack path list ---
+0x00   4        u32       pack_count
  Per pack (pack_count times):
  +0x00  4       u32       string_len
  +0x04  N       char[N]   pack_path (backslash-separated, N = string_len)

--- Entry list ---
+0x00   4        u32       entry_count
  Per entry (entry_count times, 20 bytes each):
  +0x00  4       u32       crc — pack key of the file path
  +0x04  4       s32       lower_crc — left child index in the binary search tree over the entries (-1: none)
  +0x08  4       s32       upper_crc — right child index (-1: none)
  +0x0C  4       u32       pack_index — index into the pack path list
  +0x10  4       u32       is_compressed — low byte: the file is stored SD0-compressed in its pack
```

## Version

The client reads and writes only **version 3** (u32 at offset 0x00, no magic): `PackCatalog::LoadPackCatalogIndex` (0x0103d630) ignores a file with any other version, and `SavePackCatalogIndex` (0x01025ef0) always writes 3. Every `primary.pki` in the client history is version 3.

## Key Details

- Little-endian byte order
- Version 3 is used in all shipped client files
- Pack paths use backslash separators; the reader keeps them as stored (`pack_path_normalized()` gives forward slashes)
- Each entry is exactly 20 bytes
- CRC values match those in the PackIndexEntry structures within `.pk` files
- The `pack_index` field maps directly to the pack path list (0-based index)
- Records are sorted by key and linked like a pack's records (see [pk/README.md](../pk/README.md));
  `PackCatalog::FindPackIndexByKey` (0x01014b60) walks the tree and returns `pack_index`
- `is_compressed` is read as one byte. `AddDownloadedFile` (0x0104c270) compresses or decompresses
  a downloaded file to match it before writing it into the pack; the upper three bytes are
  leftover memory, as the client writes its record array whole
- `pki_parse` throws on a version other than 3 or a short file; bytes after the records (none in
  shipped files) are kept

## References

- lcdr/lu_formats (github.com/lcdr/lu_formats)
- DarkflameServer (github.com/DarkflameUniverse/DarkflameServer)
- legouniverse.exe 1.10.64: LoadPackCatalogIndex 0x0103d630, SavePackCatalogIndex 0x01025ef0,
  FindPackIndexByKey 0x01014b60, AddDownloadedFile 0x0104c270
