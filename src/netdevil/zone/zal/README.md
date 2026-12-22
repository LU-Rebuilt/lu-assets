# ZAL (Zone Asset List) Format

**Extension:** `.zal`
**Found in:** `res/maps/assetlists/...`, one per zone (e.g. `assetlists/01_live_maps/avant_gardens/nd_avant_gardens.zal`)

## Overview

A ZAL file is a plain-text list of every file a zone uses: one path per line. Paths are
relative to the client's `res` folder (`forkp\...`, `animations\...`, `mesh\...`,
`textures\...`, `audio\...`, `physics\...`, `maps\...`, `brickmodels\...`).
They are shipped with every client in the history.

## How the client uses it

The 1.10.64 client reads the list when it downloads a zone's files. It turns the zone's path
into the list's path (`0x01038620`) and fetches the list, then splits it at each CRLF
(`0x01038740`). In each path it replaces `\vo\default\` with the folder of the current
language, unless that is the default one.

Without a list, it finds the files by parsing the zone itself. The log then says "ZONE ASSET
LIST download failed! Attempting to download what we can the old, dynamic way." or "Failed to
download zone asset list (...), trying manual parsing method...".

## Text Layout

```
animations\ambient\amb_frog.kfm
forkp\effects\character\cavalry\2cavalry_glow.psb
maps\01_live_maps\wbl\portabello\wbl_portabello.luz
textures\env\burnt_earth.dds
```

## What the client files contain

Measured over all 310 distinct non-empty `.zal` files in the client history (968,182 lines):

- Every line ends in CRLF, including the last; no blank lines, no comments
- Every path is lower case with backslashes, and every file is sorted (byte order) with no
  duplicate lines
- Up to 11,270 lines per file; by extension the lines are mostly `.psb` (635,269), then
  `.txt`, `.kf`, `.dds`, `.nif`, `.etk`, `.hkx`, `.fsb`, `.fev`, ...
- 46 lines in 24 files are absolute build-machine paths
  (`z:\lwo\4_game\client\res\mesh\3dui\...`) instead of `res`-relative ones
- One more `.zal` in the history is empty (0 bytes)

The paths a zone's `.ast` file lists with `A:` appear in its `.zal`, lower-cased and
without the leading `res\` (see [AST](../ast/README.md)).

## Library model

`zal_parse` keeps every line as stored (`ZalFile::lines`: text and terminator);
`zal_write` writes exactly those lines, so edits, added and removed lines all reach the
file, and an unedited file comes back byte for byte. `zal_asset_paths()` returns the
non-blank lines with forward slashes. `zal_write` throws `ZalError` for a line that
would not read back as itself (a newline inside the text, a missing terminator before
the last line).

## Round trip

All 310 distinct `.zal` files of the client history round-trip byte for byte
(`tests/corpus/corpus_roundtrip.py --ext .zal`).

## References

- lcdr/lu_formats (github.com/lcdr/lu_formats)
