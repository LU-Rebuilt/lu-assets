# LUZ (Zone) Format

**Extension:** `.luz`
**Used by:** The LEGO Universe client to define zone layout, including scenes, boundaries, transitions, and paths

## Overview

LUZ files define the top-level structure of a game zone: which scenes (LVL files) compose it, player spawn points, zone boundaries, inter-zone transitions, and all NPC/platform/spawner/racing/rail paths.

The LU client ships LUZ files in multiple versions:

| Version | Notes |
|---------|-------|
| 30 | Oldest format |
| 33 | |
| 35 | |
| 36 | Most common — bulk of live content |
| 37 | |
| 38 | |
| 39 | |
| 40 | |
| **41** | Latest version — newer zones |

Version affects which fields are present in headers, scenes, and paths. The parser handles all versions from 30 to 41.

## Binary Layout

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       version (30–41 in shipped client)
+0x00   4     u32       file_revision (if version > 35)
+0x00   4     u32       world_id
+0x00   12    f32[3]    spawn_position (x, y, z)
+0x00   16    f32[4]    spawn_rotation (x, y, z, w quaternion)

--- Scenes ---
+0x00   4     u32       scene_count
  Per scene:
  +0x00  1    u8        filename_len
  +0x01  N    char[N]   filename — relative path to .lvl file
  +N     4    u32       scene_id
  +N+4   4    u32       scene_type — 0=General, 1=Audio
  +N+8   1    u8        name_len
  +N+9   M    char[M]   scene_name
  (version 33 only: Vec3 scene_position + f32 scene_radius + u8[3] color)

--- Boundaries ---
  Read after scenes: zone boundary lines for transitions.
  Per boundary:
  +0x00  12   f32[3]    normal
  +0x0C  12   f32[3]    point
  +0x18  2    u16       dest_map_id
  +0x1A  2    u16       dest_instance_id
  +0x1C  4    u32       dest_clone_id
  +0x20  4    u32       dest_scene_id
  +0x24  12   f32[3]    spawn_location

--- String fields ---
  u1_wstr raw_path       — terrain heightmap file path (.raw)
  u1_wstr zone_name      — display name (version > 30)
  u1_wstr zone_description (version > 30)

--- Transition Data (version >= 32) ---
  Per transition:
    2 points (version <= 33 or >= 39), 5 points (version 34-38)
    Per point:
    +0x00  4  u32       scene_id
    +0x04  4  u32       layer_id
    +0x08  12 f32[3]    position

--- Path Chunk (version >= 35) ---
  +0x00  4    u32       path_chunk_size
  +0x04  4    u32       path_chunk_version (the client rejects >= 2)
  +0x08  4    u32       num_paths (the client rejects >= 10000)
  Per path (LevelPath::FromBuffer @ 0108b150; path_version must be < 19):
  +0x00  4    u32       path_version
  +0x04  var  u1_wstr   name
  path_version < 3:  u1_wstr type_name ("platform" -> MovingPlatform, else NPC)
  path_version >= 3: u32 path_type (see LuzPathType enum)
  +var   4    u32       flags
  +var   4    u32       behavior (0=Loop, 1=Bounce, 2=Once) — every path version
  Type data: Property from path_version 3, Spawner and Camera from 4,
  MovingPlatform from 13. Waypoints: below path_version 3 every waypoint is
  the platform form (rotation, lock, speed, wait) followed by a config list.
```

### LuzPathType Enum

```
Value  Type
-----  ----
0      NPC — creature movement paths
1      MovingPlatform — elevators, bridges
2      Property — player property boundaries
3      Camera — cinematic spline paths
4      Spawner — object spawner nodes
5      Showcase — buildarea zones
6      Racing — track waypoints
7      Rail — Ninjago rail paths
```

## Version

The LU client ships LUZ files in versions 30 through 41. The version field (u32 at offset 0x00) controls extensive conditional parsing:

| Version threshold | Feature |
|-------------------|---------|
| < 30 | Each scene is only a u32 SceneTable id (no file name) |
| > 30 | `zone_name` and `zone_description` strings present |
| >= 32 | Transition data section present |
| only v33 | Scene position, radius, and color fields (removed in later versions) |
| 34-38 | 5-point transitions (vs. 2-point in <= 33 or >= 39) |
| > 35 | `file_revision` field present |
| >= 35 | Path chunk section present |

Path waypoints also have per-path versioning (`path_version` field), controlling which path-type-specific fields are present (e.g. property display name at path_version >= 5, time-based movement at path_version >= 18).

## Key Details

- Little-endian byte order
- No magic number; version field is the first 4 bytes
- Client files range from version 30 to 41
- Strings use u1_wstr (u8 length + UTF-16LE chars) or u4_wstr (u32 length + UTF-16LE chars)
- Path waypoint configs use binary LDF (key-value pairs)
- Scene filenames use backslash separators, normalized to forward slashes by readers
- Verified against legouniverse.exe: ReadLUZFile @ 010438a0, ReadLUZPaths @ 0108caa0

## References

- lcdr/lu_formats luz.ksy (github.com/lcdr/lu_formats)
- DarkflameServer Zone.cpp LoadPath() (github.com/DarkflameUniverse/DarkflameServer)
- Ghidra RE of legouniverse.exe
