# HKX (Havok Physics) Format

**Extension:** `.hkx`
**Used by:** The LEGO Universe client for physics collision data, rigid bodies, and scene geometry

## Overview

HKX files contain Havok physics data in three possible formats: binary packfile, tagged binary, and XML. Each starts with a distinct magic signature. The LEGO Universe client ships HKX files in multiple Havok versions. HKX files store rigid body definitions, collision shapes (boxes, capsules, convex hulls, compressed meshes), physics systems, and optional scene graph data.

This directory's `reader/`/`writer`/`converters` modules provide a semantic (but intentionally lossy) view of both binary variants for physics-object analysis. Separately, `packfile/` and `tagged/` each provide byte-perfect, container-level round-trip (parse original file -> write it back out -> identical bytes) for their respective format, verified against every real binary-packfile and tagged-binary `.hkx` file shipped by the LEGO Universe client (0 failures in both cases — see each module's own README for corpus survey methodology, byte layout tables, and format-specific quirks). XML HKX is out of scope for round-trip entirely: no real client file uses it.

**`unified/` is the recommended entry point** for byte-perfect round-trip when a caller has a `.hkx` file and doesn't already know which of the two supported container formats it is (the common case, since both share the extension): `hkx_parse()`/`hkx_write()` detect the format from magic bytes and dispatch to `packfile/` or `tagged/` automatically, returning a `std::variant<HkxPackfile, HkxTaggedBinary>`. See `unified/README.md`.

`navmesh/` reads the Havok AI navmeshes (`.hkt`) early clients have for their zones.

## Binary Layout

### Binary Packfile Format

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       magic_0 — 0x57E0E057
0x04    4     u32       magic_1 — 0x10C0C010
0x08    ...             Havok version string, pointer size, sections...
```

### Tagged Binary Format

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       magic_0 — 0xCAB00D1E
0x04    4     u32       magic_1 — 0xD011FACE
0x08    ...             Tagged data sections...
```

### Key Data Structures

**hkpRigidBody**: position, rotation, mass, friction, restitution, collision shape reference, motion state, material info.

**Shape Types**:
- Box (hkpBoxShape): halfExtents vector
- Sphere (hkpSphereShape): radius
- Capsule (hkpCapsuleShape): vertexA, vertexB, radius
- Cylinder (hkpCylinderShape): vertexA, vertexB, cylRadius
- ConvexVertices (hkpConvexVerticesShape): AABB, rotated FourTransposedPoints, plane equations
- CompressedMesh (hkpCompressedMeshShape): quantized chunks, big triangles, convex pieces
- List (hkpListShape): child shapes with per-child collision filter info
- Mopp (hkpMoppBvTreeShape): child shape and its hkpMoppCode (byte code, info.offset, buildType)
- ConvexTransform/ConvexTranslate: shape with additional transform

**hkpCompressedMeshShape** (Havok 7.0 / 7.1 only; no LU file uses it):
- Chunks (80 bytes each): quantized vertices + triangle indices + offset for dequantization
- BigTriangles (16 bytes each): full-precision triangle indices into bigVertices
- ConvexPieces (64 bytes each): quantized convex hulls with face topology
- Dequantization: `world_pos = chunk.offset + float3(quantized_u16) * error`

## Versions

The LEGO Universe client ships HKX files in multiple Havok versions:

| Havok Version | Packfile Version | Contents Version String |
|--------------|-----------------|------------------------|
| **Havok 4.5** | 4 | `Havok-4.5.0-` |
| **Havok 5.1** | 5 | `Havok-5.1.0-` |
| **Havok 6.5** | 6 | `Havok-6.5.0-` |
| **Havok 7.0** | 7 | `Havok-7.0.0-` |
| **Havok 7.1** | 7 | `Havok-7.1.0-` |
| **Tagged binary** | — | (type metadata inline) |

The semantic reader reads every object with the layout its class has in the
file's own Havok version. Those layouts come from the client's class registries
(see `classes/README.md`). Packfiles from other Havok versions, or with other
layout rules than LU's, are rejected with an error. Examples of how far the
layouts move between versions:
- `hkpConvexVerticesShape::planeEquations` is at +0x50 in 4.5 to 6.5 and at
  +0x54 in 7.x, where `convexPiece` is inserted before it. `connectivity`
  arrives in 6.5 at +0x5C and moves to +0x60 in 7.x.
- `hkpRigidBody::material` is at +88 (4.5), +128 (5.1), +136 (6.5) and +140
  (7.x). `motion` is at +160, +208, +224 and +224.
- The `hkx*` scene classes are plain structs with SimpleArrays until 6.5, and
  hkReferencedObjects with hkArrays from 7.0.
- `hkRootLevelContainer` variants are 16 bytes until 6.5 and 12 bytes from 7.0.
- Havok 4.5 physics classes have no `hkp` prefix (`hkRigidBody`, `hkBoxShape`,
  ...). The reader reports them under their `hkp` names.

The **tagged binary format** (magic 0xCAB00D1E) carries its own type table, then one object tree. LU's 1,112 tagged files were saved by Havok 7.1 (1,103), 7.0 (8) and 6.5 (1): each file's type table equals that version's class table. `reader/README.md` describes how they are read.

The **XML format** (`<hkpackfile>`) is human-readable and version-independent.

The HKX writer outputs **Havok 7.1.0** packfiles only (packfile version 7) and refuses any other version.
It writes what the client's `hkBinaryPackfileReader` expects:
- the `hkRootLevelContainer` first, named in the header as the contents
  object. The reader takes the object from section `[0x18]` at `[0x1C]`
  (`0x00abe390`) and its class name from section `[0x20]` at `[0x24]`
  (`0x00abe370`). Earlier versions left the class-name offset at 0, which
  points at a signature rather than a name. They also put the container
  last, so offset 0 named the hkpPhysicsData.
- 12-byte `{name, className, variant*}` root variants (they were 16).
- 0xFF as the last byte of the version field and of each section tag, like
  every LU packfile. Written files then round-trip byte for byte through
  `packfile/`.
- `gravityFactor` as an hkHalf (the top 16 bits of the float). It used to be
  written as int16 x 16384.
- `maxLinearVelocity`/`maxAngularVelocity` as hkUFloat8 codes from the
  client's table (`classes/hk_ufloat8.h`). They used to be written as the
  float truncated to a byte. The model's defaults are 200, which encodes to
  code 127 like every LU body.
- MOPP trees with their `hkpMoppCode`. The writer cannot build MOPP code, so
  a Mopp without code is written as its child alone: the collision is the
  same, only slower.
- Storage extended meshes with their triangle subpart and their convex
  children (one shapes subpart).
- `hkpTransformShape::rotation`, the transform's rotation as a quaternion.
  It used to be left zero. LU's files carry it: all 12,810 transform shapes in
  the 7.0 and 7.1 files match the quaternion computed from their matrix to
  within 1e-7.
- The rigid-body members that every LU 7.1 body holds the same value in.
  These used to be left zero:
  - `collidable.broadPhaseHandle.type` = 1;
  - `spuCollisionCallback.eventFilter` = 3 and `userFilter` = 1;
  - `storageIndex` = 0xFFFF.
  They were found by comparing every saved member of the 7.1 files' objects
  with the same objects written back.

`tests/havok/hkx_corpus_check <tsv> --write` reads the physics of every LU
packfile, writes it back as 7.1, checks the written file's signatures, object
sizes, pointer slots and header, and compares the rigid bodies and shapes
read back. Result: 0 failures over 6,306 files with physics in all five
versions.

The same tool also checks the following, with 0 failures:
- Every one of the 7,455 `.hkx` blobs (6,343 packfiles and 1,112 tagged
  files) round-trips byte for byte through `unified/`.
- Every tagged file is read exactly to its end, against its version's class
  table.
- The physics of the 1,101 tagged files that have any, written as 7.1, reads
  back the same.

## Key Details

- Little-endian byte order (for LU's x86 platform)
- Three format variants detected by magic bytes: binary packfile (0x57E0E057), tagged (0xCAB00D1E), and XML (`<?xml`/`<hkpackfile>`)
- 32-bit pointers in all LU client HKX files
- Sections contain class entries (name + signature), fixup tables, and serialized object data
- Virtual fixups map data offsets to class names for type identification

## References

- HKXDocs (github.com/SimonNitzsche/HKXDocs) — HKX format documentation
- Ghidra RE of legouniverse.exe — Havok physics integration
- `packfile/README.md` — binary packfile container byte layout and round-trip coverage
- `tagged/README.md` — tagged binary container byte layout and round-trip coverage
