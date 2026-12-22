# NFF (Gamebryo Font) Format

**Extension:** `.nff`
**Found in:** `res/fonts/`; 6 files (`Arial_14`, `Arial_16`, `ArialRoundedMTBold_A_14`/`35`/`40`, `LucidaConsole_10`)

## Overview

An NFF file is a font drawn into textures, plus where each character is. The 1.10.64 client
loads these six by name (`0x0109e62c`). The game's normal UI text comes from its
[`.gfx`](../../scaleform/gfx/README.md) files instead.

## Binary Layout

Little-endian. Read by `NiFont` (`0x00841170`, textures `0x00840690`).

```
u32        magic "NFF\0"
u32        version: 3
u32        name length, then the name and a NUL (the length does not count the NUL)
u32        point size (14 in Arial_14)
u32        line height, in pixels
u16        widest character, u16 tallest character, in pixels
u32        flags: 0x1 bold, 0x4 strikeout, 0x8 underline, 0x1000 antialiased
u32        glyph count
u16[count] characters (UTF-16)
u8[count]  which texture each one is in
u16[4] x count   left, top, right, bottom in that texture, in pixels
u32        texture count
per texture:
  u32 width, u32 height, u32 bits per pixel
  width * height * bits / 8 bytes of pixels, top row first
```

The client also accepts versions 1 and 2, which are laid out differently. No client file has
them, so the reader does not either.

## What the client files contain

- 96 characters: U+9FBF (drawn as an empty box, for characters the font lacks), then space
  to `~`.
- One 32-bit texture of 256x128 to 1024x512 pixels. Every pixel is white; the shape is in
  the alpha byte, the last of the four. Without the antialiased flag alpha is only 0 or 255.

## Round trip

All 6 files round-trip byte for byte.
