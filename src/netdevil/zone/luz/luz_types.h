#pragma once

#include "netdevil/common/ldf/ldf_types.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>
#include <utility>
#include <stdexcept>

namespace lu::assets {

// LUZ (Zone) file parser — complete format including transition data and path chunks.
//
// The client history has versions 20, 30 and 33 to 41 (1.10.64 ships 36 to 41; see
// README.md for counts). The format is:
//   version u32  →  [file_revision u32]  →  world_id u32  →  spawn_pos/rot
//   →  scene_count  →  scenes[]  →  boundaries[]
//   →  raw_path string  →  [zone_name / zone_description strings, version > 30]
//   →  transition_data (version >= 32)
//   →  path_chunk_size u32 + path_chunk (version >= 35)
//
// Version <= 30 exception: a few editor map files of version 30 (and one of version 20)
// end in a zone name string, which the client never reads (it reads names only after
// 30). Those bytes are kept as LuzFile::unread_tail, not as the zone name.
//
// RE sources (legouniverse.exe):
//   ReadLUZFile          @ 010438a0
//   ReadScenes           @ 01043400
//   ReadSceneAndLayer    @ 004b6d00
//   ReadZoneBoundaryLines@ 01018490
//   ReadTransitionData   @ 0102e0f0
//   ReadLUZPaths         @ 0108caa0
//   LevelPath::FromBuffer@ 0108b150
//
// References:
//   - lcdr/lu_formats luz.ksy (github.com/lcdr/lu_formats) — authoritative Kaitai Struct spec
//   - DarkflameServer (github.com/DarkflameUniverse/DarkflameServer) — Zone.cpp LoadPath()

struct LuzError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};

// ── Scenes ────────────────────────────────────────────────────────────────────

// LuzFile::ReadScenes @ 01043400.
//   version < 30:  a scene is only a u32 SceneTable id (in `id`; no file name).
//   30..32:        a file name only; the client numbers the scenes 0, 1, 2... (`id` = index).
//   >= 33:         file name, u32 id, u32 layer, name, 3 bytes the client skips
//                  (and in version 33 only, 16 more skipped bytes before them).
struct LuzScene {
    std::string filename;  // Relative path to .lvl file (backslashes normalized to /)
    uint32_t id = 0;
    // The layer. A scene (one `id`) is made of layers, each a .lvl of its own; all of them
    // are loaded together. The client gives the numbers no meaning beyond this: layer 0 must
    // exist or the scene is skipped, and the scene's .lutriggers file belongs to layer 0.
    // Level designers used 1 for sounds ("Audio"/"Sound") and 2 for effects ("FXs").
    uint32_t type = 0;
    std::string name;
    // Version 33 only: 16 bytes the client skips in two steps, 12 and 4 (ReadScenes): a point
    // and a number, by the community's names a bounding sphere. The number is +inf in all 9
    // version-33 files of the client history, and no program that writes them is known.
    Vec3 scene_position = {0, 0, 0};
    float scene_radius = 0.0f;
    // The scene's colour in the level editor; the client skips it. The editor built into a
    // development client starts a scene at 255,255,255, writes the three bytes of the scene
    // in memory as they are, and has no way left to change them, so newer files are white.
    // It never reads one of them as red, green or blue: the order here (R, B, G) is the
    // community's and cannot be checked. No client draws with it: the scene map view has a fixed
    // palette by scene number. Versions 33 to 35 always have 189,189,189, 36 is mixed (the 0.179
    // client's editor saved unset memory), 37 to 41 white in all but 2 of 2,792 scenes.
    uint8_t color_r = 255, color_g = 255, color_b = 255;
};

// ── Boundaries ────────────────────────────────────────────────────────────────

// Zone boundary line for transitions between zones (40 bytes on disk).
// ReadZoneBoundaryLines @ 01018490: normal, point, a u32 zone id (map id in the low 16
// bits, instance id in the high 16), u32 scene id, spawn location. There is no clone id.
// The client makes a plane of normal and point, sets the target scene's layer to 0, keeps
// the list in its Zone, and nothing was found that uses it. No file has one: the level
// editor of a development client writes the count as a constant 0.
struct LuzBoundary {
    Vec3 normal;
    Vec3 point;
    uint16_t dest_map_id = 0;
    uint16_t dest_instance_id = 0;
    uint32_t dest_scene_id = 0;
    Vec3 spawn_location;
};

// ── Transition Data (version >= 32) ───────────────────────────────────────────

// One end of a zone-to-zone transition portal.
// Verified from ReadTransitionData @ 0102e0f0.
struct LuzTransitionPoint {
    uint32_t scene_id = 0;
    uint32_t layer_id = 0;
    Vec3 position;
};

// A transition between two zones. Each transition has exactly:
//   2 points if version <= 33 or version >= 39  (all live client files: version 41 → 2 points)
//   5 points if version 34-38
struct LuzTransition {
    std::string name;      // version < 40: transition name (u1_str)
    float       width = 0; // version < 40: transition width
    std::vector<LuzTransitionPoint> points;
};

// ── Path Chunk (version >= 35) ────────────────────────────────────────────────

// Key-value config entries attached to NPC/spawner/rail waypoints.
// LdfConfig is defined in ldf_types.h — raw string key-value pairs.

// Path type enum (ePathType). Values from lu_formats/luz.ksy and community RE'd.
// Before path version 3 a path has no type number: the client derives it from the type
// name ("platform" -> MovingPlatform, anything else -> NPC).
enum class LuzPathType : uint32_t {
    NPC            = 0,  // NPC/creature movement paths
    MovingPlatform = 1,  // Moving platform paths (elevators, swinging bridges)
    Property       = 2,  // Player property zone boundaries
    Camera         = 3,  // Cinematic camera spline paths
    Spawner        = 4,  // Object spawner nodes
    Showcase       = 5,  // Buildarea/showcase zones
    Racing         = 6,  // Racing track waypoints
    Rail           = 7,  // Rail (Ninjago) paths
};

// Path behavior: what happens when the last waypoint is reached.
enum class LuzPathBehavior : uint32_t {
    Loop   = 0,
    Bounce = 1,
    Once   = 2,
};

// Per-path extra data for MovingPlatform paths.
// Verified from LevelPath::FromBuffer @ 0108b150.
struct LuzPlatformPathData {
    std::string traveling_audio_guid;  // path_version >= 13 and < 18 (GUID string)
    bool time_based_movement = false;  // path_version >= 18
};

// Per-path extra data for Property paths.
struct LuzPropertyPathData {
    uint32_t property_path_type = 0;    // 0=bounded, 1=entire_zone, 2=generated_rectangle
    uint32_t price = 0;
    uint32_t rental_time = 0;
    uint64_t associated_zone = 0;       // packed LWOOBJID: mapId(u16)|instanceId(u16)|cloneId
    std::string display_name;           // path_version >= 5, u1_wstr
    std::string display_desc;           // path_version >= 5, u4_wstr
    uint32_t property_type = 0;         // path_version >= 6: 0=premiere,1=prize,2=lup,3=headspace
    uint32_t clone_limit = 0;           // path_version >= 7
    float reputation_multiplier = 0;    // path_version >= 7
    uint32_t period_type = 0;           // path_version >= 7
    uint32_t achievement_required = 0;  // path_version >= 8
    Vec3 zone_position;                 // path_version >= 8
    float max_build_height = 0;         // path_version >= 8
};

// Per-path extra data for Camera paths.
struct LuzCameraPathData {
    std::string next_path;         // next camera path name (u1_wstr)
    bool rotate_player = false;    // path_version >= 14
};

// Per-path extra data for Spawner paths.
struct LuzSpawnerPathData {
    uint32_t spawned_lot = 0;
    uint32_t respawn_time = 0;
    int32_t  max_to_spawn = -1;    // -1 = infinite
    uint32_t num_to_maintain = 0;
    uint64_t spawner_object_id = 0;
    bool activate_on_load = false; // path_version >= 9
};

// A single waypoint on a path. Fields are populated based on the parent path's type.
// Check path_type to know which fields are valid.
struct LuzWaypoint {
    Vec3 position;

    // Platform, Camera, Spawner, Racing, Rail
    Quat rotation;

    // -- MovingPlatform only --
    bool  lock_player = false;
    float platform_speed = 0;
    float platform_wait = 0;
    std::string depart_audio_guid;   // path_version >= 13
    std::string arrive_audio_guid;   // path_version >= 13

    // -- Camera only --
    float camera_time = 0;
    float camera_fov = 0;
    float camera_tension = 0;
    float camera_continuity = 0;
    float camera_bias = 0;

    // -- Racing only --
    bool  is_reset_node = false;
    bool  is_non_horizontal_camera = false;
    float plane_width = 0;
    float plane_height = 0;
    float shortest_distance_to_end = 0;

    // -- Rail only --
    float rail_speed = 0;           // path_version > 16

    // -- NPC, Spawner, Rail: LDF key-value config --
    LdfConfig config;
};

// A single path in the path chunk.
// LevelPath::FromBuffer @ 0108b150 (path versions 0..18; 19 and up are rejected):
//   name; version < 3: type name (type from it), else u32 type; u32 flags; u32 behavior
//   Property    (version > 2):  u32 path type, price, rental time, u64 zone;
//                               > 4: name, description; > 5: type; > 6: clone limit,
//                               reputation multiplier, period; > 7: achievement,
//                               zone position, max build height
//   Spawner     (version > 3):  lot, respawn time, max to spawn, num to maintain, object id;
//                               > 8: activate-on-load byte
//   Camera      (version > 3):  next path; > 13: rotate-player byte
//   Platform    (version > 12): < 18: travel sound; else time-based-movement byte
//   Waypoints: position, then
//     version < 3 or Platform: rotation, lock, speed, wait; > 12: depart/arrive sounds
//     version < 3 or NPC:      config (at most 99 entries)
//     Camera: rotation, time, fov, tension, continuity, bias
//     Racing: rotation, reset node, non-horizontal camera, plane width/height, distance
//     Rail:   rotation; > 16: speed; config
//     Spawner: rotation, config
// Strings are UTF-16 on disk and UTF-8 here (lossless).
struct LuzPath {
    uint32_t       path_version = 0;
    std::string    name;
    std::string    type_name;   // path_version < 3 only: the type name the type comes from
    LuzPathType    path_type = LuzPathType::NPC;
    uint32_t       flags = 0;
    LuzPathBehavior behavior = LuzPathBehavior::Loop;

    // Type-specific path-level data (only the matching member is populated)
    LuzPlatformPathData  platform;
    LuzPropertyPathData  property;
    LuzCameraPathData    camera;
    LuzSpawnerPathData   spawner;

    std::vector<LuzWaypoint> waypoints;
};

// ── Top-level file ─────────────────────────────────────────────────────────────

struct LuzFile {
    uint32_t version = 0;
    uint32_t file_revision = 0;  // present when version > 35
    uint32_t world_id = 0;
    Vec3 spawn_position;
    Quat spawn_rotation;

    std::vector<LuzScene>    scenes;
    std::vector<LuzBoundary> boundaries;

    std::string raw_path;  // terrain heightmap file path (.raw)

    // zone_name/zone_description: present when version > 30 (ReadLUZFile @ 010438a0);
    // has_zone_name/has_zone_description are set exactly then. (A version-30 file's
    // trailing editor zone name is not a zone name to the client: see unread_tail.)
    bool has_zone_name = false;
    std::string zone_name;
    bool has_zone_description = false;
    std::string zone_description;

    std::vector<LuzTransition> transitions;  // version >= 32
    uint32_t path_chunk_version = 0;         // version >= 35: path chunk version (rejected if >= 2)
    std::vector<LuzPath>       paths;        // version >= 35

    // Bytes after the last field the client reads. Only one shape is accepted: a file of
    // version 30 or older ending in one u8-length string (an editor zone name, which the
    // client does not read before version 31). Any other leftover bytes make luz_parse throw.
    std::vector<uint8_t> unread_tail;
};
} // namespace lu::assets
