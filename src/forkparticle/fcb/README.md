# FCB (Fork Particle Force Export) Format

**Extension:** `.fcb`
**Found in:** `res/forkp/effects/...` next to an effect's `.psb` files; 16 files (14 distinct)

## Overview

An FCB file holds the point forces (repel, attract, turbulence) of one effect, each with the
name it had in the particle editor. Fork Particle's MediaFX writes it from its
"Fork Particle Studio (*.fcb)" save dialog.

The LU client has no ".fcb" string and never reads these files. The forces it applies are
the ones stored inside each [`.psb`](../psb/README.md). In 14 of the 16 files, every force
is also present, byte for byte, in a `.psb` of the same folder; `birds.fcb` and
`pet_eats.fcb` differ from their `.psb` files.

## Binary Layout

```
Offset  Size  Type      Field
0x00    4     u32       force count
then per force (0x40 bytes):
+0x00   32    char[32]  name, NUL, then leftover bytes of the editor's stack
+0x20   32              point force, the same 0x20 bytes as in a .psb:
                        f32x3 position, f32 strength, f32 radius, f32 type
                        (0 repel, 1 attract, 2 turbulence), 8 unused bytes
```

MediaFX (`FUN_0040fa40`) writes only forces whose strength is not 0.

**Text mode.** MediaFX opens the file with mode `"w"` (`FUN_0041d3e0`), so on Windows every
0x0A byte of the data becomes 0x0D 0x0A on disk. `birds.fcb` has one such byte and is 69
bytes long instead of 68. The reader undoes this and the writer repeats it.

## Round trip

All 14 distinct files round-trip byte for byte.
