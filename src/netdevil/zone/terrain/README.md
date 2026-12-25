# RAW Terrain Heightmap Format

**Extension:** `.raw`
**Used by:** The LEGO Universe client for terrain geometry, texturing, and decoration placement in zones

## Overview

RAW terrain files contain chunked heightmap data with per-chunk texture layers, color maps, light maps, blend maps, and decoration placements (flairs). The terrain is divided into a grid of chunks, each with its own heightmap and texture data.

## Binary Layout

### File Header

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    2     u16       version
0x02    1     u8        dev_flag — development/debug flag
0x03    4     u32       chunk_count
0x07    4     u32       chunks_width — chunks along Z
0x0B    4     u32       chunks_height — chunks along X
```

### Per Chunk

```
Offset  Size      Type        Field
------  ----      ----        -----
+0x00   4         u32         chunk_id
+0x04   4         u32         width — heightmap width in samples
+0x08   4         u32         height — heightmap height in samples
+0x0C   4         f32         offset_x — chunk world X offset
+0x10   4         f32         offset_z — chunk world Z offset
(version < 32):
+0x14   4         u32         shader_id
+var    16        u32[4]      texture_ids — terrain layer texture indices
+var    4         f32         scale
+var    W*H*4     f32[]       heightmap — `height` rows of `width` floats (see below)
(version >= 32):
+var    4         u32         color_map_res
(version < 32): color_map_res = width
+var    R*R*4     u8[]        color_map — BGRA per texel, RGBA below version 32 (R = color_map_res)
+var    4         u32         light_map_size
+var    N         u8[N]       light_map — baked lighting data
(version >= 32):
+var    4         u32         tex_map_res
+var    T*T*4     u8[]        texture_map — the same (T = tex_map_res)
+var    1         u8          texture_settings
+var    4         u32         blend_map_size
+var    B         u8[B]       blend_map — DDS texture splatting data
+var    4         u32         flair_count
+var    36*F      struct[]    flairs — decoration objects (F = flair_count)
(version >= 32):
+var    R*R       u8[]        scene_map — per-texel scene ID
(version < 32):
+var    (R+1)^2   u8[]        scene_map — version 31: the client keeps the inner R*R;
                              below 31: read and skipped, the client's map is zeros
                              (RAWReadSceneMap @ 01014200; R = width - 1)
```

### Heightmap axes

`heightmap[row * width + col]` is the height at world
`x = offset_x + row * scale`, `z = offset_z + col * scale`. Rows run along X (`height`
of them) and columns along Z (`width` of them). The client builds each cell from the
triangles (r,c) (r,c+1) (r+1,c) and (r+1,c) (r,c+1) (r+1,c+1), which face up. Sources in
legouniverse.exe: `HeightFieldChunk::BuildChunkFullMesh` (0x01073430),
`TerrainManager::PointToChunk` (0x010660c0) and `GetHeightFieldValue` (0x01069330).
`terrain_generate_mesh` follows this. Before 2026-12-16 it swapped the axes, so the
terrain was mirrored across each chunk's diagonal.

The chunks are in the same order: chunk `i` is number `i % chunks_width` along Z and
`i / chunks_width` along X (all 39 terrain files of 1.10.64; the ones that are not square,
such as `earthgauntlet.raw` with 9 x 15, settle which is which).

The header's third byte (`dev_flag`) is 0 in every terrain file. When it is not, the
client reads nothing else from the file (ReadNewTerrainFormat @ 0103b920); `terrain_parse`
throws for such a file, and for any short read or leftover bytes.

### TerrainFlair (36 bytes)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       id
0x04    4     f32       scale
0x08    12    f32[3]    position (x, y, z)
0x14    12    f32[3]    rotation — Euler angles (radians)
0x20    4     u8[4]     color — RGBA
```

## Version

Terrain files have a u16 version field at offset 0x00. Version 32 is a major threshold that changes the per-chunk layout:

| Version | Layout differences |
|---------|-------------------|
| < 32 | `shader_id` and `texture_ids[4]` present; `color_map_res` = chunk width |
| >= 32 | Separate `color_map_res`, `tex_map_res`, `texture_settings`, `blend_map`, and `scene_map` per chunk |

All shipped LU client terrain files use version >= 32 with the extended chunk format.
Versions 30 and 31 appear in pre-release clients; their scene map is (width)^2 bytes per
chunk, not one byte.

## Key Details

- Little-endian byte order
- No magic number; version field is the first 2 bytes
- Heightmap values are raw float elevations
- The client's color and texture maps are BGRA textures (`0x0101a235`). It copies those of
  version 32 as they are and swaps red and blue of older ones (`0x0102e684`, `0x0103ac1a`).
  `terrain_parse` gives RGBA for both
- The maps are stored like the heights, `map[x * R + z]`: neighbouring chunks only match
  at their edges that way round
- Blend maps contain embedded DDS data for texture splatting
- Flairs are terrain decorations (rocks, plants, etc.) with transform and tint
- Version 32+ adds separate texture map, blend map, and scene map per chunk

## References

- DarkflameServer PR #1910 terrain math (github.com/DarkflameUniverse/DarkflameServer)
- Ghidra RE of legouniverse.exe
