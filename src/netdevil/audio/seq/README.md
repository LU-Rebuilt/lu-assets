# SEQ (Sound Sequence) Format

**Extension:** `.seq`
**Found in:** `res/audio/scripts/` of one early client; 466 files

## Overview

A SEQ file says how a sound plays: which sound, how long, how loud, whether it loops, and
from how far it is heard. The sounds are the `.ogg` files in the other folders of
`res/audio/`. This is the audio setup from before the game used FMOD event projects.

No client that we have reads these files. The 1.10.64 exe only knows the extension: `.seq`
is type 1 in its table of resource types (`0x0184d840`), and that is the string's only use.
The older builds shipped alongside the files hold the string just once too. So the field
meanings below come from the files, and the fields the files do not explain are named by
offset.

## Binary Layout

```
Offset  Type     Field             Seen in the 466 files
0x00    u32      version           1
0x04    u32      saved pointer     a memory address of the saving program
0x08    u32      kind              1 (415), 3 (41), 2 (9), 0 (1); see below
0x0C    f32x3    position          0, except in 12 files
0x18    f32      unknown_18        0, or 7, 12, 13
0x1C    f32      unknown_1c        0, or whole numbers from 6 to 50
0x20    f32      unknown_20        0, or seconds no longer than the length (6 files)
0x24    f32      length            seconds
0x28    f32x4    unknown_28        0, except in volcano1.seq
0x38    f32      unknown_38        0, except in 14 files
0x3C    u32      loop              0 or 1 (90)
0x40    f32      min distance      20, 5, 10, ...
0x44    f32      max distance      100, 20, 30, ...
0x48    u32      saved pointer     as above
then per sound, to the end of the file (148 bytes each; the count is not stored):
+0x00   wchar_t[64]  name          no folder, no extension; then 0xFD or 0x00 filler
+0x80   f32          start time    0, or 0.07 to 0.84
+0x84   f32          volume        100 in nearly every file
+0x88   f32          unknown_88    0, or whole numbers up to 25
+0x8C   f32          volume 2      100, 17, 20, 40, ...
+0x90   f32          unknown_90    0, or 3, 4, 11, 12, 21
```

What the names rest on:

- **length:** in 343 of the 424 files whose one sound we have, it equals the `.ogg`'s
  duration to within 0.02 s.
- **loop:** set for the ambient and music files and the ones named `*_looping`, not for the
  one-shot effects.
- **kind:** 2 is only used by files with a world position (spaceship sounds, a river, a
  waterfall). 3 is used for music (`A6_long`, `BuildChallengeConcept1`, `Music_bboys_theme`).
- **min / max distance:** the second is the larger one in all but 9 files (`Bouncers*.seq`
  has 45 and 20), and both are in the range of the game's 3D sound distances.
- **volume / volume 2:** both stay between 0 and 100. Which one is the sound's and which is
  the whole sequence's is not known.

454 files have one sound, 7 have none, and 5 have one or two extra empty records.

`res/audio/NDAudio/Cinematics/Cinematics.fev.seq` is 4 bytes long and not this format; the
reader rejects it.

## Round trip

All 465 distinct files of this format round-trip byte for byte.
