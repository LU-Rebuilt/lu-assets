# LVL (Scene/Level) Format

**Extension:** `.lvl`
**Used by:** The LEGO Universe client to define individual scenes within a zone, containing objects, environment settings, and particle placements

## Overview

LVL files use a chunked binary format where each section begins with a 20-byte "CHNK" header. A zone is composed of multiple LVL scenes referenced by the parent LUZ file. Each LVL contains environment lighting, placed objects with LDF configs, and particle system placements.

## Binary Layout

### CHNK Header (20 bytes, repeated per chunk)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       magic — 0x4B4E4843 ("CHNK")
0x04    4     u32       chunk_id (1000, 2000, 2001, or 2002)
0x08    2     u16       header_version
0x0A    2     u16       data_version
0x0C    4     u32       total_size — full chunk size INCLUDING this 20-byte header
0x10    4     u32       data_offset — absolute file offset where chunk payload begins
```

Next chunk starts at: chunk_position + total_size.

### Chunk 1000 — File Info Block (FIB)

Contains file version and revision. Used to determine field presence in other chunks.

### Chunk 2000 — Environment

```
Lighting info:
  f32 blend_time (version >= 45)
  f32[3] ambient, f32[3] specular, f32[3] upper_hemisphere
  f32[3] light_position
  Draw distances (version >= 39): fog_near, fog_far, post_fog, static/dynamic obj dist
  Cull values (version >= 40): per-group min/max distances
  f32[3] fog_color (version >= 31)
  f32[3] directional_light (version >= 36)

Skydome info:
  u4_str filename — main skydome NIF path
  u4_str sky_layer_filename (version >= 34)
  u4_str ring_layer[4] — ring/cloud layer NIFs

Editor settings (version >= 37):
  Saved color palette entries (f32 r, g, b each)
```

### Chunk 2001 — Objects

```
Per object:
  u64     object_id
  u32     lot — LEGO Object Template ID
  u32     node_type (version >= 38, see LvlNodeType enum)
  u32     glom_id (version >= 32)
  f32[3]  position (x, y, z)
  f32[4]  rotation (w, x, y, z — stored WXYZ in file, converted to XYZW)
  f32     scale
  u32     config_char_count
  u16[N]  config_string — UTF-16LE, parsed as text LDF (key=type:value pairs)
  Render technique (version >= 7):
    char[64] technique_name
    Per attribute:
      char[64] name, u32, u8, f32[16]
      (the client reads 16 floats here — lu_formats' lvl.ksy says 4; no known
       file has a render technique)
```

### Chunk 2002 — Particles

```
Per particle (SceneLoader::LoadParticles @ 01048320):
  s16     priority (version >= 43)
  f32[3]  position
  f32[4]  rotation (w, x, y, z — WXYZ in file)
  u4_wstr effect_names — semicolon-separated PSB paths
  version < 46:  u16 (read and ignored)
  version >= 46: u4_wstr config — LDF config string
The client stops at the first particle whose effect_names is empty.
```

### Old (unchunked) layout

Files that do not start with "CHNK" are read in one pass (SceneLoader::LoadLvlFile):

```
u16 version, u16 (ignored)
version >= 32: u8 no_editor_settings
version >= 37: u32 revision
lighting, skydome (same layout as in chunk 2000)
version >= 37 and no_editor_settings == 0: editor settings
version >= 3:  u32 count, objects
version >= 5:  u32 count, sounds — f32[3] position, then
               version >= 35: u4_wstr config; before: wchar[260] name
version >= 5:  particles (before version 44 the file may end before them)
```

## Versions

LVL files use a **chunked format** where each chunk has independent versioning via the CHNK header's `header_version` and `data_version` fields. Chunk 1000 (File Info Block) contains the overall file version and revision.

Known chunk IDs and their roles:

| Chunk ID | Name | Description |
|----------|------|-------------|
| 1000 | FIB | File Info Block -- file version and revision |
| 2000 | Environment | Lighting, fog, skydome, editor settings |
| 2001 | Objects | Placed objects with LDF configs |
| 2002 | Particles | Particle system placements |

The `data_version` within each chunk controls which fields are present. Key version thresholds for chunk 2000 (Environment):

| Version | Feature |
|---------|---------|
| >= 31 | Fog color |
| >= 34 | Sky layer filename |
| >= 36 | Directional light |
| >= 37 | Editor color palette |
| >= 39 | Draw distances (fog near/far, object distances) |
| >= 40 | Per-group cull distances |
| >= 45 | Blend time |

For chunk 2001 (Objects): `node_type` present at version >= 38, `glom_id` at version >= 32, render technique at version >= 7.

## Key Details

- Little-endian byte order
- Magic: `0x4B4E4843` ("CHNK") at the start of every chunk
- The FIB chunk (first in the file) gives the other chunks' offsets; 0 means absent
- Config strings are UTF-16LE on disk and kept losslessly as UTF-8 (`config_text`),
  then parsed with the client's rules (`ldf_parse_name_value`)
- Lighting: blend time (>= 45), ambient, specular, upper hemi, light position (a vec3
  in every version), then from 31 fog near/far (31-38) or draw distances (>= 39, cull
  groups >= 40) and fog colour, directional colour (>= 36), spawn point (< 42)
- `node_type` is kept as stored; the client uses values 0-10 and treats others as 1
- Object and particle chunks end in 1-16 bytes of 0xCD padding; anything else, a short
  read or bytes after the last chunk make `lvl_parse` throw
- Rotation quaternions are stored as WXYZ in the file but typically used as XYZW
- Verified against legouniverse.exe: ReadLvlObjectData @ 0103ba20

## References

- lcdr/lu_formats lvl.ksy (github.com/lcdr/lu_formats)
- DarkflameServer Zone.cpp LoadLevel() (github.com/DarkflameUniverse/DarkflameServer)
