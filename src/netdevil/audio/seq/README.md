# SEQ (Sound Sequence) Format

**Extension:** `.seq`
**Found in:** `res/audio/scripts/` of one early client; 466 files

## Overview

A SEQ file says how a sound plays: which sound, how long, how loud, whether it loops, and
from how far it is heard. The sounds are the `.ogg` files in the other folders of
`res/audio/`. This is the audio setup from before the game used FMOD event projects.

No client that we have reads these files. The 1.10.64 exe only knows the extension: `.seq`
is type 1 in its table of resource types (`0x0184d840`), and that is the string's only use.
They were made with NetDevil's `SequenceEditor.exe`, which lies next to the client the files
come from. The field names are the labels in its windows.

## Binary Layout

The editor saves its structures as they are in memory, so addresses and values of the moment
come along.

```
Offset  Type     Field                Seen in the files
0x00    u32      version              1
0x04    u32      address              of the editor
0x08    u32      kind                 1 sound (415), 3 music script (41), 2 placed sound (9),
                                      0 none (1); see below
0x0C    f32x3    position             0, except in 12 files
0x18    f32      loop restart delay   0, or 7, 12, 13
0x1C    f32      loop random delay    0, or whole numbers from 6 to 50
0x20    f32      start time           state of a sequence saved while it played (6 files)
0x24    f32      length               seconds
0x28    f32x4    playing state        volcano1.seq only
0x38    f32      next start           state while playing (14 files)
0x3C    u32      loop                 0 or 1 (90)
0x40    f32      inner sound cone     20, 5, 10, ...
0x44    f32      outer sound cone     100, 20, 30, ...
0x48    u32      address              of the editor
then per sound, to the end of the file (148 bytes each; the count is not stored):
+0x00   wchar_t[64]  name             no folder, no extension; then 0xFD or 0x00 filler
+0x80   f32          start time       0, or 0.07 to 0.84
+0x84   f32          frequency        percent; 100 in nearly every file
+0x88   f32          frequency random 0, or whole numbers up to 25
+0x8C   f32          volume           percent; 100, 17, 20, 40, ...
+0x90   f32          volume random    0, or 3, 4, 11, 12, 21
```

In 343 of the 424 files whose one sound we have, the length equals the `.ogg`'s duration to
within 0.02 s.

**Kind.** The editor keeps the game's sound code of that time (`soundsequence.cpp`), which says
what the numbers are: it has 512 slots for playing sequences, and `kind` is the slot's type.

| Kind | Meaning | Files |
|------|---------|-------|
| 0 | The slot is free. A sequence saved while it was not loaded | 1 |
| 1 | A sound without a place | 415 |
| 2 | A sound with a place in the world: `position` counts | 9 |
| 3 | A music script ("Music Script" in the editor); it can have a place too | 41 |

Setting a position works for kinds 2 and 3 only (`0x00417d30`). Loading a file (`0x00416a80`)
keeps its kind only if it is 3. Otherwise whoever plays the sequence says which kind it is, so
the 1 or 2 in a file only shows how it was last used. Nine of the twelve files with a position
are the ones of kind 2.

The loader reads the first sound record only. 454 files have one sound, 7 have none, and 5 have one or two extra empty records.

A `<project>.fev.seq` next to an FMOD project is something else: a single 4-byte number. The
reader rejects it.

## Round trip

All 465 distinct files of this format round-trip byte for byte.
