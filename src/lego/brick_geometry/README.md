# Brick Geometry (.g) Format

**Extension:** `.g`, `.g1`–`.g8` (`.g0`–`.g4` in the pre-BG01 database)
**Used by:** LEGO Universe client for brick primitive meshes at multiple LOD levels

## Overview

Each `.g` file contains the geometry for a single LEGO brick primitive — vertex positions, optional normals/UVs, triangle indices, and optional trailing blocks: skinning weights, connectivity-dependent faces, packed round-edge data and packed average normals. The client stores geometry files across 3 LOD levels in `res/brickprimitives/lod0/`, `lod1/`, and `lod2/`.

File naming: `BrickPrimitives/LOD<n>/<designID>.g<part>` (`0xb60cb0`). The folder is the LOD. The
number is the brick's part, and part 0 has none: `.g`, `.g1`, `.g2`. The client asks for every part at
all three levels at once (`0xb60ea0`).

## Binary Layout

```
Offset  Size            Type        Field
------  ----            ----        -----
0x00    4               u32         magic — 0x42473031 ("BG01")
0x04    4               u32         vertex_count
0x08    4               u32         index_count (triangles = index_count / 3)
0x0C    4               u32         options — independent bit flags, each gating its
                                        own block: 0x01 UVs, 0x02 normals, 0x04 skinning
                                        weights, 0x08 connectivity-dependent faces, 0x10
                                        packed round-edge data, 0x20 packed average normals
0x10    vertex_count*12 f32[3]      vertex positions (x, y, z) — always present
+       vertex_count*12 f32[3]      vertex normals (nx, ny, nz) — only if 0x02
+       vertex_count*8  f32[2]      texture coordinates (u, v) — only if 0x01
+       index_count*4   u32         triangle indices (groups of 3) — always present
+       variable        —           round-edge data — only if 0x10
+       variable        —           average normals — only if 0x20
+       variable        —           weights — only if 0x04
+       variable        —           connectivity-dependent faces — only if 0x08
```

The block names are the ones the client's `BrickGeometry` struct uses (Ghidra, `legouniverse.exe` 1.10.64, `LEGO::BrickGeometry::ParseGeometryArrays` at `0x00982cf0`).

| options | files (distinct, client history) |
|---|---|
| 0x0A | 26,972 |
| 0x0B | 1,150 |
| 0x0E | 43 |
| 0x3A | 9 |
| 0x0F | 9 |
| 0x3B | 3 |

**Round-edge data (0x10), `round_edge_data`:**
```
u32             count
count*u32       data      -- float RGBA texels, count/4 of them
index_count*u32 indices   -- one per triangle index
```
`RoundEdgeDataTextureCreator::CreatePackedRoundEdgeDataTexture` (`0x009ef240`) uploads `data` as a float texture; each triangle corner's value says where in it to read. It feeds the shader's rounded-edge look. The client reads 0x10 and 0x20 only when it wants packed data and skips them otherwise.

**Average normals (0x20), `average_normals`:**
```
u32             count
count*f32[3]    normals
index_count*u32 indices   -- one per triangle index
```

**Weights (0x04), `weights` + `weights_lookup`:**
```
u32              size
size bytes       weights stream
vertex_count*u32 per-vertex byte offset into the stream
```
At each vertex's offset the stream holds `u32 n` and then `n` pairs of `(u32 bone, f32 weight)`. `LEGO::SkinGeometry` (`0x0094d010`) places the vertex at the sum over the pairs of `weight * (bone matrix applied to the vertex)`, and blends the normal the same way with the rotation only. `BrickGeometry::vertex_weights(v)` decodes one vertex's pairs. In the 1.4.49 hose `64230.g`, each vertex has 4 pairs.

**Connectivity-dependent faces (0x08):**
```
u32         face count
u32         stream size
size bytes  stream
```
The stream splits the mesh into parts, so that a part covered by a connected brick can be left out or drawn as a simpler mesh. `face count` is the number of parts. They follow each other without gaps and together cover all vertices and indices of the file. `brick_connectivity_faces` decodes them:
```
per part:
  u32  size of the part record, this field included
  u32  kind: 1 stud, 2 main body, 4 underside, 8 tube
  u32  first vertex, u32 vertex count
  u32  first index,  u32 index count
  u32  offset of the replacement mesh from the record's start, 0 = none
  u32  group count (0 to 2)
  per group:
    u32  size of the group, this field included
    u32  connector count
    per connector:
      u32  size (12 + 16 * points)
      u32  connector: index among the children of <Connectivity> in the brick's XML
      u32  point count
      per point: u32 point, u32 shown[3]
  replacement mesh, if any:
    u32  vertex count, u32 index count
    f32x3 positions, f32x3 normals, f32x2 UVs (only if the file has UVs), one array each
    u32  indices
    then nothing, or u32 average-normal index per index, u32 round-edge index per index
```
`point` is an index into the comma-separated values of the connector's `Custom2DField`.

**How the client uses it** (`0x00945480`, `0x0098e120`). When another brick's point is attached, the low two bits of that point's flags pick one of the three `shown` values: 0 hides the part, 1 draws its replacement mesh, 2 or more draws it in full. A point with nothing attached draws it in full. Within a group, the point that shows the most counts. Between groups, the group that shows the least counts. `brick_part_shown` does the same. 

Three more rules of `0x0098e120`:

- If this point's brick or the attached one is transparent (point flag 0x100), or the attached one is hidden (0x200), the part is drawn in full.
- On an underside field (type 22), where both points are kind 1 and `shown[1]` is 0, the client looks closer. If the bricks belong to different rigid bodies, or their X axes are more than 1 degree away from both parallel and perpendicular (0.0175 < |cos| < 0.99985), it shows the replacement mesh: a stud turned out of line does not fill the hole. The caller of `brick_part_shown` says so with `BRICK_ATTACHED_ASKEW`.
- Bit 31 of the mask of kinds draws every part in full, bit 30 hides every part something is attached to, whatever its `shown` says.

The kind is the low two bits of the third number of a point in the brick's XML (`type:size:flags`); a point without one has kind 0. In 1.10.64's `brickdb.zip` it is 1 for nearly all points, 2 for about 3,460 (mostly tubes, type 7), and never 3.

The two words per index at the end say which average normal (0x20) and which round-edge texel (0x10) a corner of the replacement mesh reads: the client points at them there, in this order. No file has both replacement meshes and those blocks, so nothing reads them, and they are 0 in all 14,497 meshes that have them. 5,760 meshes leave them out.

Four combinations of the three values occur in the 28,186 files: 2,0,0 (176,889 points, nearly all of them studs: they stay under a kind 0 point and vanish under the others), 1,0,0 (170,864, tubes), 1,0,1 (60,194) and 2,0,1 (15,679). The middle value is 0 in every file.

All 28,186 BG01 files decode to the last byte. Every index of a part lies within the part's own vertices, and every index of a replacement mesh within that mesh. In a full LOD 0 brick database, all 8,931 references name a `Custom2DField` and a point inside it. The kinds are named after what they point at: kind 1 always refers to a stud field (type 23), kind 8 always to an underside field (type 22) and nearly always with two groups. Most files' replacement meshes (20,042 of 20,257) belong to kind 4.

## Versions

The client format is BG01, identified by its magic (bytes `31 30 47 42`, "10GB" as text).

### Pre-BG01 (0.179.12 COP brick database)

The 0.179.12 alpha ships a brick database in `COP/Assets/db.zip`, dated 2009. It holds `Primitives/*.g` and `.g0`–`.g4` files (1,038 distinct files) from before BG01. No LU executable reads them: that client's BrickDatabase loads only the `Primitives/*.xml` next to them (Ghidra: `LEGO_MMOG_alpha.exe`, BrickDatabase load at `0x010ba170`). The client has no `.g` path string.

There is no magic. 1,036 files use a sectioned header:

```
Offset  Size  Type    Field
0x00    24    u32[6]  (vertex_count, index_count) for each of 3 sections: the body, one that is
                      0/0 in every file, and the underside (tubes, pins, ribs)
0x18    4     u32     options: 0x02 normals, 0x01 UVs (the BG01 meanings); only 2 and 3 occur
0x1C    ...           positions, normals and UVs (if 0x01) of all sections' vertices, one array each
+       ...           u32 indices of all sections, one array
```

The arrays hold the last section first: the underside, then the body. `section_vertices(s)` and `section_indices(s)` give a section's place. The indices refer to the shared vertex array, and read this way every section's indices stay within its own vertices in all 418 files that have an underside section.

What the sections are follows from their shapes: 1,194 pieces of the third are the same tube (72 triangles, 0.66 wide, 0.21 high), 315 the same pin, the rest longer tubes and ribs. The studs are in no file. Two templates hold them (below), so the section that is always empty may have been meant for them; no program that reads these files is known, so that stays a guess. The writer refuses counts that do not add up to the mesh.

The two knob templates, `StandardKnob.g` and `TechnicKnob.g`, use a 3-word header (`vertex_count`, `index_count`, `options`) followed by the same arrays.

The reader picks a pre-BG01 layout only when the header's counts account for every byte of the file. Otherwise it throws.

## Key Details

- Little-endian byte order
- Magic: `0x42473031` = "BG01" (1111961649) — NOT `0x42420D31`, a value that appears in
  some older community documentation but does not match any real file
- Option bits are independent, not combined — `0x02` (normals) is set in effectively
  every real file; `0x01` (UVs) is set in only a small minority, contrary to older
  documentation which conflated the two under a single `(options & 3) == 3` check
- Verified via Ghidra RE of `legouniverse.exe` 1.10.64 (`ParseGeometryArrays` at
  `0x00982cf0`, `SkinGeometry` at `0x0094d010`, `CreatePackedRoundEdgeDataTexture` at
  `0x009ef240`)
- `brick_assembly.cpp` blends flexible parts' vertices from the 0x04 weights over the
  LXFML bone transforms. Earlier versions treated the 0x10 round-edge data as bone
  indices, which was wrong
- Positions are in local brick space — assembly applies LXFML transforms
- LOD 0 = highest detail, LOD 2 = simplified
- `brick_geometry_write()` round-trips byte-identically every distinct `.g`/`.g0`–`.g6` file in
  the client history corpus: 28,186 BG01 and 1,038 pre-BG01
- The reader throws on BG01 option bits above 0x20 and on bytes left after the last block.
  The writer throws when a per-index or per-vertex array has the wrong length

## References

- [lu-toolbox](https://github.com/Squareville/lu-toolbox) — Blender .g import reference
- [lcdr/lu_formats](https://github.com/lcdr/lu_formats) g.ksy — Kaitai Struct specification (has the wrong magic/option-bit semantics; superseded by the Ghidra RE above)
