# PKG (Fork Particle Package) Format

**Extension:** `.pkg` (functions and types are called `frkpkg`, to keep them apart from the
client's `.pk` archives)
**Found in:** `res/forkp/effects/...` of one early client; 8 files

## Overview

A package is an effect saved from Fork Particle's editor together with every texture and
model it uses, so it can be opened on another computer. The LU client does not read them.

## Binary Layout

Entries follow each other to the end of the file. There is no file header.

```
Offset  Size  Type      Field
0x00    32    char[32]  file name, NUL, then leftover bytes of the editor
0x20    4     u32       size of the entry, header included; the next entry starts there
0x24    4     u32       header size: 0x40
0x28    4     u32       type: 1 .peb effect, 4 .x model (DirectX), 7 .tga texture
0x2C    20              0
0x40    ...             the file, padded with zeros to a multiple of 32 bytes
```

The effect is a [`.peb`](../peb/README.md) project. It comes first, then its models, then its textures. The length of a file without its
padding is not stored, so an extracted file can be up to 31 zero bytes too long. `.peb`,
`.x` and `.tga` readers do not mind.

## Round trip

All 8 files round-trip byte for byte.
