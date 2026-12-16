# HKX Readers

Parses HKX files in three formats, auto-detected by magic bytes:

| File | Format | Magic |
|------|--------|-------|
| `hkx_reader.h/cpp` | Binary packfile dispatcher | `0x57E0E057` |
| `hkx_binary_reader.cpp` | Binary packfile extraction | (internal) |
| `hkx_binary_offsets.h` | Hand-written 7.1 offsets, used by the writer | (internal) |
| `hkx_tagged_reader.h/cpp` | Tagged binary format | `0xCAB00D1E` |
| `hkx_xml_reader.h/cpp` | Havok XML format | `<?xml` / `<hkpackfile>` |

All readers produce the same `ParseResult` output (defined in [../types/](../types/)).

## Binary packfiles: one reader for every LU Havok version

`hkx_binary_reader.cpp` looks every member up by name in the class layouts of
the file's own Havok version (`../classes/`). The same code reads files from
4.5.0-r1, 5.1.0-r1, 6.5.0-r1, 7.0.0-r1 and 7.1.0-r1. Members that a version
lacks keep their `ParseResult` defaults: for example, `gravityFactor` before
6.5, or `collectionType` before 6.5. Files from any other version, or with
other layout rules, fail with an error.

Before this, the reader used 7.1 offsets for every file. Compared with that
reader over all 6,343 LU packfiles:
- **4.5** (17 files): it had found nothing. 4.5 names its classes without the
  `hkp` prefix. The reader now extracts shapes, rigid bodies, physics systems
  and scenes.
- **5.1 and 6.5**: rigid bodies were read at 7.1 offsets. Names, materials,
  motion and the shape pointer were wrong or missing. Root-level containers
  (16-byte variants before 7.0) were misread, and `hkx*` scenes (no vtable,
  SimpleArrays before 7.0) were not found. All are now read.
- **7.0 and 7.1**:
  - rigid-body fields are unchanged, except `gravityFactor`. That field is an
    hkHalf holding the top 16 bits of a float (1.0 is saved as 0x3F80), and it
    used to be read as int16/16384 = 0.992.
  - `hkpShapeCollection::disableWelding`/`collectionType` were read from the
    interface vtable slot (+16/+17) instead of +20/+21.
  - `hkpStorageExtendedMeshShape` vertices and triangles were collected by
    scanning fixups, which counted the same storage several times. They now
    come from `meshstorage[i]` with the striding of `trianglesSubparts[i]`.
  - One scene mesh above the old 100,000-vertex cap is now read.
  - Convex children of storage extended meshes come from
    `shapesSubparts[i].childShapes`. The reader used to look only in
    `shapestorage[i].shapes`, a member that 7.0 removed, so it missed them in
    138 7.0/7.1 files.
- In every version, `maxLinearVelocity`/`maxAngularVelocity` are in m/s and
  rad/s. From 5.1 the file holds an hkUFloat8 code, which is decoded with the
  client's table (`../classes/hk_ufloat8.h`). The reader used to return the
  raw code (127).
- `hkpMoppBvTreeShape` gives its `hkpMoppCode` (`ShapeInfo::moppCode`).
- `hkpStorageExtendedMeshShape::triangleRadius` is read into `meshRadius`.

The semantic model is still lossy by design. Constraints and phantoms are
listed by offset only. The byte-exact model is in `../packfile/`.
