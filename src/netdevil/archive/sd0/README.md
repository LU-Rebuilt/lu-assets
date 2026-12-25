# SD0 (Segmented Data 0) Compression Format

**Extension:** `.sd0` (downloaded files, e.g. `versions/*.pk.sd0`), and inside `.pk` archives
**Used by:** PK archives to compress individual file entries, and the patcher's downloads

## Overview

SD0 is NetDevil's chunked compression wrapper around zlib. Compressed data is split into independently decompressible chunks of at most 256 KiB each.

The client reads it in two places, with the same rules: `Sd0Decompress` (0x0101c750) for pack-file entries and `SaveDownloadedFile` (0x010424fd) for downloaded files.

## Binary Layout

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    5     u8[5]     magic — "sd0" + 0x01 + 0xFF

--- Repeating chunks until end of data ---

+0x00   4     u32       compressed_size — size of the following zlib block
+0x04   N     u8[N]     zlib_data — zlib-compressed chunk (N = compressed_size)
```

## Version

The SD0 magic bytes include a version byte (`0x01`) at offset 3, but no version-conditional parsing exists. A single format is used by all LU client PK archives.

## Key Details

- Little-endian byte order
- Magic bytes: `73 64 30 01 FF` ("sd0" + version byte + terminator); a file of just the header is empty
- Chunks run to the end of the data: there is no chunk count, total size or end marker
- A chunk of size 0 is skipped
- Each chunk is its own zlib (RFC 1950) stream, inflated into a 0x40000-byte (256 KiB) buffer;
  a chunk that inflates to more, fails to inflate, or runs past the end of the data fails the
  whole file (`SaveDownloadedFile` then deletes the output)
- `sd0_compress()` cuts the input into 256 KiB chunks and compresses each at zlib level 9
  (`Z_BEST_COMPRESSION`), as the client's own `Sd0Compress` does (it compresses downloads to
  store them in packs; empty input gives just the header), and as the client's files use: the corpus round trip
  reproduces all 2,538 readable `.sd0` files of the client history byte for byte
- SD0 as cut from a pack: 583 distinct contents (counted once even when both clients ship them;
  the lu-client-history sweep, counting per client path, finds 615) from the 1.7.45 and
  1.9.76 dumps are a complete SD0 stream followed by leftover bytes. In 552 of them the
  file is exactly as long as the content its stream inflates to: whoever cut them out of
  the packs took the uncompressed size instead of the compressed one. The tail is the pack separator
  `ff 00 00 dd 00` and part of the next file. The client rejects such files, and so does
  `sd0_decompress()`. Two `.sd0` downloads in the history are truncated.
- `sd0_unwrap()` gives a file's own content: it inflates an SD0 stream, with or without such
  a tail (the divider's 5 bytes, or the start of them at the very end of the data; any other
  garbage is an error), and hands back anything else as it is. `Vfs::read`, `CdClient::open_fdb` and
  `LWODataCache::LoadFdbFile` use it, as should any tool that opens a loose game file. The
  parsers (`luz_parse`, `lvl_parse`, ...) stay strict: they take the format itself.
- The 1.7.45 and 1.9.76 dumps on disk have 290 and 325 files that are SD0 streams under
  their final names: `.lvl`, `.luz`, `.raw`, `.lutriggers`, `.ast`, one `.evc` and
  `CDClient.fdb`. Every one of them has the tail, inflates completely, and is then an
  ordinary file of its kind. No file of the two dumps is any other container; their other
  54,302 and 56,477 files are stored plain.

## References

- lcdr/lu_formats sd0.ksy (github.com/lcdr/lu_formats)
