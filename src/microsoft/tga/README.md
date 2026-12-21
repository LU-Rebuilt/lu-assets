# TGA (Truevision TGA) Format

**Extension:** `.tga`
**Used by:** The LEGO Universe client, mostly for UI textures (`textures/ui`), plus a few
flair, minifig and environment textures

## Overview

TGA is Truevision's raster image format. lu-assets has two readers:

- `tga_load` decodes the pixels to RGBA with stb_image (one-way).
- `tga_parse` reads the container area by area (header, image ID, color map, stored
  pixel data, extension/developer bytes, footer) without decoding pixels, and
  `tga_write` rebuilds the file from those fields. `tga_parse` throws when an area runs
  past the end of the file or RLE packets do not decode to `width * height` pixels;
  `tga_write` throws when an area does not match the header fields that size it.

## Binary Layout (TGA 2.0)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    1     u8        id_length — length of image ID field
0x01    1     u8        color_map_type — 0=none, 1=present
0x02    1     u8        image_type — 0=none, 1=mapped, 2=truecolor, 3=grey; 9/10/11 = RLE
0x03    2     u16       color_map_first — first palette entry index
0x05    2     u16       color_map_length — palette entries
0x07    1     u8        color_map_depth — bits per palette entry
0x08    2     u16       x_origin
0x0A    2     u16       y_origin
0x0C    2     u16       width
0x0E    2     u16       height
0x10    1     u8        pixel_depth — bits per pixel (8, 16, 24, or 32)
0x11    1     u8        image_descriptor — bits 0-3 alpha bits, bit 4 right-to-left,
                        bit 5 top-to-bottom
0x12    var   u8[]      image_id — id_length bytes
+var    var   u8[]      color_map — color_map_length * ceil(color_map_depth/8) bytes,
                        only when color_map_type is 1
+var    var   u8[]      pixel data — width*height pixels of ceil(pixel_depth/8) bytes;
                        for RLE types, packets: a count byte (bit 7 = run, low 7 bits =
                        pixels - 1), then one pixel (run) or that many pixels (raw)
+var    var   u8[]      extension / developer areas (optional)
end-26  4     u32       extension_offset — absolute, 0 = none   } TGA 2.0 footer,
end-22  4     u32       developer_offset — absolute, 0 = none   } optional
end-18  18    char[18]  "TRUEVISION-XFILE.\0"                    }
```

## Version

No version field. A file is TGA 2.0 when it ends with the 26-byte footer, else it is an
original TGA file.

## Corpus results

The client history has 339 distinct `.tga` files. All 339 parse and write back
byte-identical.

| Image type | Bits | Files |
|---|---|---|
| 2 truecolor | 24 | 226 |
| 2 truecolor | 32 | 108 |
| 2 truecolor | 16 | 1 |
| 3 greyscale | 8 | 2 |
| 10 RLE truecolor | 24 | 2 |

- No file has an image ID or a color map.
- 335 files end with a TGA 2.0 footer whose extension and developer offsets are both 0,
  and nothing sits between the pixel data and the footer. The other 4 end right after
  the pixel data.
- Origin: 69 files are stored top-to-bottom (descriptor bit 5), the rest bottom-to-top.

By folder: 253 in `textures/ui`, 36 in `mesh/flair`, 17 in `textures/hf`, 16 in
`textures/env`, 6 each in `textures/minifig` and `mesh/minifig`, 2 each in
`textures/bbb` and `mesh/env`, 1 elsewhere.

## Key Details

- Little-endian byte order
- No magic number (identified by extension or header validation)
- Standard Truevision format; no LU-specific modifications

## References

- Truevision TGA specification (version 2.0)
- stb_image (github.com/nothings/stb) — decoding library
