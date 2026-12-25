# GFX (Scaleform GFx) Format

**Extension:** `.gfx`
**Used by:** The LEGO Universe client (1,010 files in ui/ and textures/) for all UI elements, menus, HUD, and Flash-based interfaces

## Overview

GFX files are Scaleform's modified SWF (Adobe Flash) format. They contain vector graphics, bitmap assets, ActionScript bytecode, and UI layout data. Files may be uncompressed or zlib-compressed.

## Binary Layout

### File Header (8 bytes, always uncompressed)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    3     u8[3]     magic — "GFX" (uncompressed) or "CFX" (zlib-compressed)
                        Also accepts "FWS" / "CWS" (standard SWF)
0x03    1     u8        version — SWF version (8, 9 or 10 in LU client files)
0x04    4     u32       file_length — 8 + body size up to and including the End tag
```

If magic is "CFX" or "CWS": bytes 8 onward are a zlib-compressed stream.

### SWF Body (after decompression, starting at byte 8)

```
Offset  Size    Type      Field
------  ----    ----      -----
+0x00   var     RECT      frame_size — bounding box in TWIPS (1 TWIP = 1/20 pixel)
                          Bit layout: [5-bit Nbits][Nbits*Xmin][Nbits*Xmax]
                                      [Nbits*Ymin][Nbits*Ymax]
                          Padded to byte boundary
+var    2       u16       frame_rate — 8.8 fixed-point (fps = value / 256)
+var    2       u16       frame_count
```

### SWF Tag Records

```
Per tag:
+0x00   2       u16       record_header
                          bits [15:6] = tag_type
                          bits [5:0]  = short_len
                          if short_len == 0x3F: u32 long_len follows
+0x02   N       u8[N]     data — tag payload (N = resolved length)
```

### Common Tag Types

```
Type  Name               Description
----  ----               -----------
0     End                Terminates tag stream
2     DefineShape        Vector shape definition
9     SetBackgroundColor Background color
11    DefineText         Static text
12    DoAction           ActionScript 2 bytecode
26    PlaceObject2       Object placement
37    DefineEditText     Editable text field
39    DefineSprite       Movie clip
69    FileAttributes     File metadata flags
82    DoABC              ActionScript 3 bytecode
1000  ExporterInfo       Scaleform: who made the file (see below)
1001  ExternalImage      Scaleform: a bitmap in a file of its own
1003  ExternalGradient   Scaleform: a gradient fill in a file of its own
```

## Version

GFX files contain a SWF version byte at offset 0x03. Of the 1.10.64 files, 847 are version 8, 7 are version 9 and 156 are version 10. The version determines which SWF tag types and ActionScript features are available, though the reader handles all tags generically. The GFX/CFX magic bytes (vs. standard SWF's FWS/CWS) indicate Scaleform-specific extensions, but the version semantics follow the standard SWF specification.

## Key Details

- Little-endian byte order
- Magic: "GFX" (0x474658) or "CFX" (0x434658) for Scaleform; "FWS"/"CWS" for standard SWF
- SWF versions 8, 9 and 10
- RECT frame_size uses variable-length bit packing (5-bit count + 4 signed fields)
- Tags with short_len == 63 use a following u32 for the actual length
- Scaleform's own tags start at 1000. The game's movies use three, 1000, 1001 and 1003, and all
  three are read (below)
- file_length does not count bytes after the End tag. 2,917 of the 2,969 distinct files have
  some (up to about 4 KB): leftovers of the exporter's buffer, which no player reads
- The tag length may be stored as a u32 even when it is short; `GfxTag::long_form` keeps that

## What is inside

`gfx_content` (`gfx_content.h`) reads the records people want to see or change. Counts are of the
1,010 files in 1.10.64.

| Tag | Record | Count | Notes |
|-----|--------|-------|-------|
| 1000 | `GfxExporterInfo` | 1,010 | Version 0x0304, image format 14 (DDS) in every file |
| 1001 | `GfxImage` | 2,604 | **Every bitmap is a `.dds` beside the movie**; none is embedded. The tag's size is the one in the movie; the file is stretched to it |
| 1003 | `GfxGradient` | 495 | A gradient fill as a `.dds` |
| 37 | `GfxEditText` | 1,259 | Text fields: 1,111 hold HTML. `%[ID]` in a text stands for a phrase of `locale.xml` |
| 56, 71 | `GfxAssets` | 3,115 and 202 | Names of characters; what is taken from other movies |
| 43 | label | 7,506 | Frame labels |
| 12, 59 | `GfxScript` | 14,143 | ActionScript 2. 124,066 strings are in the list (constant pool) at the start of a script, 6,743 are pushed directly |

Layout of 1000: `u16 version, [u32 flags from 0x010A], u16 image_format, str8 prefix, str8 swf_name`.
Of 1001: `u16 id, u16 format, u16 width, u16 height, str8 export_name, str8 file`. Of 1003: `u16 id,
u16 format, u16 size, str8 file`. A `str8` has its length in the first byte.

Scripts of buttons (34) and placements (26, 70) are not in it; `gfx_code` below lists them too.

## Scripts

`gfx_code` (`gfx_scene.h`) lists all code of a movie. 1.10.64's `res/ui` has 4,025 scripts on frames,
2,851 that make classes, 548 on placed things (`onClipEvent`) and 1 on a button. `gfx_actions.h` shows
one:

- `gfx_decompile`: ActionScript 2 source. Every script of every known client's movies (3,336 different
  ones) comes out completely. Names of local variables kept in registers, comments and layout are not in
  the code; `_loc2_` is register 2
- `gfx_disassemble`: the actions one by one, with Scaleform's names for them

## Drawing a movie

`gfx_scene` (`gfx_scene.h`) turns a movie into what a renderer needs, in pixels: shapes and morph
shapes as closed outlines with their fills and lines, fonts, texts, pictures, sprites and buttons, and
what each frame places. It is read only. A tag it cannot read goes into `problems`, and the rest of the
movie is still there; all 1,010 movies of 1.10.64 read without one.

- A picture is only named: decode the `.dds` beside the movie with `dds_decode`. The client also
  takes a `.tga` there (and JPEG, where Scaleform is built with it); no shipped movie names one
- Fonts whose outlines the exporter took out have no glyphs. The game takes them from its font library
- Scripts are not run here, only a frame that does nothing but `stop()` is understood: see below
- Shadows, glows and blurs are on the placement they belong to. 1.10.64's movies have 187 shadows and
  119 glows, all outside the object. The game draws them on anything, not only on text
  (`GFxDisplayContext::BeginFilters` 0x006a8370)
- `scale9`: a shape under a sprite with a grid keeps the corners' size when the sprite is stretched
  (`GFxScale9GridInfo::Compute` 0x006a58e0), however deep it sits

## Running a movie

`GfxPlayer` (`gfx_player.h`) runs a movie with its scripts and keeps what is on the stage as a tree of
`GfxNode` to draw. All 1,010 movies of 1.10.64 run for 60 frames without an action it does not know.

- Built in is what the game's movies use of ActionScript 2: `Object`, `Array`, `String`, `Math`,
  `MovieClip` with its drawing, `TextField`, `Color`, `MovieClipLoader`, `flash.geom`, `flash.filters`
  and more. The controls (CLIK) and the tweens are in the movies themselves
- What a movie asks the game (`ExternalInterface.call`, `fscommand`) goes to `GfxHost::call`; what the game
  tells a movie is a `call()` or `set()`. Without a game, screens that wait for data stay empty
- Not there: sounds, writing XML, typing into texts, dragging. A script that runs too long is stopped
- `hud.gfx` runs the whole interface: it reads `hud.xml` and loads its windows. The game calls
  `processGameStateChanges` in every frame and tells the windows things with `_global.sendUIMessage`
- Written after Adobe's description of the actions. Comparing NaN and the limit of 255 calls are as in the
  client; the rest was checked with the movies only

## Writing

`gfx_write` builds the file from the header fields, the tags and the trailing bytes, and
computes `file_length`. To change what is inside a tag, encode its record with `gfx_encode`
and put it in place with `gfx_replace_tag`, which also writes the sprites around it again.
`gfx_with_pool` replaces the strings of a script. Compressed files use the zlib level named in the stream's
header; the client files use 9 (2,918) and 6 (50).

## Round trip

All 2,969 distinct `.gfx` files round-trip byte for byte, compression included.

## References

- SWF 19 specification (Adobe) — standard SWF tag definitions
- Scaleform GFx documentation (proprietary extension tags)
