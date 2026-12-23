#include <gtest/gtest.h>
#include "netdevil/zone/luz/luz_reader.h"

#include <cstring>
#include <vector>
#include <string>
#include <cstdint>

using namespace lu::assets;

namespace {

// Helper to write binary data
struct LuzBuilder {
    std::vector<uint8_t> data;

    void u8(uint8_t v) { data.push_back(v); }
    void u32(uint32_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    void u64(uint64_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 8);
    }
    void s32(int32_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    void f32(float v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    // u8-prefixed ASCII string
    void str8(const std::string& s) {
        u8(static_cast<uint8_t>(s.size()));
        data.insert(data.end(), s.begin(), s.end());
    }
    // u8-prefixed UTF-16LE wide string (ASCII subset only)
    void wstr8(const std::string& s) {
        u8(static_cast<uint8_t>(s.size()));
        for (char c : s) { u8(static_cast<uint8_t>(c)); u8(0); }
    }
    // u32-prefixed UTF-16LE wide string
    void wstr32(const std::string& s) {
        u32(static_cast<uint32_t>(s.size()));
        for (char c : s) { u8(static_cast<uint8_t>(c)); u8(0); }
    }
    // LDF entry: wstr8 key + wstr8 value
    void ldf_entry(const std::string& key, const std::string& val) {
        wstr8(key); wstr8(val);
    }
    // Full LDF block: count + entries
    void ldf(std::initializer_list<std::pair<std::string,std::string>> entries) {
        u32(static_cast<uint32_t>(entries.size()));
        for (auto& [k,v] : entries) ldf_entry(k, v);
    }
    // Quaternion WXYZ
    void quat(float w, float x, float y, float z) {
        f32(w); f32(x); f32(y); f32(z);
    }
    // Vec3
    void vec3(float x, float y, float z) {
        f32(x); f32(y); f32(z);
    }
};

// Build a minimal valid v41 LUZ with two scenes, no boundaries, no transitions,
// and a single NPC path with two waypoints.
std::vector<uint8_t> build_v41_luz_with_paths() {
    LuzBuilder b;

    // Header
    b.u32(41);           // version
    b.u32(4884);         // fileRevision (> 35 → read separately)
    b.u32(1100);         // world_id

    // Spawn (revision > 37)
    b.vec3(10.0f, 20.0f, 30.0f);
    b.quat(1.0f, 0.0f, 0.0f, 0.0f);

    // Scenes (u32 count, revision >= 37)
    b.u32(2);
    // Scene 0: filename, sceneId, layerId, name, color
    b.str8("global.lvl"); b.u32(0); b.u32(0); b.str8("Global"); b.u8(255); b.u8(0); b.u8(0);
    // Scene 1
    b.str8("audio.lvl");  b.u32(1); b.u32(1); b.str8("Audio");  b.u8(0); b.u8(0); b.u8(0);

    // Boundaries: 0
    b.u8(0);

    // Zone strings
    b.str8("test.raw");
    b.str8("TestZone");
    b.str8("A zone for testing");

    // Transition data (v >= 32): 1 transition, 2 points each (v41 >= 39)
    b.u32(1);
    // point 0: sceneId(u32) + layerId(u32) + pos
    b.u32(0); b.u32(0); b.vec3(100.0f, 50.0f, 200.0f);
    // point 1
    b.u32(1); b.u32(0); b.vec3(-100.0f, 50.0f, -200.0f);

    // Path chunk (v >= 35)
    // We'll fill chunk_size after writing the chunk contents
    size_t chunk_size_pos = b.data.size();
    b.u32(0);     // chunk_size placeholder
    size_t chunk_start = b.data.size();

    b.u32(1);     // chunk_version
    b.u32(1);     // num_paths = 1

    // NPC path (path_type=0): path_version=12, name="TestPath", behavior=loop
    b.u32(12);                    // path_version
    b.wstr8("TestPath");          // path name (u8 wstr)
    b.u32(0);                     // path_type = NPC
    b.u32(0);                     // flags
    b.u32(0);                     // behavior = loop

    // No path-level data for NPC
    b.u32(2);                     // num_waypoints

    // Waypoint 0
    b.vec3(1.0f, 2.0f, 3.0f);
    b.ldf({{"speed", "3:5.5"}}); // 1 LDF entry

    // Waypoint 1
    b.vec3(4.0f, 5.0f, 6.0f);
    b.ldf({});                    // 0 LDF entries

    // Patch chunk_size
    uint32_t chunk_size = static_cast<uint32_t>(b.data.size() - chunk_start);
    std::memcpy(b.data.data() + chunk_size_pos, &chunk_size, 4);

    return b.data;
}

// Build a v41 LUZ with a Spawner path (to test spawner path-level data and waypoints)
std::vector<uint8_t> build_v41_luz_spawner_path() {
    LuzBuilder b;

    b.u32(41); b.u32(1); b.u32(1000);
    b.vec3(0,0,0); b.quat(1,0,0,0);
    b.u32(1);
    b.str8("s.lvl"); b.u32(0); b.u32(0); b.str8("S"); b.u8(0); b.u8(0); b.u8(0);
    b.u8(0);         // boundaries
    b.str8("s.raw"); b.str8("S"); b.str8("SD");

    // 0 transitions
    b.u32(0);

    size_t csp = b.data.size(); b.u32(0);
    size_t cs = b.data.size();

    b.u32(1);  // chunk_version
    b.u32(1);  // num_paths

    // Spawner path: path_version=12
    b.u32(12);
    b.wstr8("SpawnPath");
    b.u32(4);    // path_type = Spawner
    b.u32(0);    // flags
    b.u32(0);    // behavior

    // Spawner path-level data (path_version >= 4: spawned_lot, respawn_time, max, maintain, object_id, [activate_on_load v>=9])
    b.u32(1234);        // spawned_lot
    b.u32(10);          // respawn_time
    b.s32(-1);          // max_to_spawn = infinite
    b.u32(3);           // num_to_maintain
    b.u64(0xDEADBEEFCAFEBABEull); // spawner_object_id
    b.u8(1);            // activate_on_load (path_version >= 9)

    // 1 spawner waypoint
    b.u32(1);
    b.vec3(10.0f, 0.0f, -5.0f);
    b.quat(1.0f, 0.0f, 0.0f, 0.0f);
    b.ldf({{"spawner_node_id", "1:0"}}); // 1 LDF config entry

    uint32_t chunk_size = static_cast<uint32_t>(b.data.size() - cs);
    std::memcpy(b.data.data() + csp, &chunk_size, 4);

    return b.data;
}

// Build v40 LUZ (same scene format as v41 since both >= 33, but 2-pt transitions, no extra str/float)
std::vector<uint8_t> build_v40_luz() {
    LuzBuilder b;

    b.u32(40);           // version
    b.u32(1);            // fileRevision (> 35)
    b.u32(1200);         // world_id
    b.vec3(5,10,15);     // spawn pos (revision > 37)
    b.quat(1,0,0,0);     // spawn rot

    b.u32(1);            // scene_count (u32, revision >= 37)
    // Scene (v>=33: filename first)
    b.str8("level.lvl"); b.u32(42); b.u32(0); b.str8("TestScene"); b.u8(255); b.u8(128); b.u8(64);

    b.u8(0);             // boundaries

    b.str8("test.raw"); b.str8("Old Zone"); b.str8("Old description");

    // Transitions (v>=32): 0 transitions (v40 >= 39 → 2 pts per trans, no extra str/float)
    b.u32(0);

    // Path chunk (v>=35): 0 paths
    b.u32(8); b.u32(1); b.u32(0);  // chunk_size=8, version=1, paths=0

    return b.data;
}

// Build a version-30 LUZ matching the internal/editor-dump exception: a zone_name
// string past raw_path despite the runtime client's `revision > 30` gate excluding
// exactly version 30 (see LuzFile::has_zone_name). No zone_description follows.
std::vector<uint8_t> build_v30_luz_with_zone_name(const std::string& zone_name) {
    LuzBuilder b;

    b.u32(30);            // version (== 30, the exception case)
    // No file_revision (revision <= 35)
    b.u32(67);            // world_id
    // No spawn pos/rot (revision <= 37)

    b.u8(1);               // scene_count (u8, revision < 37)
    // Scene, revision < 30-or->=33 field rules: at revision==30 (in [30,32]) the scene
    // struct is just the filename — no id/type/name/color.
    b.str8("Zone.lvl");

    b.u8(0);               // boundaries

    b.str8("Zone.raw");
    b.str8(zone_name);     // the version-30 exception string

    return b.data;
}

} // anonymous namespace

// ── Header / scene / zone string tests ────────────────────────────────────────

TEST(LUZ, ParseVersion41Header) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);

    EXPECT_EQ(luz.version, 41u);
    EXPECT_EQ(luz.file_revision, 4884u);
    EXPECT_EQ(luz.world_id, 1100u);
    EXPECT_FLOAT_EQ(luz.spawn_position.x, 10.0f);
    EXPECT_FLOAT_EQ(luz.spawn_position.y, 20.0f);
    EXPECT_FLOAT_EQ(luz.spawn_position.z, 30.0f);
    EXPECT_FLOAT_EQ(luz.spawn_rotation.w, 1.0f);
}

TEST(LUZ, ParseVersion41Scenes) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);

    ASSERT_EQ(luz.scenes.size(), 2u);
    EXPECT_EQ(luz.scenes[0].filename, "global.lvl");
    EXPECT_EQ(luz.scenes[0].id, 0u);
    EXPECT_EQ(luz.scenes[0].type, 0u);
    EXPECT_EQ(luz.scenes[0].name, "Global");
    EXPECT_EQ(luz.scenes[1].filename, "audio.lvl");
    EXPECT_EQ(luz.scenes[1].id, 1u);
    EXPECT_EQ(luz.scenes[1].type, 1u);
    EXPECT_EQ(luz.scenes[1].name, "Audio");
}

TEST(LUZ, ParseVersion41ZoneStrings) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);

    EXPECT_EQ(luz.raw_path, "test.raw");
    EXPECT_EQ(luz.zone_name, "TestZone");
    EXPECT_EQ(luz.zone_description, "A zone for testing");
}

// ── Transition data tests ──────────────────────────────────────────────────────

TEST(LUZ, ParseTransitions) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);

    ASSERT_EQ(luz.transitions.size(), 1u);
    ASSERT_EQ(luz.transitions[0].points.size(), 2u);
    EXPECT_EQ(luz.transitions[0].points[0].scene_id, 0u);
    EXPECT_EQ(luz.transitions[0].points[0].layer_id, 0u);
    EXPECT_FLOAT_EQ(luz.transitions[0].points[0].position.x, 100.0f);
    EXPECT_FLOAT_EQ(luz.transitions[0].points[0].position.y, 50.0f);
    EXPECT_FLOAT_EQ(luz.transitions[0].points[1].scene_id, 1u);
    EXPECT_FLOAT_EQ(luz.transitions[0].points[1].position.x, -100.0f);
}

TEST(LUZ, ZeroTransitions) {
    auto data = build_v40_luz();
    auto luz = luz_parse(data);
    EXPECT_TRUE(luz.transitions.empty());
}

// ── NPC path tests ─────────────────────────────────────────────────────────────

TEST(LUZ, ParseNpcPath) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);

    ASSERT_EQ(luz.paths.size(), 1u);
    const LuzPath& path = luz.paths[0];
    EXPECT_EQ(path.name, "TestPath");
    EXPECT_EQ(path.path_type, LuzPathType::NPC);
    EXPECT_EQ(path.behavior, LuzPathBehavior::Loop);
    EXPECT_EQ(path.path_version, 12u);
}

TEST(LUZ, ParseNpcWaypoints) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);

    ASSERT_EQ(luz.paths.size(), 1u);
    const LuzPath& path = luz.paths[0];
    ASSERT_EQ(path.waypoints.size(), 2u);

    EXPECT_FLOAT_EQ(path.waypoints[0].position.x, 1.0f);
    EXPECT_FLOAT_EQ(path.waypoints[0].position.y, 2.0f);
    EXPECT_FLOAT_EQ(path.waypoints[0].position.z, 3.0f);
    ASSERT_EQ(path.waypoints[0].config.size(), 1u);
    EXPECT_EQ(path.waypoints[0].config[0].first, "speed");
    EXPECT_EQ(path.waypoints[0].config[0].second, "3:5.5");

    EXPECT_FLOAT_EQ(path.waypoints[1].position.x, 4.0f);
    EXPECT_TRUE(path.waypoints[1].config.empty());
}

// ── Spawner path tests ─────────────────────────────────────────────────────────

TEST(LUZ, ParseSpawnerPath) {
    auto data = build_v41_luz_spawner_path();
    auto luz = luz_parse(data);

    ASSERT_EQ(luz.paths.size(), 1u);
    const LuzPath& path = luz.paths[0];
    EXPECT_EQ(path.name, "SpawnPath");
    EXPECT_EQ(path.path_type, LuzPathType::Spawner);

    EXPECT_EQ(path.spawner.spawned_lot, 1234u);
    EXPECT_EQ(path.spawner.respawn_time, 10u);
    EXPECT_EQ(path.spawner.max_to_spawn, -1);
    EXPECT_EQ(path.spawner.num_to_maintain, 3u);
    EXPECT_EQ(path.spawner.spawner_object_id, 0xDEADBEEFCAFEBABEull);
    EXPECT_TRUE(path.spawner.activate_on_load);
}

TEST(LUZ, ParseSpawnerWaypoint) {
    auto data = build_v41_luz_spawner_path();
    auto luz = luz_parse(data);

    ASSERT_EQ(luz.paths.size(), 1u);
    ASSERT_EQ(luz.paths[0].waypoints.size(), 1u);
    const LuzWaypoint& wp = luz.paths[0].waypoints[0];
    EXPECT_FLOAT_EQ(wp.position.x, 10.0f);
    EXPECT_FLOAT_EQ(wp.position.z, -5.0f);
    EXPECT_FLOAT_EQ(wp.rotation.w, 1.0f);
    ASSERT_EQ(wp.config.size(), 1u);
    EXPECT_EQ(wp.config[0].first, "spawner_node_id");
}

// ── v40 parsing ────────────────────────────────────────────────────────────────

TEST(LUZ, ParseVersion40) {
    auto data = build_v40_luz();
    auto luz = luz_parse(data);

    EXPECT_EQ(luz.version, 40u);
    EXPECT_EQ(luz.world_id, 1200u);
    ASSERT_EQ(luz.scenes.size(), 1u);
    EXPECT_EQ(luz.scenes[0].filename, "level.lvl");
    EXPECT_EQ(luz.scenes[0].id, 42u);
    EXPECT_EQ(luz.scenes[0].name, "TestScene");
    EXPECT_EQ(luz.raw_path, "test.raw");
    EXPECT_EQ(luz.zone_name, "Old Zone");
    EXPECT_TRUE(luz.transitions.empty());
    EXPECT_TRUE(luz.paths.empty());
}

// ── Error cases ────────────────────────────────────────────────────────────────

TEST(LUZ, EmptyDataThrows) {
    std::vector<uint8_t> empty;
    EXPECT_THROW(luz_parse(empty), LuzError);
}

// ── Round-trip (luz_write) and version-30 zone_name exception ─────────────────

#include "netdevil/zone/luz/luz_writer.h"
#include "netdevil/zone/luz/luz_json.h"

TEST(LUZ, RoundTripV41ByteIdentical) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);
    EXPECT_EQ(luz_write(luz), data);
}

TEST(LUZ, RoundTripV40ByteIdentical) {
    auto data = build_v40_luz();
    auto luz = luz_parse(data);
    EXPECT_EQ(luz_write(luz), data);
}

TEST(LUZ, Version30TrailingZoneNameIsUnreadData) {
    // The client reads zone names only after version 30: the editor's trailing name is
    // kept as unread bytes, not as the zone name.
    auto data = build_v30_luz_with_zone_name("Gnarled_assetsMIKET");
    auto luz = luz_parse(data);

    EXPECT_EQ(luz.version, 30u);
    EXPECT_EQ(luz.raw_path, "Zone.raw");
    EXPECT_FALSE(luz.has_zone_name);
    EXPECT_TRUE(luz.zone_name.empty());
    EXPECT_FALSE(luz.has_zone_description);
    ASSERT_EQ(luz.unread_tail.size(), 1u + 19u);
    EXPECT_EQ(luz.unread_tail[0], 19);
}

TEST(LUZ, Version30ExceptionRoundTripByteIdentical) {
    auto data = build_v30_luz_with_zone_name("scale_TEST_ASSETS");
    auto luz = luz_parse(data);
    EXPECT_EQ(luz_write(luz), data);
}

TEST(LUZ, Version30WithoutZoneNameRoundTripByteIdentical) {
    // Ordinary version-30 file with no trailing string at all — has_zone_name must stay
    // false and luz_write must not fabricate a string where none existed.
    LuzBuilder b;
    b.u32(30);
    b.u32(1);
    b.u8(1);
    b.str8("Zone.lvl");
    b.u8(0);
    b.str8("Zone.raw");
    auto data = b.data;

    auto luz = luz_parse(data);
    EXPECT_FALSE(luz.has_zone_name);
    EXPECT_EQ(luz_write(luz), data);
}

TEST(LUZ, Version30TrailingBytesThatArentAStringThrows) {
    // Trailing data that doesn't decode as exactly one length-prefixed string filling the
    // rest of the file must be reported as a parse error, not silently absorbed.
    LuzBuilder b;
    b.u32(30);
    b.u32(1);
    b.u8(1);
    b.str8("Zone.lvl");
    b.u8(0);
    b.str8("Zone.raw");
    b.u8(200); // claims a 200-byte string but nowhere near that much data follows
    b.u8(1); b.u8(2); b.u8(3);
    EXPECT_THROW(luz_parse(b.data), LuzError);
}

TEST(LUZ, JsonRoundTripPreservesUnreadTail) {
    auto luz = luz_parse(build_v30_luz_with_zone_name("Gnarled_assetsMIKET"));
    nlohmann::json j = luz;
    auto restored = j.get<lu::assets::LuzFile>();
    EXPECT_EQ(restored.unread_tail, luz.unread_tail);
    EXPECT_EQ(luz_write(restored), luz_write(luz));
}

TEST(LUZ, JsonRoundTripV41AlwaysHasZoneName) {
    auto luz = luz_parse(build_v41_luz_with_paths());
    nlohmann::json j = luz;
    auto restored = j.get<lu::assets::LuzFile>();
    EXPECT_EQ(luz_write(restored), luz_write(luz));
}

TEST(LUZ, JsonWithoutPresenceFlagsDefaultsFromVersion) {
    // Simulates JSON exported before has_zone_name/has_zone_description existed: a
    // version > 30 blob with zone_name/description strings but no explicit flags must
    // still round-trip as present (version > 30 files always carry both on disk).
    nlohmann::json j = luz_parse(build_v40_luz());
    j.erase("has_zone_name");
    j.erase("has_zone_description");

    auto restored = j.get<lu::assets::LuzFile>();
    EXPECT_TRUE(restored.has_zone_name);
    EXPECT_TRUE(restored.has_zone_description);
    EXPECT_EQ(luz_write(restored), build_v40_luz());
}

// ── Client-accurate path versions and scenes ─────────────────────────────────

namespace {
// A version-35 zone (no spawn point, u8 scene count, 5-point transitions) holding `paths`.
std::vector<uint8_t> build_v35_luz(const std::vector<uint8_t>& path_bytes, uint32_t num_paths) {
    LuzBuilder b;
    b.u32(35);
    b.u32(1);          // world id
    b.u8(0);           // scenes
    b.u8(0);           // boundaries
    b.str8("z.raw");
    b.str8("name");
    b.str8("desc");
    b.u32(0);          // transitions
    std::vector<uint8_t> chunk;
    LuzBuilder c;
    c.u32(1);          // path chunk version
    c.u32(num_paths);
    c.data.insert(c.data.end(), path_bytes.begin(), path_bytes.end());
    b.u32(static_cast<uint32_t>(c.data.size()));
    b.data.insert(b.data.end(), c.data.begin(), c.data.end());
    return b.data;
}
} // namespace

TEST(LUZ, PathVersion2TypeComesFromItsName) {
    LuzBuilder p;
    p.u32(2);                 // path version
    p.wstr8("lift");
    p.wstr8("platform");      // type name -> MovingPlatform
    p.u32(0x11);              // flags
    p.u32(1);                 // behavior (bounce)
    p.u32(1);                 // one waypoint: platform block + config
    p.f32(1); p.f32(2); p.f32(3);
    p.quat(1, 0, 0, 0);
    p.u8(1); p.f32(4); p.f32(5);
    p.ldf({{"k", "0:v"}});
    auto data = build_v35_luz(p.data, 1);
    auto luz = luz_parse(data);
    ASSERT_EQ(luz.paths.size(), 1u);
    const auto& path = luz.paths[0];
    EXPECT_EQ(path.path_type, LuzPathType::MovingPlatform);
    EXPECT_EQ(path.flags, 0x11u);
    EXPECT_EQ(path.behavior, LuzPathBehavior::Bounce);
    ASSERT_EQ(path.waypoints.size(), 1u);
    EXPECT_FLOAT_EQ(path.waypoints[0].platform_wait, 5.0f);
    ASSERT_EQ(path.waypoints[0].config.size(), 1u);
    EXPECT_EQ(luz_write(luz), data);
}

TEST(LUZ, PathVersion3CameraAndSpawnerHaveNoPathData) {
    LuzBuilder p;
    p.u32(3); p.wstr8("cam"); p.u32(3); p.u32(0); p.u32(0);  // camera: nothing before v4
    p.u32(0);                                                // no waypoints
    p.u32(3); p.wstr8("sp"); p.u32(4); p.u32(0); p.u32(0);   // spawner: nothing before v4
    p.u32(0);
    auto data = build_v35_luz(p.data, 2);
    auto luz = luz_parse(data);
    ASSERT_EQ(luz.paths.size(), 2u);
    EXPECT_TRUE(luz.paths[0].camera.next_path.empty());
    EXPECT_EQ(luz.paths[1].path_type, LuzPathType::Spawner);
    EXPECT_EQ(luz_write(luz), data);
}

TEST(LUZ, PathVersion19IsRejected) {
    LuzBuilder p;
    p.u32(19); p.wstr8("x"); p.u32(0); p.u32(0); p.u32(0); p.u32(0);
    EXPECT_THROW(luz_parse(build_v35_luz(p.data, 1)), LuzError);
}

TEST(LUZ, WideStringsAreLossless) {
    LuzBuilder p;
    p.u32(18);
    // "é" and an unpaired surrogate, written as raw UTF-16 code units.
    p.u8(2); p.data.push_back(0xE9); p.data.push_back(0x00); p.data.push_back(0x00); p.data.push_back(0xD8);
    p.u32(0); p.u32(0); p.u32(0); p.u32(0);
    auto data = build_v35_luz(p.data, 1);
    auto luz = luz_parse(data);
    EXPECT_EQ(luz.paths[0].name, "\xC3\xA9\xED\xA0\x80");
    EXPECT_EQ(luz_write(luz), data);
}

TEST(LUZ, ScenesBeforeVersion30AreSceneTableIds) {
    LuzBuilder b;
    b.u32(25);
    b.u32(1);          // world id
    b.u8(2);           // two scenes: u32 ids only
    b.u32(7); b.u32(9);
    b.u8(0);           // boundaries
    b.str8("z.raw");
    auto luz = luz_parse(b.data);
    ASSERT_EQ(luz.scenes.size(), 2u);
    EXPECT_EQ(luz.scenes[1].id, 9u);
    EXPECT_TRUE(luz.scenes[1].filename.empty());
    EXPECT_EQ(luz_write(luz), b.data);
}

// ── Re-verification (corpus-driven) ──────────────────────────────────────────

TEST(LUZ, Version20TrailingEmptyStringIsUnreadData) {
    // The one version-20 file in the client history (a pre-release build's res/.luz):
    // 20 bytes, ending in an empty u8-length string after the terrain name. The client
    // reads zone names only after version 30, so it is unread data, as at version 30.
    LuzBuilder b;
    b.u32(20);
    b.u32(53);         // world id
    b.u8(1);           // one scene: a SceneTable id
    b.u32(53);
    b.u8(0);           // boundaries
    b.str8(".raw");
    b.u8(0);           // the unread empty string
    auto luz = luz_parse(b.data);
    EXPECT_EQ(luz.version, 20u);
    EXPECT_EQ(luz.raw_path, ".raw");
    EXPECT_FALSE(luz.has_zone_name);
    EXPECT_EQ(luz.unread_tail, std::vector<uint8_t>{0});
    EXPECT_EQ(luz_write(luz), b.data);
}

TEST(LUZ, EditsReachTheFile) {
    auto data = build_v41_luz_with_paths();
    auto luz = luz_parse(data);
    ASSERT_FALSE(luz.paths.empty());
    ASSERT_FALSE(luz.paths[0].waypoints.empty());
    luz.world_id += 1;
    luz.zone_name = "Edited Zone";
    luz.paths[0].name = "renamed";
    luz.paths[0].waypoints[0].position.x += 10.0f;
    auto out = luz_write(luz);
    EXPECT_NE(out, data);
    auto back = luz_parse(out);
    EXPECT_EQ(back.world_id, luz.world_id);
    EXPECT_EQ(back.zone_name, "Edited Zone");
    EXPECT_EQ(back.paths[0].name, "renamed");
    EXPECT_FLOAT_EQ(back.paths[0].waypoints[0].position.x, luz.paths[0].waypoints[0].position.x);
}

TEST(LUZ, WriterRefusesWhatItCannotStore) {
    // Before version 37 the scene count is one byte.
    LuzFile small;
    small.version = 36;
    small.scenes.resize(256);
    EXPECT_THROW(luz_write(small), LuzError);

    // The boundary count is one byte in every version.
    LuzFile v41 = luz_parse(build_v41_luz_with_paths());
    LuzFile many = v41;
    many.boundaries.resize(256);
    EXPECT_THROW(luz_write(many), LuzError);

    // A version 39+ transition has exactly 2 points.
    LuzFile bad_trans = v41;
    bad_trans.transitions.resize(1);
    bad_trans.transitions[0].points.resize(5);
    EXPECT_THROW(luz_write(bad_trans), LuzError);

    // More than 99 config entries on a waypoint: the client (and luz_parse) reject it.
    LuzFile big_cfg = v41;
    ASSERT_FALSE(big_cfg.paths.empty());
    LuzPath& p = big_cfg.paths[0];
    p.path_type = LuzPathType::NPC;
    p.waypoints.resize(1);
    p.waypoints[0].config.assign(100, {"k", "0:v"});
    EXPECT_THROW(luz_write(big_cfg), LuzError);

    // Paths in a version with no path section would be dropped.
    LuzFile old;
    old.version = 34;
    old.paths.resize(1);
    EXPECT_THROW(luz_write(old), LuzError);

    // A string with an 8-bit length longer than 255 bytes.
    LuzFile long_name = v41;
    long_name.raw_path.assign(256, 'x');
    EXPECT_THROW(luz_write(long_name), std::length_error);
}

TEST(LuzJson, AMisspeltPathTypeIsAnError) {
    LuzPath path;
    path.name = "p";
    path.path_type = LuzPathType::Camera;
    const nlohmann::json good = path;
    EXPECT_EQ(good.get<LuzPath>().path_type, LuzPathType::Camera);
    for (const auto& [name, value] : {std::pair{"path_type", "camera"}, std::pair{"behavior", "bounce"}}) {
        nlohmann::json j = good;
        j[name] = value;
        EXPECT_THROW(j.get<LuzPath>(), LuzError) << name;
    }
}
