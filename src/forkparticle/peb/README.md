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
u32 0x1f9, then the editor settings (below)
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
       if there are forces: 8 slots with the editor's settings for them. An unused slot is
       32 bytes starting with ";;" and a NUL, a used one is 104 (below)
32     parent name, "NULL" without one
```

The scene (`PebScene`) follows the last emitter:

```
0x68   camera: position, target, up, view size (+0x48), field of view (+0x60), aspect (+0x64)
i32    scene object count (-1: none); per object: 8-byte type (".x" model, ".lht" light, ".ctl"
       path point, ".frc" force, ".grp" group), 32-byte name, 64-byte transform, i32 number
u32    light count, u32 lighting on, f32x4 ambient light, then 149 bytes per light
64     canvas
0x71   render output settings
0x200  path of a background picture on the artist's computer, then leftover memory
12     timeline: f32 frames, f32 frames per second; u32 1 when "DirectorData" follows (0 in
       every version 110 file)
```

The background path and the bytes after it can hold user names and other private data of the
artist's computer. `peb_write` keeps them.

### Media FX's own settings

The numbers were named by reading Media FX: the code that saves and loads each part, the
dialogs (the control numbers its code ties to each number, and the labels beside those
controls) and its text export. `peb_types.h` has every field with its offset.

| Part | Struct | What it is |
|------|--------|------------|
| Editor settings, 0x1f9 | `PebEditorSettings` | the minimum and maximum of all 29 sliders of the emitter panel as f32 pairs, the default texture's name, hidden, rotation in degrees, "Canvas" |
| Force slot, 104 | `PebForceSlot` | name twice (the second is the text of the "Name" box, which loading skips), strength with its range, radius with its range, u32 repel / attract / noise, position |
| Camera, 0x68 | `PebCamera` | position, target, up, view rectangle, field of view, aspect |
| Light, 149 | `PebLight` | u32 0 point / 1 directional, radius, ambient, diffuse, specular and emissive color, hidden, rotation, matrix |
| Canvas, 64 | `PebCanvas` | on, width, height, axis, four corners. 0 in every file |
| Render output, 0x71 | `PebRenderOutput` | every box and list of the "Render Output" window |

Some numbers have a place but no effect:

- The path radius minimum (+0x1e5) is 1 in every file. The slider takes its minimum from the
  emitter's own path radius instead.
- Specular and emissive color have sliders, but Media FX does not pass them on when it draws.
- Eight floats of the camera (+0x30, +0x50) are 0; no code of Media FX touches them.
- The first number of the render output is always written as 10 and never read.

The Media FX we have (build 6.09.06.2.2) writes version 109. Version 110 adds the last u32 of
the file. Its meaning is taken from the version 114 files, where it is 1 and the director's data
follows it.

## Version 114

Emitter version 116 has longer records: editor settings 0x279, info 0x200, assets 0x120 with
room for a full path, names 0x100. `peb_parse` reads the emitters and shortens asset paths to
the file name, as the export does. `peb_write` does not write this version.

The first 0x1f5 bytes of the editor settings are as in version 110. The 0x84 bytes after them
(`v114_raw`) and the scene (`v114_scene`: names of 0x100 bytes, a UTF-16 background path, the
director's event tracks) are kept as bytes: no program that reads or writes them is at hand,
and three files are too few to tell what the numbers do.

## Exporting to the game

`peb_to_psb` makes the `.psb` of an emitter, `peb_to_effect` the effect `.txt`.

Compared with the `.psb` files that lie next to the projects (`tests/forkparticle/peb_export_check`),
1,187 of 2,540 emitters are equal in every setting. In the others the differences are spread
over nearly all settings and go both ways, so these were most likely changed on one side after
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
