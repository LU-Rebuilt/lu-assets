# NIF (Gamebryo/NetImmerse) Format

**Extension:** `.nif` (meshes/scenes), `.kf` (animation sequences)
**Used by:** The LEGO Universe client for all 3D models, scene hierarchies, materials, and skeletal animations

## Overview

NIF is Gamebryo's binary scene graph format. Files contain a block-based structure where each block is a typed object (node, mesh, material, controller, etc.) referenced by index.

The LU client ships NIF/KF files in two versions:

| Version | Hex | Notes |
|---------|-----|-------|
| **20.3.0.9** | 0x14030009 | 11,091 distinct .nif, 2,927 distinct .kf |
| **20.2.0.8** | 0x14020008 | 1,277 distinct .nif, 57 distinct .kf |

Every LU file has user_version 0 and endian flag 1. Anything else is rejected with an
error by `nif_parse` and `nif_write`.

## Binary Layout

### File Header

```
Offset  Size    Type        Field
------  ----    ----        -----
0x00    var     ASCII       text_header — "Gamebryo File Format, Version X.X.X.X\n"
+0x00   4       u32         version — binary version (0x14030009 for LU)
+0x04   1       u8          endian_flag — 1 = little-endian
+0x05   4       u32         user_version (0 in every LU file)
+0x09   4       u32         num_blocks — total block count
+var    2       u16         num_block_types
+var    var     u32+str[]   block_type_names — u32-length-prefixed strings
+var    2*N     u16[N]      block_type_indices — per-block type index (N = num_blocks);
                            bit 0x8000 = skippable (see below)
+var    4*N     u32[N]      block_sizes — per-block byte sizes (version >= 20.2.0.7)
+var    4       u32         num_strings — string table count
+var    4       u32         max_string_length — length of the longest string, exactly, in every file
+var    var     u32+str[]   string_table — u32-length-prefixed entries
+var    4       u32         num_groups — 0 in every file
+var    4*G     u32[G]      group_sizes
```

### NiAVObject (base for scene nodes)

```
--- NiObjectNET ---
i32   name_idx — string table index (-1 = none)
u32   num_extra_data
i32[] extra_data_refs — block indices
i32   controller_ref — block index (-1 = none)

--- NiAVObject ---
u16   flags (ALWAYS u16, not u32)
f32[3] translation
f32[9] rotation — 3x3 matrix, row-major
f32   scale
u32   num_properties
i32[] property_refs
i32   collision_ref
```

### NiTriShapeData (geometry)

```
u32   group_id (version >= 10.1.0.114)
u16   num_vertices
u16   keep_flags
bool  has_vertices
f32[3]*N  vertices (if has_vertices)
u16   vector_flags — low 6 bits = UV set count, bit 12 = tangent space
bool  has_normals
f32[3]*N  normals (if has_normals)
f32[3]*N  tangents (if has_normals && tangent_space)
f32[3]*N  bitangents (if has_normals && tangent_space)
f32[3] bound_center
f32   bound_radius
bool  has_vertex_colors
f32[4]*N  vertex_colors RGBA (if has_vertex_colors)
f32[2]*S*N  UV coords per set per vertex
u16   consistency_flags
i32   additional_data_ref
u16   num_triangles
u32   num_triangle_points
bool  has_triangles
u16[3]*T  triangles — index triples (if has_triangles)
```

### Block Type Frequency (12,368 distinct .nif files)

```
185,825  NiNode                  121,762  NiTriShape, and as many NiTriShapeData
 37,639  NiMaterialProperty       31,545  NiVertexColorProperty
 23,275  NiTriStrips, and as many NiTriStripsData
 21,212  NiTransformController    21,208  NiTransformInterpolator
 20,571  NiLODNode                20,562  NiRangeLODData
 19,065  NiSpecularProperty       17,673  NiCamera
 17,054  NiTransformData
```

## Header facts from the client

The client's header reader (legouniverse.exe, function at 0x01170c20) compares the
banner, reads the version and checks it against the supported range, reads the
endian byte (versions >= 20.0.0.3), then the user version (versions >= 10.0.1.8),
range-checks it, and reads the object count straight after it. There is no
user_version_2 and no export-info block: those belong to other games' variants
of the format. That is why lu-assets accepts and writes only user_version 0.

The high bit (0x8000) of a block-type index marks a block the client may skip.
NiStream::LoadRTTI (0x011704f0) masks it off for versions after 20.2.0.4. If no
class is registered for the type, it stores a null object instead of failing.
SaveRTTI (0x01170890) sets the bit. In LU's files only NiShadowGenerator blocks
carry it. `NifFile::block_type_indices` keeps the bit as written, so files
round-trip. Use `NifFile::block_type(i)` for the name.

## Block layouts (`nif_object.h`)

`nif_parse` decodes every block of every file into `NifFile::objects`: an
ordered, lossless field tree per block, with NifSkope's field names. A block is
accepted only if its layout accounts for every byte of the block.
`nif_encode_object` writes a tree back to the same bytes, so the trees can be
edited. To change a file, edit a copy of `objects[i]`, pass it to `nif_set_object`
and call `nif_write`. `nif_write` throws if `objects` and `block_data` disagree, so a
change made to only one of them is never lost. The typed views (`nodes`, `meshes`, ...)
are read-only copies: changing them does not change the file. 67 block types have layouts, covering every type that appears in LU's
.nif and .kf files at both versions.

The layouts were written from the public format description. Where it and LU
differ, the client's loaders settle it:

| Class | Client loader | What LU does |
|-------|---------------|--------------|
| NiPSysEmitter (and NiPSysBoxEmitter) | LoadBinary 0x01111db0 | Ends after life span variation. nif.xml has two more floats, which LU's files do not contain. |
| NiExtraTextKeyExtraData (LU's own class; every .etk file) | LoadBinary 0x01243fd0 = `JMP 0x011aeaa0` | Same layout as NiTextKeyExtraData: name, u32 count, (f32 time, string) per key. |
| NiControllerSequence | LoadBinary 0x011bc0c0 | name, u32 array size, u32 array grow-by, then per block an interpolator ref, a controller ref and five strings (node, property type, controller type, controller ID, interpolator ID); weight, text keys ref, cycle type, frequency, start, stop, manager ref, accum root name, and u32 accum flags (versions > 20.3.0.7). |
| NiTriShape / NiTriStrips | NiGeometry LoadBinary 0x01162570 | One u8 "material needs update" after the material list. There are no shader or alpha property refs. |

Version gates that matter between LU's two versions: NiShadowGenerator
near/far/frustum floats (since 20.3.0.7), NiControllerSequence accum flags
(after 20.3.0.7), NiPixelFormat sRGB (since 20.3.0.4).

## Damaged files

`nif_parse` throws on a string index outside the string table, a root that is not a
block of the file, and any block its layout does not account for to the byte. No intact
LU file has any of these.

## Geometry extraction (`nif_geometry.h`)

`extractNifRenderGeometry` walks the scene graph and returns every drawn mesh with its
node transforms, materials, skin weights and LOD band. `extractNifGeometry` is the light
version: positions, normals, UVs and indices. Both apply node transforms. It matters: in
3,390 of the 12,214 .nif files with geometry, the raw vertex data alone would be in the
wrong place.

- **LOD:** 8,414 files have more than one LOD level. The game draws one at a time, so use
  `lod_level` 0 when you want one solid model.
- **More ranges than children** (448 LOD nodes in 142 files): past the last child, the
  engine keeps drawing the last child (`NiLODNode::OnVisible`).
- **More children than ranges** (212 nodes in 46 files): no distance selects the extra
  children, so the engine never draws them. They are marked `lod_never_drawn`.
- **Triangles past the vertices:** dropped. Only the 0.179.12 test model CafeCorner.nif
  has any: one mesh has more vertices than the 16-bit count can hold.

## Corpus results

`tests/gamebryo/nif_corpus_check` runs over every distinct .nif and .kf in
LU's client history. The 15,352 files that are NIFs and intact all pass every
check (last re-run 2026-12-21):

- `nif_parse` succeeds;
- every block decodes exactly and re-encodes byte-identical;
- the typed views (`nodes`, `meshes`, ...) agree with the objects;
- `nif_write` reproduces the file byte for byte.

| Version | Files | Blocks | Block types | Failures |
|---------|-------|--------|-------------|----------|
| 20.2.0.8 | 1,334 | 150,986 | 53 | 0 |
| 20.3.0.9 | 14,018 | 971,664 | 49 | 0 |

`nif_parse` rejects eight files with a clear message:

- Six are not NIFs:
  - a Havok packfile;
  - two LXFML brick models;
  - a file that starts with a CHNK chunk header;
  - a DDS texture;
  - an empty file.
- Two NIFs are damaged:
  - The 1.9.76 copy of env_nim_ns_nimbus-plaza-battle-glom.nif is 92 bytes shorter than its block table says. Its header is the same as the intact 1.10.64 copy's; its data departs from that copy inside block 316 (NiTriShapeData), and 100 bytes are missing by the footer.
  - test_castle_exterior_07.nif (Happy Thanksgiving test build) has a block 83 (NiTriShapeData) whose arrays do not match its 2201 vertices. The vertex array is 2,048 bytes short (24,364 bytes, not a whole number of vertices) and the colour array is 2,048 bytes (128 colours) long. The normals, UVs, triangles and match groups after them are intact, and the block ends where the block table says. Its 24-byte footer is normal: five roots, the scene root and four NiCameras.

## Animation keys (`nif_anim.h`)

The typed key views (`NifKeyFloat`, `NifKeyVec3`, `NifKeyQuat`, `NifTransformData`) keep
everything the files store:

- quadratic tangents, as in-tangent then out-tangent, in file order;
- TBC parameters;
- the key type of each XYZ rotation axis.

`nif_anim.h` evaluates them the way Gamebryo's key classes do:

| Key type | Evaluation |
|---|---|
| LINEAR (1) | lerp; quaternions use slerp along the shorter arc |
| QUADRATIC (2) | cubic curve using key0's out-tangent and key1's in-tangent over the normalized interval |
| CONST (5) | step |
| XYZ rotation (4) | composed as Rz·Ry·Rx |

Key types used in LU's .nif and .kf files:

| Channel | Key groups |
|---|---|
| Rotations | 76,543 linear, 3,282 XYZ (each axis quadratic) |
| Translations | 6,785 linear, 111,071 quadratic |
| Scales | 78 linear, 91,633 quadratic |
| NiFloatData | 120 linear, 1,783 quadratic, 116 constant |

No file uses TBC keys or quadratic quaternions. Evaluating those throws.

The corpus check verifies two things on every file:

- each typed view matches its decoded block bit for bit;
- evaluating a channel at each key's time gives back that key's value.

Two files from the unreleased 1.11 build have broken rotation keys: times out of
order, and values of ±1e38, inf and NaN. Both are GarmadonBattleIntro (.nif and .kf)
in the firetemple cinematics, version 20.3.0.9. They decode byte-exact, so the
problem is in the file's data, not in how it is read.

## A model in motion (`nif_scene_anim.h`, `nif_texture.h`)

A NIF can move by itself: time controllers hang on its nodes and properties, and the game runs those that are
active as soon as the model is there. `NifScenePlayer` gives the pose at a time: each node's place, what is
visible, material colors, transparency and texture movement. `play()` puts a sequence of a `.kf` file on top.

- Time (`NiTimeController::ComputeScaledTime` 0x0116e590): seconds * frequency + phase, then by bits 1-2 of the
  flags again from the start (0), there and back (1) or stay at the end (2); bit 4 runs it backwards. Bit 3 is
  "active" and bit 5 "a controller manager plays it" (`DontDoUpdate` 0x0040fc60)
- Colors are cut to 0 to 1 (`NiMaterialColorController::Update` 0x01246a20). A visibility key holds until the next
- `nif_skin` moves the vertices of a skin: bone to model * skin to bone (NiSkinData) * vertex, by the weights
- Particles, lights and bone levels of detail are not played; `left_out()` names what a file has of them
- `nif_texture_matrix` is `NiTextureTransform::UpdateMatrix` (0x0123cce0) for its three methods
- `nif_embedded_texture` reads the pictures inside a file: DXT1, DXT3, DXT5, RGB and RGBA in any channel order
- A texture slot's flags hold the coordinate set in the low byte, the filter in bits 8-11 and the clamp mode in
  bits 12-13 (`NiTexturingProperty::Map::GetClampMode` 0x00419820)

## Extra text keys (.etk, `nif_etk.h`)

LU patched `NiControllerSequence::LinkObject` (0x011bd180):
- Once a sequence that has text keys is linked,
  `NiTextKeyExtraData::LoadExtraTextKeys` (0x011aed80) loads an `.etk` for it.
- The path comes from `GetETKFileName` (0x011ae330):
  `sprintf("%s%s%s", <reference folder of the file being read>, <sequence name>, ".etk")`,
  then lowercased. So the file is named after the **sequence**, not the
  `.kf`, and a sequence embedded in a `.nif` gets one too. In the shipped
  clients many `.etk` files have no `.kf` of the same name beside them.
- A missing file is skipped.
- The keys come from the `.etk`'s first top-level object.

`AddExtraTextKeys` (0x011ae200) merges those keys into the sequence's own:
- The result is one time-sorted array. Nothing is replaced.
- On equal times the `.etk` key comes first.
- Each key is flagged extra or own, and saving drops the extra keys again
  (`RemoveExtraTextKeys` 0x011ae490).

`ResourceCache::AttachKfmDependencies` (0x010491b0) also lists
`<KF folder> + lowercase(<sequence name>) + ".etk"` for each KFM sequence, so
it is downloaded with the KFM.

`nif_etk_path`, `nif_sequence_text_keys`, `nif_etk_text_keys` and
`nif_merge_text_keys` implement this.

## Key Details

- Little-endian byte order (endian_flag = 1)
- LU versions: 20.3.0.9 and 20.2.0.8, user_version 0
- NiAVObject flags field is ALWAYS u16, not u32
- All block references are by index (-1 = none/null)
- .kf files use the same NIF format but contain NiControllerSequence animation blocks
- String table provides shared name storage; blocks reference strings by index

## References

- nif.xml (github.com/niftools/nifxml) — NIF block type and field definitions
- NifSkope (github.com/niftools/nifskope) — format validation and visual inspection
- Ghidra RE of legouniverse.exe
