# PSB (Particle System Binary) Format

**Extension:** `.psb`
**Used by:** LEGO Universe client, under `forkp/effects/`. A 1.10.64 client has 11,366; there are 13,611 distinct files across all the clients and leaks checked.
**Origin:** Fork Particle SDK (no public documentation exists)

## Overview

A .psb is one Fork Particle emitter. It is a memory image of the runtime's emitter info, a fixed 0x1a4-byte record. The info's pointers are stored as byte offsets, and the data they point at follows the info. LU loads a file into memory unchanged (`ParticleSystem::sub_010c8f60` @ 0x010c8f60), then calls `frkPPropertyPrepare` (0x007cedf0). That function adds the image's address to each offset whose count is non-zero.

`psb_parse` accounts for every byte of the file, and throws `PsbError` if any byte is left over or any offset runs past the end. `psb_write` places every structure at its stored offset. All 13,611 files round-trip byte for byte (`roundtrip_sweep`). `psb_relayout` recomputes every offset in MediaFX's export order. That reproduces 13,605 of the files exactly; the other 6 are described under [Animation track](#animation-track-at-0x13c).

## RE Sources

| Source | What it shows |
|--------|---------------|
| legouniverse.exe `frkPPropertyPrepare` 0x007cedf0 | Every count/offset pair in the info |
| legouniverse.exe `_frkPAnmPrepare` 0x007cfe20, `_frkAnmParseImage` 0x007cfcd0 | The animation track and its keys, whose offsets are relative to the track and the key |
| legouniverse.exe `_frkPathPrepare` 0x007c8310 | The path curve's point and segment offsets |
| legouniverse.exe `frkPAnmProcess` 0x007cef70 | What each track flag interpolates |
| legouniverse.exe `sub_01092450`, `sub_010cdbf0` | The info fields LU's own emitter copies, and how it decodes the flags |
| legouniverse.exe `sub_01093fc0` | Point-force physics |
| legouniverse.exe `sub_01092380`, `sub_010c7a80` (ParticleSubmitBuffer) | Blend mode to render batch, and each batch's NiAlphaProperty |
| legouniverse.exe `ParticleSystem::sub_010c8610` | The effect .txt parser |
| mediafx.exe `FUN_00417570` | The PSB exporter: writes 0x00–0x0f and lays out every structure |
| mediafx.exe `FUN_0041d820` | The PSB importer: checks the format version, assigns the emitter serial |
| mediafx.exe `FUN_004636d0`, `FUN_0045a840` | Blend mode names |
| mediafx.exe `FUN_004179b0` | The text serializer: the `*TAG` names |
| mediafx.exe `FUN_0046f890` (CEmitterStatsDlg) | MediaFX's UI label for each field |
| Particle Studio CustomDataDLL.dll `FUN_10001500`, `FUN_10001aa0` | The type-3 custom data chunk |
| Corpus | 13,611 distinct .psb files from every client and leak on hand |

## Binary Layout

All values are little-endian. Offsets in this section are from the start of the info. For the file's own info, that is the start of the file.

### Header (0x00-0x0F, 16 bytes)

MediaFX's exporter writes 0x00, 0x04 and 0x0c as constants (`FUN_00417570`: `info[0] = 0x50; info[1] = 0x1a4; info[3] = 0x70`). Nothing in legouniverse.exe reads these 16 bytes. The Fork runtime only copies the info whole (`frkPropertyCopy`, `frkPAnmProcess`), and LU's emitter code starts reading at 0x10.

| Offset | Type | Field | Notes |
|--------|------|-------|-------|
| 0x00 | u32 | header_size | Always 80. A constant of the exporter |
| 0x04 | u32 | data_size | Always 420 (0x1a4), the info's size. The reader uses it to reject files that are not emitters |
| 0x08 | u32 | particle_id | MediaFX's emitter serial: a session counter (`DAT_005a1570`), incremented for each emitter MediaFX creates or imports. The exporter never sets it. It is not the emitter's index in its effect: it matches the file name's trailing number in only 343 of 11,366 1.10.64 files |
| 0x0C | u32 | section_offset | Format version. 112 in 13,588 files: every file of every LEGO-made client and of the njhub2 leak. 116 (19 files) and 111 (4) occur only in the fan-made Superior Universe and Fire Temple 1.11 patches, so they come from other Fork editor builds; the layout is the same in all of them. MediaFX's importer (`FUN_0041d820`) refuses anything but 112 with "PSB format not up to date." |

### Color Block (0x10-0x4F, 64 bytes)

| Offset | Size | Type | Tag | Field | MediaFX UI Label |
|--------|------|------|-----|-------|-----------------|
| 0x10 | 16 | f32x4 | *PICOLOR | initial_color | "Initial color" |
| 0x20 | 16 | f32x4 | *PTCOLOR1 | trans_color_1 | "Transitional color 1" |
| 0x30 | 16 | f32x4 | *PTCOLOR2 | trans_color_2 | "Transitional color 2" |
| 0x40 | 16 | f32x4 | *PFCOLOR | final_color | "Final color" |

### Particle Properties (0x50-0x6B, 28 bytes)

| Offset | Size | Type | Tag | Field | MediaFX UI Label |
|--------|------|------|-----|-------|-----------------|
| 0x50 | 4 | f32 | *PCOLORRATIO | color_ratio_1 | "Color life percentage1" |
| 0x54 | 4 | f32 | *PCOLORRATIO2 | color_ratio_2 | "Color life percentage2" |
| 0x58 | 4 | f32 | *PLIFEMIN | life_min | "Minimum particle life" |
| 0x5C | 4 | f32 | *PLIFEVAR | life_var | "Life variance" |
| 0x60 | 4 | f32 | *PVELMIN | vel_min | "Minimum initial velocity" |
| 0x64 | 4 | f32 | *PVELVAR | vel_var | "Velocity variance" |
| 0x68 | 4 | u32 | *PFLAGS | flags | "Bit property flags" |

### Scale Properties (0x6C-0x78, 16 bytes)

| Offset | Size | Type | Tag | Field | MediaFX UI Label |
|--------|------|------|-----|-------|-----------------|
| 0x6C | 4 | f32 | *PISCALE | initial_scale | "Initial scale" |
| 0x70 | 4 | f32 | *PTSCALE | trans_scale | "Transitional scale" |
| 0x74 | 4 | f32 | *PFSCALE | final_scale | "Final scale" |
| 0x78 | 4 | f32 | *PSCALERATIO | scale_ratio | "Scale life percentage" |

### Rotation + Drag (0x7C-0x84, 12 bytes)

| Offset | Size | Type | Tag | Field | MediaFX UI Label |
|--------|------|------|-----|-------|-----------------|
| 0x7C | 4 | f32 | *PROTMIN | rot_min | "Minimum rotation". Spin in radians per second; also the starting angle |
| 0x80 | 4 | f32 | *PROTVAR | rot_var | "Rotation speed variance". The other end of the range |
| 0x84 | 4 | f32 | *PDRAG | drag | "Drag coefficient variance" |

### Scale Vector (0x88-0x97, 16 bytes)

| Offset | Size | Type | Tag | Field | Notes |
|--------|------|------|-----|-------|-------|
| 0x88 | 16 | f32x4 | *SCALE | scale[4] | "Minimum scale" in MediaFX. The sprite's width and height: the first 2 components, times the engine constant 0.5 and the particle's size, reach from its centre to its edges. Component 3 not read by LU; component 4 is the vector's padding. |

### Rotation Vector (0x98-0xA7, 16 bytes)

| Offset | Size | Type | Tag | Field | Notes |
|--------|------|------|-----|-------|-------|
| 0x98 | 16 | f32x4 | *ROTATION | rotation[4] | Only [0] used, converted deg-to-rad. Components 1-3 always 0. |

### Tint Color (0xA8-0xB7, 16 bytes)

| Offset | Size | Type | Tag | Field | MediaFX UI Label |
|--------|------|------|-----|-------|-----------------|
| 0xA8 | 16 | f32x4 | *TINT | tint | "Tint color" |

### Scale Variation (0xB8-0xC3, 12 bytes)

| Offset | Size | Type | Tag | Field | MediaFX UI Label |
|--------|------|------|-----|-------|-----------------|
| 0xB8 | 4 | f32 | *ISCALEMIN | iscale_var | "IScale variation" |
| 0xBC | 4 | f32 | *TSCALEMIN | tscale_var | "TScale variation" |
| 0xC0 | 4 | f32 | *FSCALEMIN | fscale_var | "FScale variation" |

### Emitter Properties (0xC4-0xEB, 40 bytes)

| Offset | Size | Type | Tag | Field | MediaFX UI Label | Notes |
|--------|------|------|-----|-------|-----------------|-------|
| 0xC4 | 4 | f32 | *ESIMLIFE | sim_life | "Emitter simulation life on create" | Designer-only, not read by LU |
| 0xC8 | 4 | f32 | *ELIFE | emitter_life | "Emitter Life" | Designer-only, not read by LU. Default 100.0 |
| 0xCC | 4 | f32 | *ERATE | emit_rate | "Emission rate" | Particles per second |
| 0xD0 | 4 | f32 | *EGRAVITY | gravity | "Gravity" | Negative = downward (Y-up) |
| 0xD4 | 4 | f32 | *EPLANEW | plane_w | "Plane-W" | Emission volume width |
| 0xD8 | 4 | f32 | *EPLANEH | plane_h | "Plane-H" | Emission volume height |
| 0xDC | 4 | f32 | *EPLANED | plane_d | "Plane-D" | Emission volume depth |
| 0xE0 | 4 | f32 | *ECONERAD | cone_radius | "Emission cone radius" | Not degrees: the spread at a distance of 10 units. See [Emission volumes](#emission-volumes) |
| 0xE4 | 4 | f32 | *EMAXPARTICLE | max_particles | "Maximum particles allowed" | |
| 0xE8 | 4 | u32 | *EVOLUME | volume_type | "Emitter volume type" | The low byte is the volume, 0-12. See [Emission volumes](#emission-volumes) |

### Bounds (0xEC-0x107, 28 bytes)

| Offset | Size | Type | Tag | Field |
|--------|------|------|-----|-------|
| 0xEC | 12 | f32x3 | *BOUNDINGBOXMIN | bounds_min |
| 0xF8 | 12 | f32x3 | *BOUNDINGBOXMAX | bounds_max |
| 0x104 | 4 | i32 | *NBURST | num_burst — particles on create (an integer: 90, 50, 15, 5 seen) |


### Counts, offsets and the rest (0x108-0x1A3)

`frkPPropertyPrepare` fixes up each offset whose count is non-zero. Offsets are from the start of the file. In an animation key they are from the key's start, and only 0x118, 0x120, 0x12c, 0x134 and 0x13c are fixed up. When a count is 0, the offset still holds the value the exporter's layout gave it, and the writer keeps it.

| Offset | Type | Tag | Field | Notes |
|--------|------|-----|-------|-------|
| 0x108 | f32 | *ANMSPEED | anim_speed | Flipbook frames per second |
| 0x10C | i32 | *EBLENDMODE | blend_mode | See [Blend modes](#blend-modes) |
| 0x110 | f32 | *TDELTAMULT | time_delta_mult | Playback speed multiplier |
| 0x114 | i32 | *NUMPOINTFORCES | num_point_forces | |
| 0x118 | u32 | | forces_offset | 0x20 bytes per force |
| 0x11C | i32 | *CUSTOMDATASIZE | custom_data_size | Bytes, not a count. 412 in every file that has custom data: one 0x2c-byte chunk header plus 0x170 bytes |
| 0x120 | u32 | | custom_data_offset | 0x1a4 in the file's own info, even with no custom data. 0 in animation keys |
| 0x124 | i32 | *NUMASSETS | num_assets | |
| 0x128 | u32 | | current_asset | A runtime pointer. LU sets it to the assets pointer at load. In the file it holds the exporting tool's heap address |
| 0x12C | u32 | | assets_offset | 0x40 bytes per asset |
| 0x130 | i32 | *NUMEMISSIONASSETS | num_emission_assets | |
| 0x134 | u32 | | emission_assets_offset | |
| 0x138 | i32 | | anim_track_size | The track's size in bytes, used as a flag. 4,834 files have a track |
| 0x13C | u32 | | anim_track_offset | |
| 0x140 | f32x3 | *OFFSET | emitter_offset_x/y/z | The emitter group's offset. LU's emitter code does not read it (2,112 files set one) |
| 0x14C | u32 | | group_offset_w | Padding of that vector. 0 in every file |
| 0x150 | char[32] | | group_name | The emitter group's name |
| 0x170 | u32 | | path_flags | Non-zero means a path curve is present. 1 in 422 files, 2 in 103, 5 in 1 |
| 0x174 | i32 | | num_path_points | Number of Bezier control points |
| 0x178 | u32 | | path_points_offset | Never in the file. The exporter copies the in-memory pointer, so this holds a heap address. The control points are not stored, only the sampled curve; `_frkPathCreate`, which samples them, is never called by LU |
| 0x17C | u32 | | path_curve_offset | The sampled curve. When path_flags is 0, this holds whatever the exporting tool's info held |
| 0x180 | i32 | | num_shader_assets | 2 files have one |
| 0x184 | u32 | | shader_assets_offset | |
| 0x188 | f32 | | path_dist_min | "Minimum particle distance from path" |
| 0x18C | f32 | | path_dist_var | "Path particle distance variance" |
| 0x190 | f32 | | path_speed | "Emitter speed on path" |
| 0x194 | i32 | | num_ref_assets | Reference assets: child emitters. 30 files have them |
| 0x198 | u32 | | ref_assets_offset | Earlier versions of this README read it as an emitter-name pointer. It points at 0x40-byte asset records, whose key is the child emitter's name |
| 0x19C | f32 | | delay_min | Not read by LU (unreachable; see below) |
| 0x1A0 | f32 | | delay_max | Not read by LU (unreachable; see below) |

### Why delay_min/delay_max are never used

The Fork SDK code that reads the delay is linked into legouniverse.exe, but
nothing reaches it:
- `frkPEmitterRestart` (0x007ce020) is called only from
  `_frkSEmitterAuxBirth` (call at 0x007c736e).
- `_frkSEmitterAuxBirth` is called only from `_frkSEmitterProcess`
  (0x007c6e20, call at 0x007c6e4f).
- `_frkSEmitterProcess` is referenced only as data, from `frkPEmitterCreate`
  (0x007cbf30, at 0x007cc1f4). `frkPEmitterCreate` has no callers: LU creates
  emitters with its own code.
- `_frkPEmitterPreStart` (0x007cdf30) is called from `frkPEmitterRestart`
  and from `frkPSystemProcess` (0x007cade0), which has no callers either.

LU's own emitter code (`sub_01092450`, called from `sub_010cdbf0`) copies
other fields of the info into the instance, but not these two.

### Data order

MediaFX's exporter (`FUN_00417570`) lays out the data after the info in this order. Every LU file follows it:

1. custom data (at 0x1a4)
2. the path curve, when path_flags is set: a 0x1c-byte header, its points, then its segments
3. the animation track
4. assets
5. emission assets
6. forces
7. reference assets
8. shader assets

The file ends right after the last of these.

### Asset record (0x40 bytes)

The same record is used for assets, emission assets, shader assets and reference assets.

| Offset | Type | Field | Notes |
|--------|------|-------|-------|
| +0x00 | i32 | type | 1 = texture. LU binds the first type-1 asset as the emitter's texture (`sub_010cdbf0`) |
| +0x04 | char[40] | key | NUL-terminated. For a texture, the path under res/ (forkp\textures\dds\ is prefixed at load). For a reference asset, the child emitter's name. Bytes after the NUL are exporter leftovers, kept as they are |
| +0x2C | f32x4 | uv | u_min, v_min, u_max, v_max: the cell in a sprite sheet |
| +0x3C | u32 | data_pointer | A runtime pointer. The exporter zeroes it in the first record only, so later records hold its heap addresses |

Asset types seen:

- **Assets:** type 1 in all 30,589 records.
- **Emission assets:** 1,590 records have type 255, all byte-identical. Their key is empty, but bytes +0x08..+0x2b hold "ath" and the values 0x0056c9b5, 0x004676f0 and 0x00459fa0, which are MediaFX code and data addresses. These records are an uninitialised buffer from the exporting tool. Types 4 (89 records) and 256/65535 (from 2 files) are the same kind of leftover. LU never reads emission assets: `frkPPropertyGetEmissionAsset` has no caller, and LU's emitter code does not read 0x130/0x134. The Fork runtime only copies them between animation keys.
- **Reference assets:** +0x00 holds a heap address in every record. LU reads only the key: `sub_010ce250` looks each name up among the effect's emitters, and `sub_010d2f90` spawns that emitter from particles.

### Point force (0x20 bytes)

LU's particle physics (`sub_01093fc0`) reads:

| Offset | Type | Field | Notes |
|--------|------|-------|-------|
| +0x00 | f32x3 | position | In emitter space |
| +0x0C | f32 | strength | A force with strength 0 is skipped |
| +0x10 | f32 | radius | No effect beyond this distance |
| +0x14 | f32 | type | 0 = repel: −strength/d². 1 = attract: +strength/d². 2 = turbulence: a random vector in [−1,1]³ × strength |
| +0x18 | f32x2 | unused | Not read by LU. MediaFX's `*FORCE` line prints them |

### Custom data (at 0x120, 0x11c bytes)

The custom data is a list of chunks. Each chunk is a 0x2c-byte header (key char[32], i32 type, i32 size, i32 version) followed by `size` bytes. Particle Studio plugins write the chunks. The type is the kind of plugin, a fixed number each DLL returns from `GetPluginType`; the rest is whatever data the plugin returns.

In the 2007 Media FX the kinds are 0 version control (SourceSafe), 1 models (GeomObjectDLL), 2 sprites (RenderParticleDLL), 3 custom data, 4 import and export, 5 particle birth, 6 particle dynamics, 7 Perforce and 8 shaders; its table of plugins (`0x0058c540` in mediafx.exe) ends there. Kind 10 is what the shader plug-in writes: the parameters of the shader the emitter names. The two LU files that have it name Glow.txt, so their one float is that shader's glow setting, 0.5 unless changed.

**LU never reads custom data.** None of the `frkPChunk*` or `frkPCustomData*` accessors (0x007ced20–0x007cede0) has a caller, and LU's own emitter code does not read 0x11c or 0x120.

Chunks seen:

| Type | Size | Version | Count | What |
|------|------|---------|-------|------|
| 3 | 0x170 | 52 | 13,554 | CustomDataDLL. Its EmitterCreated callback (`FUN_10001500`) builds the chunk: i32 instance id (the plugin's running counter), i32 value (editable in its dialog; 0 in every file), char[0x128] name ("Custom Data" in every file), then the emitter's 4x4 matrix (copied from the Studio emitter +0x110). The per-update callback (`FUN_10001aa0`) copies the matrix in again. 1,401 matrices are identity |
| 3 | 264 | 3 | 30 | An older version of the same chunk: instance id, value, char[256] name ("Custom Data"), and no matrix |
| 10 | 4 | 1 | 2 | One float (0.56 and 0.23), from another plugin: `minifigshock.psb` and `sun.psb`. The key bytes are heap leftovers. See below |

### Animation track (at 0x13C)

The track starts with a 0x40-byte header. Its offsets are from the track's start (`_frkAnmParseImage`).

| Offset | Type | Field | Notes |
|--------|------|-------|-------|
| +0x00 | char[32] | name | |
| +0x20 | u32 | flags | 0x1 loop. The other bits choose what `frkPAnmProcess` interpolates between keys: 0x100 cone radius, 0x200 gravity, 0x400 shape (plane w/h/d), 0x800 emission rate, 0x1000 life, 0x2000 spin, 0x4000 drag, 0x8000 max particles, 0x10000 rotation, 0x20000 scale, 0x40000 tint. With none of 0xffff00 set, it steps from key to key |
| +0x24 | f32 | fps | LU's emitter plays the track over `last key frame / fps` seconds (`sub_01092880`) |
| +0x28 | i32 | key count | 2–61 in LU's files |
| +0x2C | u32 | keys offset | Always 0x40: a table of key offsets |
| +0x30 | i32 | interpolation flag count | 0 in every file. The reader refuses other values |
| +0x34 | u32 | interpolation flags offset | 0x40 |
| +0x38 | i32 | note count | 0 in every file. The reader refuses other values |
| +0x3C | u32 | notes offset | Right after the key-offset table |

Each key is a u32 frame number followed by a complete 0x1a4-byte info. The key's offsets are from the key's start, so its assets sit at 0x1a8. A key's custom data offset is 0. Its header bytes are exporter copies too: in 355 files, 0x08 of the file's own info equals the key count.

In 6 files (energize6/8, urgent_shield2, racing_nimbus_snow_cam_impact8/9/10), the first key's forces have no space of their own. The key says it has one force, but the next key starts where that force would be, so LU reads the next key's first 32 bytes as the force. The reader allows this overlap, and the writer reproduces it. `psb_relayout` gives such a key its own space, so these files grow by 32 bytes per affected key.

### Path curve (at 0x17C, when path_flags ≠ 0)

The path is stored as a sampled linear curve (`_frkPathPrepare`). 526 files have one.

| Offset | Type | Field |
|--------|------|-------|
| +0x00 | i32 | point count |
| +0x04 | f32 | length |
| +0x08 | u32 | points offset (from the file's start; right after this header) |
| +0x0C | u32 | segments offset (right after the points) |
| +0x10 | f32x3 | origin |

The header is followed by the points, then the segments: `count` × f32x3 each.

## Blend modes

LU maps `blend_mode` (0x10C) to one of five render batches (`sub_01092380`). `ParticleSubmitBuffer` (`sub_010c7a80`) gives each batch an NiAlphaProperty. Every batch has z-test on and z-write off unless noted. The names are MediaFX's combo-box entries (`FUN_004636d0`).

| Value | MediaFX name | Batch | Blend | Files |
|-------|--------------|-------|-------|-------|
| 0 | Normal | 0 | SRCALPHA / INVSRCALPHA | 2,566 |
| 1 | Emissive | 1 | ONE / ONE | 4,557 |
| 2 | Subtractive | 4 | SRCALPHA / INVSRCALPHA, with the overlay shader | 3 |
| 3 | Monochromatic Light Map | 0 | SRCALPHA / INVSRCALPHA | 22 |
| 4 | Color Light Map | 3 | SRCALPHA / INVSRCALPHA, alpha test > 127, z-write on | 287 |
| 5 | (not offered) | 0 | SRCALPHA / INVSRCALPHA | 1 |
| 6 | (not offered) | 2 | SRCALPHA / ONE: additive, weighted by alpha | 6,176 |

Any other value goes to batch 0.

`RenderManager::RenderParticles` (0x0109e430) draws the batches with two tables that the constructor of ParticleSubmitBuffer (0x010c81b0) fills:

- **Shader** (+0x18): 0x42 (`Technique_Particle_FX_Basic`: texture times particle color) for batches 0 to 3, 0x43 (`Technique_Particle_FX_Overlay`) for batch 4. Its pixel shader in the shipped `particles.fxo` works per channel, alpha included, with the texture `t` and the particle color `c`: `2tc` where `t < 0.5`, else `1 - 2(1 - t)(1 - c)`. So "Subtractive" is overlay blending of the texture with the color, then ordinary alpha blending. 3 files use it.
- **Phase** (+0x24): batch 3 is drawn early in the frame, after the objects of render phase 2, which fits its alpha test and z-write; the others late, after the objects of phase 0x10 (`RenderManager::Render`, 0x010c11a0).

## Effect .txt files

An effect is `forkp/effects/<path>/<name>.txt` plus its .psb files. The loader (`ResourceCache::LoadEffectAssets` 0x010509c0) splits the .txt on `\r\n`. Each line starting with `EMITTERNAME: ` names one emitter: `<rest>.psb` in the same folder. With no such lines, it loads `<name>.psb`, `<name>1.psb`, `<name>2.psb` and so on, up to the first file that is missing.

`ParticleSystem::sub_010c8610` then parses the whole text, splitting lines on `\n` and fields on ` :,\t\n`. Each `EMITTERNAME:` line starts a record (keyed by the lowercased name). The lines after it set that record's fields:

| Line | Parsed as | Stored at (record +) |
|------|-----------|----------------------|
| `TRANSFORM:` | 16 floats | +0x28, a 4x4 matrix |
| `FACING:` | integer | +0x7c |
| `ROT:` | integer > 0 | flag bit 0 at +0x80 |
| `TRAIL:` | integer > 0 | flag bit 1 |
| `TIME:` | float | +0x74 |
| `SE:` | integer > 0 | flag bit 3 |
| `DS:` | integer > 0 | flag bit 2 |
| `DIST:` | float, squared | +0x6c |
| `DMIN:` | float, squared | +0x70 |
| `MT:` | integer > 0 | flag bit 4 |
| `CR:` | float | +0x78 |
| `PRIO:` | `n`, or comma-separated `zone:n` pairs | +0x68, a byte clamped to 10. A `zone:n` pair applies only when `zone` is the current map id |
| `LOOP:` | integer > 0 | flag bit 5 |
| `RSX:` | integer > 0 | flag bit 6 |

In a 1.10.64 client, these lines appear: TRANSFORM 11,512 times, TRAIL/ROT 11,340, FACING 11,339, EMITTERNAME 11,279, SE 11,266, DS 11,265, DIST 11,252, TIME 10,936, MT 10,852, PRIO 10,292, LOOP 9,834, DMIN 9,001, CR 2,614. The [effect README](../effect/README.md) covers what each line does. lu-assets reads and writes the .txt as text (`forkparticle/effect/`).

## Flags Field (PSB+0x68)

The flags field encodes two independent systems:

### Particle mode

`sub_010cdbf0` picks the mode from the first of these flags that is set, unless
the effect's FACING is negative (then it is 0). It decides which way the sprite
faces (`sub_01098560`). All of them are flat sprites: LU's emitter code draws no
meshes, and nothing stretches a sprite by its speed.

| Flag | Mode | Faces (N) | Width along (W) |
|------|------|-----------|-----------------|
| (none) | 0 | The camera's place | up x N |
| 0x8 | 1 | +X | +Y |
| 0x10 | 2 | -Y: flat | +X |
| 0x20 | 3 | Minus the first row of the attached object's matrix | +Y |
| 0x40 | 4 | The emitter's Y: flat on the emitter | The emitter's Z |
| 0x80000 | 5 | Away from the emitter's place | emitter's Z x N |
| 0x4000000 | 6 | W x velocity: its height lies along the velocity | velocity x look, not made unit length |
| 0x800000 | 7 | Back along the camera's look, made level | The camera's right |
| 0x1000000 | 8 | As 7 | +Y x N: always upright |
| 0x2000000 | 9 | The same code as 7 | |

Then:

1. W is turned around N by the particle's rotation plus *ROTATION (degrees,
   negated for modes 0, 1, 4 and 8). For modes 2 and 5, the spin is negated at
   birth.
2. `H = normalize(N x W)`, then `W = H x N`.
3. W is scaled by `size * scale[0] * 0.5` (negated for a particle mirrored by
   RSX), and H by `size * scale[1] * 0.5`.
4. The corners depend on the shape (`frkPPropertyGetShape` 0x007cead0). It is a
   rectangle if flags & 0x8000000 is set or the second byte of 0xe8 is 1:
   (H-W), -(H+W), (H+W), (W-H), each times 0.7071. Otherwise it is a diamond:
   H, -W, W, -H.
5. Their texture coordinates are (u0,v0), (u0,v1), (u1,v0), (u1,v1).

The colour is the particle's times *TINT, all four channels times the emitter's
distance fade.

`psb_sprite_corners` does this. It was compared with the client's own
instructions, replayed outside the game, on 600 random cases covering every mode
and shape: the largest difference was 0.000006.

### Behavior Flags (independent of mode)

| Flag Bit | Name | Description |
|----------|------|-------------|
| 0x1 | Random texture | Random start texture index at birth |
| 0x2 | Animated texture | Flipbook animation using anim_speed |
| 0x4 | Random first frame | With 0x2: the flipbook starts at a random frame |
| 0x40000 | Play once | With 0x2: the flipbook stops at its last frame |
| 0x20000 | Go along | Particles move with the emitter, see [Child emitters](#child-emitters) |
| 0x8000 | Emit on the path | Overrules the emission volume, see [Emission volumes](#emission-volumes) |
| 0x200 | The emitter moves along the path | See [Emitters on a path](#emitters-on-a-path) |
| 0x100 | Follow the path | No drag, forces or gravity, see [Path followers](#path-followers) |
| 0x100000 | Immortal | Particle resets age at maxLife instead of dying |
| 0x200000 | Always positive spin | Spin rate never negated |
| 0x400000 | Always negative spin | Spin rate always negated |

## Simulation Details

### Lifetime
`maxLife = lerp(life_min, life_var, random)` — life_var is the MAXIMUM, not additive variance.

### Velocity
`speed = lerp(vel_min, vel_var, random)` — distributed within emission volume/cone.

### Size (per-particle randomized, 2-phase interpolation)
- Birth: `lerp(iscale_var, initial_scale, random)` (variation = minimum, scale = maximum)
- Mid: `lerp(tscale_var, trans_scale, random)`
- Death: `lerp(fscale_var, final_scale, random)`
- Phase 1 (0 to scale_ratio): birth -> mid
- Phase 2 (scale_ratio to 1): mid -> death
- Engine multiplies by SIZE_SCALE (0.5)

### Color (3-phase interpolation)
- Phase 1 (0 to color_ratio_1): initial -> transitional 1
- Phase 2 (color_ratio_1 to color_ratio_2): transitional 1 -> transitional 2
- Phase 3 (color_ratio_2 to 1): transitional 2 -> final
- Result modulated by tint RGBA

### Frame order

Read from the 1.10.64 client. `sub_010d3260` updates every emitter, using a
fixed step:

- The frame time is capped at 5 s and added to an accumulator. `n` is the
  number of whole 1/60 s (0x0188c88c) in it. Each one is run as a step of
  1/120 s (0x0188c504, set to half of the other at 0x01315370), so **effects
  play at half the pace their files give**. When `n` is 1, it runs two steps of
  1/240 s instead. When it is 0, nothing advances. Whether the frame time LU
  passes in is in real seconds was not traced.
- `dt` below is the step times time_delta_mult. The animation track advances
  by the plain step, without time_delta_mult.

For each emitter:

1. **Animation track** (`sub_010a2920`), when the file has one.
2. **Spawn** (`sub_010d2f90`). For each of the `n` steps:
   - `emit_rate * dt` particles are spawned, with the fraction carried over,
     capped so that the live count stays within max_particles.
   - With flags & 0x200 the emitter moves along the path, see
     [Emitters on a path](#emitters-on-a-path).
   - After every step but the last, all particles' age and rotation advance
     by `dt`.
3. **Update** (`sub_0109bb30`), once. For each particle:
   - It dies if `age + dt >= maxLife`.
   - Rotation, then size, colour and texture frame, from the age before this
     step. Then `age += dt`.
   - Physics (`sub_01093fc0`), `n` times. Skipped when flags & 0x100.
   - TRAIL/TIME (`sub_01098560`).

One physics step:

1. `accel = point forces + velocity * drag` (see [Point force](#point-force-0x20-bytes))
2. `velocity += accel * dt`
3. `move = velocity * dt`
4. `velocity.y += gravity * dt`
5. `position += move`

So gravity is added after the move is worked out, and shows up in the next step.

### Emitter start and end

- **Burst (0x104) and pre-start (0xc4)** do nothing in LU. Only
  `_frkPEmitterPreStart` uses them, and it is unreachable (see above). LU's
  creation (`sub_010cdbf0`) and restart (`sub_0109c760`) start with no
  particles and an empty accumulator. 18 files set a burst and 13 a pre-start.
- **Emitter life (0xc8)** is not used either. The only timeline is the
  animation track, `last key frame / fps` seconds long. An emitter with no
  track emits until it is stopped.
- **At the end of the track** (`sub_010a1a30`): with LOOP set, and unless it
  is being stopped, the emitter restarts and its live particles are removed.
  Otherwise it is marked dead, and is removed with its particles at once,
  without letting them finish.
- **Stopped by the game** (`sub_01094f10`): an emitter with life_min under
  100 stops spawning and lets its particles finish. It is removed when none
  are left, or after life_max seconds. Any other emitter is removed at once.
- **Faded out by distance** (`sub_0109c830`): it restarts from empty, unless
  it is being stopped or has a track without LOOP. Those are removed.

### Child emitters

A file with a reference asset (0x194, 0x198) has particles that carry emitters.
31 files have one, always one asset.

- After each spawn step (`sub_010d2f40`), every new particle gets a copy of the
  emitter that the asset's key names (`sub_010ce250`). It is looked up among the
  effect's emitters, ignoring case; only the first asset is used. The effect
  file usually marks that emitter with SE, so it does not also run by itself.
- The copy keeps its own TRANSFORM's rotation, but sits on the particle
  (`sub_01092970`, and `sub_0109bb30` at every update). Its own particles stay
  where they were made, unless flags & 0x20000 is set: then each physics step
  adds the emitter's move over the whole frame, so with the usual two half steps
  they move twice as far as it does. A copy's first move starts at the
  particle's birthplace.
- When the particle dies, its copy stops: no new particles, and it goes once the
  last is gone. A stopped copy that is not drawn goes after life_max seconds;
  drawing it sets that time back to 0 (`0x010d3eb8`, `0x010d4607`).
- When an emitter is removed with particles left, for example at the end of its
  animation track, LU misses one: `sub_01092cd0` stops the copies of all
  particles but the last in its list. That copy keeps running, tied to a freed
  particle. The simulator stops all of them.
- A copy can have children of its own.

### Emission volumes

`sub_01097af0` switches on the low byte of 0xe8. If flags & 0x8000 is set,
`sub_010cdbf0` uses 12 instead. `r` is a new random number in [0,1] each time,
`W`, `H` and `D` are plane_w, plane_h and plane_d. **Y is up, and takes D in
some volumes and H in others.**

| Value | Shape | Position (x, y, z) | Direction | Function | Files |
|-------|-------|--------------------|-----------|----------|-------|
| 0 | Box, or a plane when one side is 0 | (r−½)W, (r−½)D, (r−½)H | Cone | 0x01097950 | 4,127 |
| 1 | Ellipsoid surface | W sinθ cosφ, D cosθ, H sinθ sinφ; θ=2πr, φ=πr | Outward | 0x010977b0 | 896 |
| 2 | Cone surface, narrowing upwards | y=rH; W(1−y/H) cosθ, y, D(1−y/H) sinθ | Cone | 0x010975f0 | 182 |
| 3 | Cylinder surface | W cosθ, rH, D sinθ | Outward | 0x01097480 | 786 |
| 4 | Box, the same code as 0 | as 0 | Cone | 0x010972e0 | 350 |
| 5 | Ellipsoid, filled | as 1, with W, D and H each scaled by its own r | Outward | 0x01097130 | 421 |
| 6 | Cone, filled | as 2, with W, D and H each scaled by its own r | Cone | 0x01096f50 | 100 |
| 7 | Cylinder, filled | as 3, with W, D and H each scaled by its own r | Outward | 0x01096dc0 | 73 |
| 8 | Point | 0, 0, 0 | Cone | 0x01096c80 | 5,807 |
| 9 | None: the switch does nothing | | | | 89, all with flags & 0x8000, so they use 12 |
| 10 | Arc surface | W sinθ cosφ, W cosθ, W sinθ sinφ; θ=rD°, φ=rH° | Outward | 0x01096ae0 | 741 |
| 11 | Arc, filled | as 10, with each W scaled by its own r | Outward | 0x01096910 | 40 |
| 12 | Along the path curve | A random point on a random segment. path_flags & 1 also moves it sideways by path_dist_min to path_dist_var | See below | 0x01096360 | |

- **Cone** is `normalize(q cosθ, 10, q sinθ)`, with q = r × cone_radius and
  θ=2πr: around +Y, with cone_radius the spread at a distance of 10.
- **Outward** is the position, normalized. For the cylinders that includes y.
- Volume 12 sets the direction to (0, s, 0), where s is a random value from a
  tenth of vel_min up.
- One file has 255, which the switch also ignores.

The position and direction are then transformed by the emitter's matrix.

### Path followers

With flags & 0x100, `sub_010a1c80` places each particle on the path curve
instead of moving it by its velocity. 211 files use it. It runs in every step
but the frame's last.

1. `s = age * speed / length`, wrapped to 0..1, times the point count. With
   `i` the whole part and `t` the rest, the place is
   `points[i] + segments[i+1] * t`. For the last point that reads one segment
   past the end.
2. An offset is added. At birth it is
   `(sin a, 0, cos a) * lerp(path_dist_min, path_dist_var, random)`, with a
   random angle and sign.
   - Without flags & 0x400, it is turned by a rotation matrix whose x, y and z
     angles are the segment's x, y and z.
   - With 0x400, an angle grows by `speed * dt`, and the offset turns by it:
     0x800 around the segment, 0x1000 in YZ, 0x2000 in XZ, 0x4000 in XY (the
     first one set wins). With none of them, no offset is added.
3. The emitter's matrix is applied, and the velocity turns to point the way
   the particle went, at the same speed.

### Emitters on a path

With flags & 0x200 and path_flags & 3, `sub_0109c210` moves the emitter along the
path curve in every step, after that step's particles are spawned. 194 files use it.

1. The distance grows by `path_speed * dt / 2`, and by as much again at the end.
2. `s = distance / length`, wrapped to 0..1, times the point count. With
   path_flags & 4 the distance is `s` itself. The place is
   `points[i] + segments[i+1] * t`, as for particles, but `i` goes back to 0 at
   the last point, not after it.
3. With 0x400, the emitter circles the path at path_dist_var, by an angle that
   grows by `path_speed * dt / 2`: 0x800 around the segment, 0x1000 in YZ, 0x2000
   in XZ, 0x4000 in XY.
4. The place is turned by the emitter's matrix and replaces the matrix's own
   place (+0xa0). The curve's origin is not used.

path_speed and path_dist_var come from the current animation track key.

`psb_simulator` implements all of the above, for tools that preview effects.
