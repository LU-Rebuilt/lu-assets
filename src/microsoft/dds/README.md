# DDS (DirectDraw Surface) Format

**Extension:** `.dds`
**Used by:** The LEGO Universe client for its textures (diffuse, normal and specular maps, UI images)

## Overview

DDS is Microsoft's standard texture container for DirectX. LU uses DXT1, DXT3 and DXT5
block-compressed textures and uncompressed RGB/ARGB, with or without mipmaps, plus a few
cube maps and volume textures.

lu-assets parses the 128-byte header (`dds_parse_header`) and leaves the surface data to
the renderer. `dds_write` rebuilds the header from the struct and appends the surface
bytes it is given, so header edits are written; changing pixels means re-encoding the
surface data yourself.

## Binary Layout

```
Offset  Size  Type            Field
------  ----  ----            -----
0x00    4     u32             magic — 0x20534444 ("DDS ")

--- DDS Header (124 bytes) ---
0x04    4     u32             size — must be 124
0x08    4     u32             flags
0x0C    4     u32             height
0x10    4     u32             width
0x14    4     u32             pitch_or_linear_size
0x18    4     u32             depth
0x1C    4     u32             mip_map_count
0x20    44    u32[11]         reserved1

--- DDS Pixel Format (32 bytes, embedded at offset 0x4C) ---
0x4C    4     u32             pf_size — must be 32
0x50    4     u32             pf_flags
0x54    4     u32             four_cc — FourCC code (DXT1/DXT3/DXT5/DX10)
0x58    4     u32             rgb_bit_count
0x5C    4     u32             r_bit_mask
0x60    4     u32             g_bit_mask
0x64    4     u32             b_bit_mask
0x68    4     u32             a_bit_mask

0x6C    4     u32             caps
0x70    4     u32             caps2 — 0x200 cube map (+0xFC00 face bits), 0x200000 volume
0x74    4     u32             caps3
0x78    4     u32             caps4
0x7C    4     u32             reserved2

--- Surface data ---
0x80    ...                   every face, each with its full mip chain (and every slice
                              of a volume texture); a DX10 file has a 20-byte extended
                              header first
```

### FourCC codes

```
Value        Hex          Description
-----        ---          -----------
"DXT1"       0x31545844   BC1 — 8 bytes per 4x4 block, 1-bit alpha
"DXT3"       0x33545844   BC2 — 16 bytes per 4x4 block, explicit 4-bit alpha
"DXT5"       0x35545844   BC3 — 16 bytes per 4x4 block, interpolated alpha
"DX10"       0x30315844   Extended header follows (not used by LU)
```

### Pixel format flags

```
Flag                Value       Description
----                -----       -----------
DDPF_ALPHAPIXELS    0x00001     Alpha channel present
DDPF_FOURCC         0x00004     FourCC code valid (compressed)
DDPF_RGB            0x00040     Uncompressed RGB data
DDPF_LUMINANCE      0x20000     Luminance data
```

## Surface size

The reader computes `DdsFile::surface_size`, the bytes of surface data the header
describes: for each mip level (`mip_map_count`, or 1 when it is 0), `max(1, (w+3)/4) *
max(1, (h+3)/4)` blocks of 8 (DXT1) or 16 (DXT2-5) bytes, or `ceil(w * bits / 8) * h`
bytes uncompressed, times the volume depth, halving each dimension per level (never
below 1), times the number of cube faces. `DdsFile::truncated()` is true when the file
holds less than that. Formats it cannot size (other FourCCs, DX10) give 0.

## Version

DDS has no version field. The format is identified by its magic number and the fixed
124-byte header. No LU file has a DX10 extended header.

## Corpus results

The client history has 22,776 distinct files named `.dds`. One is not a DDS:
`gnarledbarktest512_new_desat_full.dds` (0.179.12) is a Photoshop PSD. The other 22,775
parse, and header plus surface bytes write back byte-identical.

| Format | Files |
|---|---|
| DXT5 | 18,256 |
| DXT1 | 2,198 |
| DXT3 | 1,659 |
| 32-bit A8R8G8B8 | 393 |
| 24-bit R8G8B8 | 256 |
| 16-bit R5G6B5 | 12 |
| 32-bit X8R8G8B8 | 1 |

- 6,146 files have a mip chain; 16,629 are a single level.
- 9 are cube maps (all six faces) and 8 are volume textures.
- 22,773 files hold exactly the surface data their header describes. Two copies in the
  1.9.76 dump are cut short: `mesh/creatures/strom01.dds` ends 103 bytes early and
  `mesh/env/env_nim_ag_spiderentrancecolor.dds` 213,473 bytes early; the other clients'
  copies of these textures are complete. `roundtrip_sweep` reports them as QUIRK.
- `reserved1` and `reserved2` mean nothing to Direct3D or the client. Some programs sign
  their files there; otherwise `reserved1` is zero. NVIDIA Texture Tools: `reserved1[9]` =
  "NVTT" (0x5454564E) and `reserved1[10]` = its version, 0x20003 (2.0.3) in 4,444 files
  and 0x20007 (2.0.7) in 53. Fan-made files (a 1.11 patch of today) have "GIMP-DDS" and a
  version in `reserved1[0..2]` (151) or "IMAGEMAGICK" (20).
- 4 files have the ASCII bytes "DDSX" in `caps3` and 0xFFFFFFFF in `caps4` and
  `reserved2`: `env_sky_won_gnar_miket.dds`, `trailtester7.dds`, `debugradius.dds` and
  `env_lava_diffuse_test.dds`. Three of them also have 0x200 in `rgb_bit_count`, which DXT5
  does not use. Which program did this cannot be told from the files; no program in the
  clients or their development tools has the mark in it. Nothing reads it.

## Key Details

- Little-endian byte order
- Header is always 124 bytes; pixel format struct is always 32 bytes
- Surface data starts at offset 0x80
- Standard Microsoft format; no LU-specific modifications

## References

- Microsoft DDS documentation: https://learn.microsoft.com/en-us/windows/win32/direct3ddds/dx-graphics-dds-packing

## Pictures

`dds_decode` (`dds_pixels.h`) unpacks the largest level to RGBA: DXT1, DXT3, DXT5 and
uncompressed 16, 24 and 32 bit. For the UI's pictures the client takes DXT1, DXT3, DXT5, 32 bit,
24 bit and 8-bit alpha; no file of the last kind exists.

The client does not refuse a file that is shorter than its header says: the missing part of the
picture shows whatever was in memory. `dds_decode` throws a `DdsError` that names both sizes.
Tools that load DDS files another way should call `dds_require_complete` after
`dds_parse_header`. `dds_encode_rgba` makes an uncompressed 32-bit file, a kind the
client's UI uses too (155 of its `.dds`).
