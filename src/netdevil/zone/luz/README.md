# LUZ (Zone) Format

**Extension:** `.luz`
**Used by:** The LEGO Universe client to define a zone: its scenes (`.lvl` files), spawn
point, terrain file, zone-to-zone transitions and paths (NPC, platform, property,
camera, spawner, showcase, racing and rail)

## Versions in the client history

The first u32 is the version. Distinct files per version, over every client in the
history (560 distinct contents: 498 plain files and 62 that the 1.7.45 and 1.9.76 dumps
keep as SD0 cut from a pack, which `sd0_unwrap` opens, see
[SD0](../../archive/sd0/README.md); 46 of those inflate to one of the 498, the other 16 are
counted here under their own version):

| Version | Files | Where |
|---------|-------|-------|
| 20 | 1 | a pre-release build only (`res/.luz`, 20 bytes) |
| 30 | 4 | alpha map leak |
| 33 | 9 | alpha map and later leaks |
| 34 | 1 | alpha map leak |
| 35 | 23 | 0.179.12, 0.185.20, leaks |
| 36 | 273 | most of 0.179–0.190; still 4 zones in 1.10.64 |
| 37 | 13 | 0.186–0.189, leaks |
| 38 | 65 | 0.189–1.4.49; 1 zone in 1.10.64 |
| 39 | 11 | 1.1.18 to 1.10.64 (3 zones in 1.10.64) |
| 40 | 22 | 1.2.20 to 1.10.64 (3 zones in 1.10.64) |
| 41 | 92 | 1.4.49 and later; 28 of the 39 zones in 1.10.64 |

1.10.64 ships versions 36, 38, 39, 40 and 41.

## Binary Layout

Little-endian. No magic. The reader follows `LuzFile::ReadLUZFile` @ 010438a0;
`rev` below is the version, read as 20 when it is lower.

```
u32       version
rev > 35: u32 file_revision
u32       world_id                    (the zone's map id)
rev > 37: f32[3] spawn_position, f32[4] spawn_rotation (W, X, Y, Z)
scene count: u8 (rev < 37) or u32 (rev >= 37), then per scene (ReadScenes @ 01043400):
  rev < 30:  u32 SceneTable id, nothing else
  rev >= 30: u8-length string  filename (the .lvl, backslash-separated)
             rev 30-32: nothing more; the client numbers the scenes 0, 1, 2, ...
             rev > 32:  u32 scene id, u32 layer (scene type),
                        u8-length string name,
                        rev == 33 only: f32[3] position + f32 radius (skipped by the client),
                        u8[3] (skipped by the client; the scene's colour in the editor)
u8        boundary count, then per boundary (ReadZoneBoundaryLines @ 01018490), 40 bytes:
            f32[3] normal, f32[3] point,
            u32 zone id (map id in the low 16 bits, instance id in the high 16),
            u32 scene id, f32[3] spawn location
u8-length string raw_path             (the terrain .raw)
rev > 30: u8-length string zone_name, u8-length string zone_description
rev > 31: u32 transition count, then per transition (ReadTransitionData @ 0102e0f0):
            rev < 40: u8-length string name (read, unused), f32 width
            2 points (rev < 34 or >= 39) or 5 points (rev 34-38), each:
              u32 scene id, u32 layer id, f32[3] position
rev > 34: u32 path chunk size, then that many bytes (ReadLUZPaths @ 0108caa0):
            u32 path chunk version (the client rejects >= 2)
            u32 path count (the client rejects >= 10000)
            paths (below)
rev <= 30: optionally one more u8-length string (an editor zone name the client does
           not read); kept as LuzFile::unread_tail
```

The u8-length strings in the header are narrow (one byte per character). Everything
in the path chunk is UTF-16LE (`u8` or `u32` character count, then the characters).

### Paths (LevelPath::FromBuffer @ 0108b150; path versions 0 to 18)

```
u32   path_version (the client rejects >= 19)
wstr8 name
path_version < 3:  wstr8 type name ("platform" -> MovingPlatform, anything else -> NPC)
path_version >= 3: u32 path type (enum below)
u32   flags
u32   behavior (0 = loop, 1 = bounce, 2 = once)
type data:
  Property (path_version > 2): u32 property path type, u32 price, u32 rental time,
           u64 associated zone; > 4: wstr8 display name, wstr32 description;
           > 5: u32 property type; > 6: u32 clone limit, f32 reputation multiplier,
           u32 period type; > 7: u32 achievement required, f32[3] zone position,
           f32 max build height
  Spawner  (path_version > 3): u32 spawned LOT, u32 respawn time, s32 max to spawn,
           u32 number to maintain, u64 spawner object id; > 8: u8 activate on load
  Camera   (path_version > 3): wstr8 next path; > 13: u8 rotate player
  MovingPlatform (path_version > 12): < 18: wstr8 travelling sound; else u8 time-based movement
u32   waypoint count (the client rejects >= 10000), then per waypoint:
  f32[3] position, then
  path_version < 3 or MovingPlatform: f32[4] rotation (W first), u8 lock player,
           f32 speed, f32 wait; > 12: wstr8 depart sound, wstr8 arrive sound
  path_version < 3 or NPC: config
  Camera:  f32[4] rotation, f32 time, f32 field of view, f32 tension, f32 continuity, f32 bias
  Racing:  f32[4] rotation, u8 reset node, u8 non-horizontal camera, f32 plane width,
           f32 plane height, f32 shortest distance to end
  Rail:    f32[4] rotation; > 16: f32 speed; config
  Spawner: f32[4] rotation, config
config: u32 count (the client rejects more than 99), then count × (wstr8 key, wstr8 value)
```

| Path type | Value | Paths | Waypoints |
|-----------|-------|-------|-----------|
| NPC | 0 | 2,125 | 12,902 |
| MovingPlatform | 1 | 1,694 | 7,179 |
| Property | 2 | 93 | 3,439 |
| Camera | 3 | 8,782 | 31,622 |
| Spawner | 4 | 4,079 | 27,823 |
| Showcase | 5 | 216 | 883 |
| Racing | 6 | 84 | 2,395 |
| Rail | 7 | 174 | 2,433 |

(Counts over the distinct files, so a zone shipped unchanged in many clients counts once.)

## What the client files contain

Over the 514 distinct readable `.luz` files:

- No file has a boundary line: the count is 0 everywhere, and the zone saver of the level
  editor in a development client writes it as a constant 0. The 40-byte layout above comes
  from the client's reader. The client stores the boundaries (a plane from normal and point,
  the target zone, the target scene with its layer set to 0, and the spawn point) and has
  no code that uses them
- Scene types (layer): 0 for 2,524 scenes, 1 for 530 (all named `Audio`/`Sound`), 2 for
  61 (Nexus Tower's `FXs` scenes, `*_fxs.lvl`). Layers 1 and 2 have those names in every
  zone of every client. The client keeps scenes in a map from scene id to layer
  (`ReadScenes`, `0x01043400`). Every layer of a scene is a `.lvl` of its own, and all are
  loaded together; the scene loader (`0x0105d4d1`) treats each the same way. The numbers
  have no meaning of their own, with two exceptions: a scene without a layer 0 is skipped,
  and the triggers file is the one of layer 0
- The three skipped bytes per scene are its colour in the level editor: 255,255,255 in 2,499
  scenes, 189,189,189 in 379, 0,0,0 in 76, 40 others in the rest. The editor in a development
  client sets white for a new scene and writes the bytes back as they are; it can no longer
  change them. Which byte is which colour cannot be told: nothing left uses them
- Version 33's skipped scene radius is +inf in all 9 files
- Path chunk version 0 in 15 files, 1 in 499; path versions 2 to 18 occur (16 is the
  commonest, 8,811 paths); the 75 paths below version 3 name their type `npc` or
  `platform`
- Path flags are 0 or 1; behaviors 0, 1 and 2 all occur
- Version 30 files: all 4 end in an editor zone name the client does not read; the
  version 20 file ends in an empty one
- `file_revision` is 0 below version 36 (the field is absent there) and a save counter
  from 36 on (up to 6,539)

## Library notes

- `luz_parse` throws `LuzError` on a short read, on anything the client rejects (path
  chunk version >= 2, >= 10000 paths or waypoints, path version >= 19, more than 99
  config entries) and on any byte left over, except the optional unread string of
  files up to version 30
- `luz_write` writes every field from the struct, so edits reach the file; it throws
  instead of writing something it cannot store or the client would reject: more than
  255 scenes before version 37, more than 255 boundaries, a transition with the wrong
  number of points for the version, transitions before version 32, paths before
  version 35, the path limits above, or an 8-bit-length string over 255 characters
- Fields a version does not store (e.g. the spawn point below 38, scene ids for
  versions 30-32) are not written; the reader leaves them at their defaults (scene ids
  then count up from 0, as in the client)
- Scene file names are given with forward slashes; the writer puts backslashes back
- The JSON form (`luz_json.h`) carries every field, so JSON -> `luz_write` reproduces
  the file

## Round trip

All 498 plain distinct `.luz` files, and the 16 from the SD0 copies that are not
one of them, round-trip byte for byte; the JSON round trip and an
edit-every-field check (parse, change, write, re-parse) also pass on all of them. The
other 46 copies inflate to one of the 498.

## References

- lcdr/lu_formats luz.ksy (github.com/lcdr/lu_formats)
- DarkflameServer Zone.cpp LoadPath() (github.com/DarkflameUniverse/DarkflameServer)
- legouniverse.exe 1.10.64: ReadLUZFile @ 010438a0, ReadScenes @ 01043400,
  ReadZoneBoundaryLines @ 01018490, ReadTransitionData @ 0102e0f0, ReadLUZPaths @ 0108caa0,
  LevelPath::FromBuffer @ 0108b150
