# LXFML (LEGO XML Format Markup Language) Format

**Extension:** `.lxfml`
**Used by:** the LEGO Universe client for brick models (res/brickmodels/, and the
UserMade/ models the server sends down), and LEGO Digital Designer's own part database
(Assemblies/*.lxfml).

## Overview

LXFML is LEGO's XML format for brick models. The version in the root element decides the
layout; the game reads 4.0 and 5.0 only.

| Version | Placement | Written by | What it added |
|---------|-----------|------------|---------------|
| 2.0 | `<Scene><Model><Group><Part>`, as 4.0 | early tools | the first known layout: cameras, joints between groups, instructions |
| 2.1 | `<Models><Model><Group><Brick rotPivW ... x y z>` | early LDD | another layout: rotation with a turning point, assemblies, `SubBrick`, `Prepacks`; the version is in `majorVersion`/`minorVersion` |
| 4.0 | `<Scene><Model><Group><Part angle ax ay az tx ty tz>` | LEGO Digital Designer 2.1-4.1 | `Brand`, `BrickSet`, `SubMaterial`, `Decoration`, item numbers, camera distance |
| 5.0 | `<Bricks><Brick><Part><Bone transformation=...>` | LEGO Universe tools and server ("LEGO Universe" 0.0, "CCOP" 0.0), LDD | bones, `RigidSystems`, `GroupSystems`, behaviors |
| 5.2 | as 5.0 | a building instruction tool | one `BuildingInstruction` below the root with `Steps`, `SubBuild`, `In`; animations |
| 5.4-5.14 | as 5.0 | LEGO Digital Designer Pro | revision letters (`3024;B`), `uuid`, `partType`, several bones per flexible part, camera and fitting boxes per step, `Explode` with arrows, `BrickGroupSystem`, stickers, switches in `Behaviors`, extra views, gears |
| 6.0-6.3 | as 5.0 | LDD Pro | `versionPatch`, `Added`/`Removed` per view, function arrows, `ExplodeRanges`, `VisibilityRanges` in every file |
| 7.0 | as 5.0 | LDD Pro | `Bags` in place of the group system BOMBags, `Configurations` with content |
| 8.0-8.1 | as 5.0 | LDD Pro | every reference by `uuid` instead of `refID`; `BIGraph`; instructions inside `BuildingInstructions`; lists of numbers became child elements |
| 9.0-9.1 | as 5.0 | LDD Pro | several instructions per file with dependencies, merged models |

Version 2 is two formats: the 2.0 file known has the `Scene` layout of version 4, the 2.1 files
have `Models`.

`LxfmlFile::bricks` is the same simple list for every version: a brick, its parts, colours and places. For 2.0
and 4.0 a part's place is taken inside the place of its `<Group>` (201 of the 1,678 version 4.0 files of the
clients have a group that is not at the origin), and `<SubMaterial>` and `<Decoration>` become the lists of a
5.0 part. In 2.1 model, groups and bricks each have a place inside the one around them, with a turn about its
own `rotPiv` point. `scene` and `v2_models` hold everything as it is in the file.

### Old sets of bricks

The client changes some bricks when it loads a model. `lxfml_client_brick` does the same, and
`assemble_lxfml` uses it; `LxfmlFile` always has what is in the file.

- **New numbers.** 22 designs of a 5.0 file get the number of their successor, always; two of a 4.0 file.
- **Moved shapes.** The shapes of 18 designs were drawn about another point later. In a 5.0 file whose
  `<BrickSet version>` is 68 or less (two designs) or 279 or less (16), the client moves them inside the
  part's first bone, two of them with a turn about X. In 4.0 it moves four designs, below set 38, 38.3 and 39.
- **The version** is up to four whole numbers: 38.10 is newer than 38.3. Without one nothing is moved.

Of the clients' files, 11 of version 5.0 have a brick that is moved. The client also gives a part with one
bone the bones of its primitive when that has more; this is not done here.

### Schemas

[schema/](schema/) has an XSD per version or group of versions, written from the files. Every
element and attribute has a short text, which ends with where its meaning comes from; "meaning not
known" is meant literally. `tests/lxfml_validate.py FOLDER...` checks files with xmllint against the
schema of their version.

Of 6,717 different files (2,373 of them from 5.2 to 9.1) all but three are valid. Those three have
text between elements that belongs to nothing: two of 4.0 a `\`, the one of 5.2 a leftover in
`Cameras`.

Game clients (every distinct `.lxfml` in the client history database, 3,744 files):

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
  element (`0x96dae9`). No file has them.
- **Behaviors**: `<Behavior BehaviorName="..."><Attribute Key="..." Value="..."/></Behavior>`. The client
  reads a `<Behaviors>` wrapper only directly below `<LXFML>`; in Brick, Part, Bone and Group it reads
  `<Behavior>` as a direct child and skips a wrapper (LEGO's guide shows wrappers everywhere). It
  keeps and saves them, and nothing acts on them. From 5.4 on `<Behaviors>` holds other children,
  one per property (`<CollisionDisabled/>`, `<StickerAttributes .../>`).

## Reading and writing in lu-assets

- `xml_parse` / `xml_write` (common/xml) is the lossless layer: every corpus file comes
  back byte for byte. An editor that must keep a file's formatting edits that tree.
- `lxfml_parse` builds the typed `LxfmlFile` from that tree, for every version. Everything it does
  not read is listed in `LxfmlFile::unmodeled`: element and attribute paths, text, comments, and
  numbers that don't parse. Nothing is dropped silently. For 2.0 to 5.0 the list is empty except for
  2 hand-edited files that carry a stray `\` between elements.
- From 5.2 on there are fields for bricks, parts, bones, ids, stickers, rigids and joints, bags, and
  the instruction: steps, sub-builds, views with camera and boxes, moved parts and their arrows,
  extra pictures. The rest is kept as it stands: most structs have a `source` with every attribute as
  it was spelled, the order of the children, and the children that have no field, as `LxfmlNode`. To
  these belong selection sets, `VisibilityRanges`, `ExplodeRanges`, `Configurations`, `BIGraph`,
  `Animations`, function arrows, gears, and what is added to or removed from a picture. `<Behaviors>`
  is the list `properties`.
- `lxfml_write` regenerates the XML from the typed model.
  - Up to 5.0 it writes in the style most files use: 17 significant digits, the usual attribute order,
    and the file's own line ending. The digits are those of Microsoft's older C runtimes, whose
    rounding is reproduced ([crt_number.h](crt_number.h)). The others come back with the same content
    in a different spelling: numbers written by hand, alphabetical attribute order (LDD part
    database), tabs, " />", and the two stray-text files. The round-trip sweep checks this by parsing
    the written file again and comparing models.
  - From 5.2 on it uses the spelling in `source` for every field that still has the same value, and
    14 significant digits (as LDD Pro does) for a changed or new one. A child that is added goes
    after the others of its name.

| Versions | Files | Byte for byte |
|---|---|---|
| 2.0 | 1 | 0 (tabs) |
| 2.1 | 6 | 6 |
| 4.0 | 1,709 | 1,647 |
| 5.0 | 2,627 | 2,044 |
| 5.2 | 1 | 0 (stray text) |
| 5.4-5.14 | 514 | 513 (one written by hand, with tabs) |
| 6.0-6.3 | 243 | 243 |
| 7.0 | 334 | 334 |
| 8.0-8.1 | 328 | 328 |
| 9.0-9.1 | 954 | 954 |

The files that are not the same byte for byte have the same content when read again; only the two of
4.0 with stray text lose that text.

## References

- legouniverse.exe (Ghidra): ModelLoaderLXFML5, LXFML5Tester, ModelSaverLXFML5,
  String::Append(float), DoubleToStr: addresses above
- lu-toolbox (github.com/Squareville/lu-toolbox): LXFML import pipeline
- NexusDashboard (github.com/DarkflameUniverse/NexusDashboard): LXFML parsing reference
