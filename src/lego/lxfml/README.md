# LXFML (LEGO XML Format Markup Language) Format

**Extension:** `.lxfml`
**Used by:** the LEGO Universe client for brick models (res/brickmodels/, and the
UserMade/ models the server sends down), and LEGO Digital Designer's own part database
(Assemblies/*.lxfml).

## Overview

LXFML is LEGO's XML format for brick models. Three major versions exist, each with its own
placement hierarchy:

| Version | Placement | Written by |
|---------|-----------|------------|
| 5.0 | `<Bricks><Brick><Part><Bone transformation=...>` | LEGO Universe tools and server ("LEGO Universe" 0.0, "CCOP" 0.0), LDD |
| 4.0 | `<Scene><Model><Group><Part angle ax ay az tx ty tz>` | LEGO Digital Designer 2.1–4.1 |
| 2.1 | `<Models><Model><Group><Brick rotPivW ... x y z>` | early LDD |

Corpus (every distinct `.lxfml` in the client history database, 3,744 files):

| | Files |
|---|---|
| v5.0 | 2,035 (1,092 "LEGO Universe", 787 "CCOP", 117 LDD, 39 without `<Application>`) |
| v4.0 | 1,703 (1,366 LDD, 337 without `<Application>`) |
| v2.1 | 6 |
| with `<RigidSystem>` | 2,003 |
| Joint types | hinge 30,686, ball 409 |
| with real `<BuildingInstruction>` steps | 2 |
| with `<Annotation>` and other LDD catalog `<Meta>` items | 63 (LDD's part database) |

## How the client reads it

The client has two loaders (Ghidra, legouniverse.exe):

- `ModelLoaderLXFML5` (0x00969d30). `LXFML5Tester::Test` (0x00966540) and
  `ReadHeader` (0x009666f0) accept a file only if the root is `<LXFML>` and
  `versionMajor`/`versionMinor` are exactly 5.0; anything else is a VersionError.
  `ReadHeader` then reads `name`. Readers exist for Meta (0x00967960), Cameras
  (0x00969ed0: `refID`, `fieldOfView`, `orthographic`, ...), Brick (0x0096c740:
  `refID`, `designID` (must be non-zero), `itemNos`, `uuid`), Part (0x0096b8a0, incl.
  `decoration`), Bone (0x0096a210), RigidSystems/Rigid (`boneRefs`), Joint (0x00966de0:
  type `ball` or `hinge`, `RigidRef rigidRef`), GroupSystems/Group (`partRefs`), and
  BuildingInstructions/Step/PartRef.
- `ModelLoaderLXFML4` (0x00903b40) for v4 Scene files.

The client also has a writer, `ModelSaverLXFML5::Write` (0x0096cf60).
`WriteTransformation` (0x00964a90) writes the 12 numbers of a 4x4 matrix's upper 3
columns row by row: r00,r01,r02, r10,r11,r12, r20,r21,r22, tx,ty,tz. Floats go through
`String::Append(float)` (0x0090a3d0): a value whose magnitude is below a small epsilon
becomes 0, and the rest are printed with `"%.30LG"` (`DoubleToStr`, 0x00986270), with ','
turned into '.'. No file in the corpus uses that style. Its numbers have at most 17
significant digits, written by other tools (LDD, the LU server, the LU tools).

## XML structure (v5)

```xml
<LXFML versionMajor="5" versionMinor="0" name="model_name">
  <Meta>
    <Application name="LEGO Universe" versionMajor="0" versionMinor="0"/>
    <Brand name="LEGOUniverse"/>
    <BrickSet version="238"/>
  </Meta>
  <Cameras>
    <Camera refID="0" fieldOfView="80" distance="50"
            transformation="1,0,0,0,1,0,0,0,1,0,10,20"/>
  </Cameras>
  <Bricks cameraRef="0">
    <Brick refID="0" designID="3005">
      <Part refID="0" designID="3005" materials="21" decoration="">
        <Bone refID="0" transformation="1,0,0,0,1,0,0,0,1,0,0,0">
        </Bone>
      </Part>
    </Brick>
  </Bricks>
  <RigidSystems>
    <RigidSystem>
      <Rigid refID="0" transformation="1,0,0,0,1,0,0,0,1,0,0,0" boneRefs="0,1"/>
      <Joint type="hinge">
        <RigidRef rigidRef="0" a="0,1,0" z="0,0,1" t="0,0.5,0"/>
      </Joint>
    </RigidSystem>
  </RigidSystems>
  <GroupSystems>
    <GroupSystem>
    </GroupSystem>
  </GroupSystems>
  <BuildingInstructions>
  </BuildingInstructions>
</LXFML>
```

- **transformation**: 12 comma-separated floats, row-major 4x3: rotation rows then
  translation.
- **Camera**: either `transformation` (12 floats) or angle-axis `angle ax ay az` with
  target `tx ty tz`. Bone and Rigid allow the same two forms. `orthographic="true"`
  sits after `fieldOfView` in LDD 3.1 files.
- **materials**: comma-separated material IDs ("21" or "26,1").
- **RigidRef**: either `a`, `z`, `t` vec3 strings or the nine scalars
  `ax ay az zx zy zz tx ty tz`.
- **GroupSystems/BuildingInstructions**: usually empty, but real data exists: 151 files
  carry nested `<Group partRefs pivot transformation>`; two carry build steps. The client
  also reads `exploded` on a v5 `<Step>` and `<PartRef>` (`0x967c91`, `0x96756a`) and a `<Behaviors>`
  element (`0x96dae9`). No file has them; `lxfml_parse` would list them in `unmodeled`.

## Reading and writing in lu-assets

- `xml_parse` / `xml_write` (common/xml) is the lossless layer: every corpus file comes
  back byte for byte. An editor that must keep a file's formatting edits that tree.
- `lxfml_parse` builds the typed `LxfmlFile` from that tree. Everything it does not
  read is listed in `LxfmlFile::unmodeled`: element and attribute paths, text,
  comments, and numbers that don't parse. Nothing is dropped silently. Across the
  corpus the list is empty except for 2 hand-edited files that carry a stray `\` between
  elements.
- `lxfml_write` regenerates the XML from the typed model in the style most files use:
  17 significant digits, the usual attribute order, and the file's own line ending.
  The digits are those of Microsoft's older C runtimes, whose rounding is reproduced
  ([crt_number.h](crt_number.h)). In the 1.10.64 client 2,322 of 2,332 different files come
  back byte for byte, and 3,601 of 4,342 over all clients. The others come back with the
  same content in a different spelling: numbers written by hand, alphabetical attribute
  order (LDD part database), tabs, " />", and the two stray-text files. The round-trip
  sweep checks this by parsing the written file again and comparing models.

## References

- legouniverse.exe (Ghidra): ModelLoaderLXFML5, LXFML5Tester, ModelSaverLXFML5,
  String::Append(float), DoubleToStr: addresses above
- lu-toolbox (github.com/Squareville/lu-toolbox): LXFML import pipeline
- NexusDashboard (github.com/DarkflameUniverse/NexusDashboard): LXFML parsing reference
