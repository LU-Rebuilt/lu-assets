# AST (Asset List) Format

**Extension:** `.ast`
**Found in:** `res/maps/<zone>/`, next to the zone's `.luz` and named like it (e.g.
`nd_avant_gardens.ast`); 1.7.45 also has `additional_files_for_zal.ast` files

## Overview

An AST file is a plain-text list of extra things a zone needs: files (`A:` lines) and
object templates (`L:` lines, LOTs). The `A:` paths of a zone's `.ast` appear in that
zone's [`.zal`](../zal/README.md), lower-cased and without the leading `res\`, and the
1.7.45 file name `additional_files_for_zal.ast` says the same: these lists feed the
zone asset lists. How the 1.10.64 client itself uses `.ast` files (if at all) has not
been checked in the client yet.

## Text Layout

```

#audio assets
A:res\audio\NDAudio\Music\Music_Global\Music_Global_Property_Streaming.fsb
A:animations\minifig\attack\mf_a_g_move-unarmed-punch.kf
# our current in-race wheels
L:6898
L:13010
```

Each line is one of:

| Starts with | Kind | Meaning |
|-------------|------|---------|
| `A:` | Asset | a file path, backslash-separated, relative to the client folder (`res\...`) or to `res` (`animations\...`) |
| `L:` | Lot | a decimal LOT (CDClient `Objects.id`), e.g. `L:6898` is "test left wheel" |
| `#` | Comment | free text (`#asset list`, `## thinking hat`, `#### Test comment`) |
| nothing, or only spaces/tabs | Blank | |

## What the client files contain

Measured over all 63 distinct `.ast` files in the client history:

- 37 are readable text; the other 26 (in the 1.7.45 and 1.9.76 archives) are damaged SD0
  copies (one SD0 stream plus leftover bytes, see [SD0](../../archive/sd0/README.md)).
  The first stream of each inflates to an `.ast` that also round-trips; 19 of those are
  identical to one of the 37.
- Every line ends in CRLF; 14 files have no newline after the last line. Every file
  starts with an empty line. No byte-order marks.
- 371 `A:` lines (284 with a `res\` prefix, 87 without), 2,522 `L:` lines (282 different
  LOTs, all plain decimal numbers, highest 16679; 262 of them are in the 1.10.64
  `Objects` table), 186 comment lines, 229 blank lines (one of them two spaces). `L:`
  lines are only in the racetrack and space ship zones.

## Library model

`ast_parse` gives one `AstEntry` per line: its kind, its text (the path after `A:`, the
comment after `#`, or the whitespace of a blank line), the LOT for `L:` lines, and the
line's terminator. It throws `AstError` on an `L:` line that is not a plain decimal
number that fits 32 bits (none in the history). A line of any other shape is kept as
`Other` (none in the history). `ast_write` builds every line from the entries, so edits
reach the file; an unedited file comes back byte for byte. `ast_asset_paths()` and
`ast_lots()` list the `A:` paths (forward slashes) and the LOTs.

## Round trip

All 37 readable `.ast` files, and the 7 damaged copies whose first stream is not one of
them, round-trip byte for byte.

## References

- lcdr/lu_formats (github.com/lcdr/lu_formats)
