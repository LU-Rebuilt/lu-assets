# PEB (Particle Studio Project) Format

**Extension:** `.peb`
**Found in:** `res/forkp/effects/...` of one early client (306 distinct files, version 110), and
three version 114 files in a fan-made update

## Overview

A project is what an artist worked on in Fork Particle Studio Media FX: every emitter of an
effect with its path control points and slider ranges, plus the scene around it. The `.psb`
emitters the game loads were exported from it. The game never reads a `.peb`.

The layout comes from Media FX's own code (load `FUN_0041ebc0`, save `FUN_0041d420`, one emitter
`FUN_00413230`) and, for version 114, from Fork's 2017 SDK.

## Binary Layout (version 110)

Records follow each other; there are no offsets.

```
0x74   header: "PEB\0", u32 version 110, u32 emitter version 112, u32 size, then 0xCD filler.
       The size is wrong in nearly every file: the program adds up its writes wrongly
u32    emitter count, then the emitters (below)
scene  everything else (below)
```

Each emitter:

```
u32 0x1f9, then the editor settings: slider ranges, default texture, hidden flag (+0x1d8), ...
0x1a4  emitter info, as in a .psb, except: 0x00 is "PSB" and the emitter version (112)
       as one byte, and every offset is an address of the saving program
       custom data chunks (size at 0x11c)
       if path flags (0x170): point count (0x174) x f32x3 control points; for a CONE path (1)
       as many u32 scene object numbers; then f32x3
32     name
64     transform: 16 floats, as in an effect's TRANSFORM
u32    size, then the animation track, laid out as in a .psb (offsets from the track's start)
u32    count, then the point forces (0x20 bytes each)
u32    count, then the assets; the same for emission, shader and reference assets (0x40 each)
       if there are forces: 8 named slots with the editor's settings for them. An unused slot
       is 32 bytes starting with ";;", a used one is 104
32     parent name, "NULL" without one
```

`PebFile::scene` keeps the rest as bytes:

```
0x68   camera: position, target, up, view size (+0x48), field of view (+0x60), aspect (+0x64)
i32    scene object count (-1: none); per object: 8-byte type (".x" model, ".lht" light, ".ctl"
       path point, ".frc" force, ".grp" group), 32-byte name, 64-byte transform, i32 number
u32    light count, u32 lighting on, f32x4 ambient light, then 149 bytes per light
64     view settings
0x71   render output settings
0x200  path of a background picture on the artist's computer, then leftover memory
12     timeline: f32 frames, f32 frames per second, u32 0
```

The background path and the bytes after it can hold user names and other private data of the
artist's computer. `peb_write` keeps them.

What the parts hold in the 306 version 110 files:

| Part | What is set |
|------|-------------|
| Camera, 0x68 | position, target and up vector (always 0, 1, 0) as f32x4 each, two more that are 0, view size 1024 x 768 with offset 0, field of view 0.7, aspect 4/3 or so |
| Light, 149 | 261 lights: u32 1, f32 50 (267.9 and 100.5 in three), color f32x4 at +0x18, ones at +0x38, f32 45 and two more at +0x49, a 4x4 matrix at +0x55 |
| View settings, 64 | 0 in every file |
| Render output, 0x71 | mostly the same: u32 10 and 6 at the start, picture size 1024 x 768 (167) or 768 x 576 (139) as f32 at +0x38, a few on/off numbers |

The single numbers of the last part, of the lights and of the 0x1f9 bytes of editor settings are
not named here. They configure Media FX's own windows; neither the exported `.psb` nor the
game has a trace of them.

## Version 114

Emitter version 116 has longer records: editor settings 0x279, info 0x200, assets 0x120 with
room for a full path, names 0x100. `peb_parse` reads the emitters and shortens asset paths to
the file name, as the export does. `peb_write` does not write this version.

## Exporting to the game

`peb_to_psb` makes the `.psb` of an emitter, `peb_to_effect` the effect `.txt`.

Compared with the `.psb` files that lie next to the projects (`tests/forkparticle/peb_export_check`),
1,183 of 2,547 emitters are equal in every setting. The others were changed on one side after
the export: other colors, rates, sizes. Not compared: the bounding box, which the editor
measures while exporting and which `peb_to_psb` leaves as it was, emission assets, custom data and leftover bytes.

A CONE path's points are Bezier control points. The export samples the curve at k/n (as
`_frkPathCreate`, `0x007c7f50` in legouniverse.exe, does), about 5 samples per unit. The exact
`n` depends on how often the path was touched in the editor, so ours can differ by a few.
A LINE path's points are the curve itself.

A project has none of the effect file's tags other than TRANSFORM, so `peb_to_effect` leaves
FACING, LOOP, DIST and the rest at the client's defaults.

## Round trip

All 306 distinct version 110 files round-trip byte for byte.
