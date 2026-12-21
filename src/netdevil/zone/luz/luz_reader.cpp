#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/common/ldf/ldf_reader.h"
#include "common/binary_reader/binary_reader.h"

#include <algorithm>
#include <string>

// Reads .luz files the way the 1.10.64 client does (legouniverse.exe):
//   LuzFile::ReadLUZFile            @ 010438a0
//   LuzFile::ReadScenes             @ 01043400
//   ReadZoneBoundaryLines           @ 01018490
//   ReadTransitionData              @ 0102e0f0
//   LevelPathManager::ReadPaths     @ 0108caa0
//   LevelPath::FromBuffer           @ 0108b150
// Every short read throws LuzError, and so does anything the client would reject
// (a path chunk version >= 2, >= 10000 paths or waypoints, a path version >= 19, more
// than 99 config entries on a waypoint) and any byte left over (see LuzFile::unread_tail).

namespace lu::assets {

namespace {

Vec3 read_vec3(BinaryReader& r) {
    Vec3 v;
    v.x = r.read_f32();
    v.y = r.read_f32();
    v.z = r.read_f32();
    return v;
}

Quat read_quat_wxyz(BinaryReader& r) {
    Quat q;
    q.w = r.read_f32();
    q.x = r.read_f32();
    q.y = r.read_f32();
    q.z = r.read_f32();
    return q;
}

// A waypoint config: u32 count (the client rejects more than 99), then wide key/value pairs.
LdfConfig read_waypoint_config(BinaryReader& r, const LuzPath& path) {
    size_t at = r.pos();
    LdfConfig config = ldf_parse_binary(r);
    if (config.size() > 99) {
        throw LuzError("LUZ: path '" + path.name + "' has a waypoint with " +
                       std::to_string(config.size()) + " config entries at " + std::to_string(at) +
                       "; the client rejects more than 99");
    }
    return config;
}

LuzPath parse_path(BinaryReader& r) {
    LuzPath path;
    path.path_version = r.read_u32();
    const uint32_t v = path.path_version;
    if (v >= 19) {
        throw LuzError("LUZ: path version " + std::to_string(v) + " (the client reads 0 to 18)");
    }
    path.name = r.read_wstr8_utf8();

    if (v < 3) {
        path.type_name = r.read_wstr8_utf8();
        path.path_type = path.type_name == "platform" ? LuzPathType::MovingPlatform : LuzPathType::NPC;
    } else {
        path.path_type = static_cast<LuzPathType>(r.read_u32());
    }
    path.flags    = r.read_u32();
    path.behavior = static_cast<LuzPathBehavior>(r.read_u32());

    if (v > 2 && path.path_type == LuzPathType::Property) {
        auto& p = path.property;
        p.property_path_type = r.read_u32();
        p.price              = r.read_u32();
        p.rental_time        = r.read_u32();
        p.associated_zone    = r.read_u64();
        if (v > 4) {
            p.display_name = r.read_wstr8_utf8();
            p.display_desc = r.read_wstr32_utf8();
        }
        if (v > 5) p.property_type = r.read_u32();
        if (v > 6) {
            p.clone_limit           = r.read_u32();
            p.reputation_multiplier = r.read_f32();
            p.period_type           = r.read_u32();
        }
        if (v > 7) {
            p.achievement_required = r.read_u32();
            p.zone_position        = read_vec3(r);
            p.max_build_height     = r.read_f32();
        }
    }
    if (v > 3 && path.path_type == LuzPathType::Spawner) {
        auto& s = path.spawner;
        s.spawned_lot       = r.read_u32();
        s.respawn_time      = r.read_u32();
        s.max_to_spawn      = r.read_s32();
        s.num_to_maintain   = r.read_u32();
        s.spawner_object_id = r.read_u64();
        if (v > 8) s.activate_on_load = r.read_bool();
    }
    if (v > 3 && path.path_type == LuzPathType::Camera) {
        path.camera.next_path = r.read_wstr8_utf8();
        if (v > 13) path.camera.rotate_player = r.read_bool();
    }
    if (v > 12 && path.path_type == LuzPathType::MovingPlatform) {
        if (v < 18) {
            path.platform.traveling_audio_guid = r.read_wstr8_utf8();
        } else {
            path.platform.time_based_movement = r.read_bool();
        }
    }

    uint32_t num_waypoints = r.read_u32();
    if (num_waypoints >= 10000) {
        throw LuzError("LUZ: path '" + path.name + "' has " + std::to_string(num_waypoints) +
                       " waypoints; the client rejects 10000 or more");
    }
    for (uint32_t j = 0; j < num_waypoints; ++j) {
        LuzWaypoint wp;
        wp.position = read_vec3(r);

        if (v < 3 || path.path_type == LuzPathType::MovingPlatform) {
            wp.rotation       = read_quat_wxyz(r);
            wp.lock_player    = r.read_bool();
            wp.platform_speed = r.read_f32();
            wp.platform_wait  = r.read_f32();
            if (v > 12) {
                wp.depart_audio_guid = r.read_wstr8_utf8();
                wp.arrive_audio_guid = r.read_wstr8_utf8();
            }
        }
        if (v < 3 || path.path_type == LuzPathType::NPC) {
            wp.config = read_waypoint_config(r, path);
        }
        switch (path.path_type) {
        case LuzPathType::Camera:
            wp.rotation          = read_quat_wxyz(r);
            wp.camera_time       = r.read_f32();
            wp.camera_fov        = r.read_f32();  // the client divides it by a constant below version 11
            wp.camera_tension    = r.read_f32();
            wp.camera_continuity = r.read_f32();
            wp.camera_bias       = r.read_f32();
            break;
        case LuzPathType::Racing:
            wp.rotation                 = read_quat_wxyz(r);
            wp.is_reset_node            = r.read_bool();
            wp.is_non_horizontal_camera = r.read_bool();
            wp.plane_width              = r.read_f32();
            wp.plane_height             = r.read_f32();
            wp.shortest_distance_to_end = r.read_f32();
            break;
        case LuzPathType::Rail:
            wp.rotation = read_quat_wxyz(r);
            if (v > 16) wp.rail_speed = r.read_f32();
            wp.config = read_waypoint_config(r, path);
            break;
        case LuzPathType::Spawner:
            wp.rotation = read_quat_wxyz(r);
            wp.config   = read_waypoint_config(r, path);
            break;
        default:
            break;
        }
        path.waypoints.push_back(std::move(wp));
    }
    return path;
}

LuzFile parse(std::span<const uint8_t> data) {
    BinaryReader r(data);
    LuzFile luz;

    luz.version = r.read_u32();
    const uint32_t revision = std::max<uint32_t>(luz.version, 20);  // older files read as 20

    if (revision > 35) luz.file_revision = r.read_u32();
    luz.world_id = r.read_u32();
    if (revision > 37) {
        luz.spawn_position = read_vec3(r);
        luz.spawn_rotation = read_quat_wxyz(r);  // W first
    }
    uint32_t scene_count = revision < 37 ? r.read_u8() : r.read_u32();

    for (uint32_t i = 0; i < scene_count; ++i) {
        LuzScene scene;
        if (revision < 30) {
            scene.id = r.read_u32();  // a SceneTable id; nothing else
        } else {
            scene.filename = r.read_string8();
            std::replace(scene.filename.begin(), scene.filename.end(), '\\', '/');
            scene.id = i;
            if (revision > 32) {
                scene.id   = r.read_u32();
                scene.type = r.read_u32();
                scene.name = r.read_string8();
                if (revision == 33) {
                    // 16 bytes the client skips (version 33 only).
                    scene.scene_position = read_vec3(r);
                    scene.scene_radius   = r.read_f32();
                }
                scene.color_r = r.read_u8();
                scene.color_b = r.read_u8();
                scene.color_g = r.read_u8();
            }
        }
        luz.scenes.push_back(std::move(scene));
    }

    uint8_t num_boundaries = r.read_u8();
    for (uint8_t b = 0; b < num_boundaries; ++b) {
        LuzBoundary boundary;
        boundary.normal = read_vec3(r);
        boundary.point  = read_vec3(r);
        uint32_t packed = r.read_u32();  // LWOZoneID: map id low 16 bits, instance id high 16
        boundary.dest_map_id      = static_cast<uint16_t>(packed & 0xFFFF);
        boundary.dest_instance_id = static_cast<uint16_t>(packed >> 16);
        boundary.dest_scene_id    = r.read_u32();
        boundary.spawn_location   = read_vec3(r);
        luz.boundaries.push_back(boundary);
    }

    luz.raw_path = r.read_string8();
    if (revision > 30) {
        luz.zone_name            = r.read_string8();
        luz.zone_description     = r.read_string8();
        luz.has_zone_name        = true;
        luz.has_zone_description = true;
    }

    if (revision > 31) {
        uint32_t num_trans = r.read_u32();
        uint32_t points = (revision < 34 || revision >= 39) ? 2u : 5u;
        for (uint32_t i = 0; i < num_trans; ++i) {
            LuzTransition trans;
            if (revision < 40) {
                trans.name  = r.read_string8();  // read, never used by the client
                trans.width = r.read_f32();
            }
            trans.points.resize(points);
            for (auto& pt : trans.points) {
                pt.scene_id = r.read_u32();
                pt.layer_id = r.read_u32();
                pt.position = read_vec3(r);
            }
            luz.transitions.push_back(std::move(trans));
        }
    }

    if (revision > 34) {
        uint32_t chunk_size = r.read_u32();
        BinaryReader pr(r.read_bytes(chunk_size));
        luz.path_chunk_version = pr.read_u32();
        if (luz.path_chunk_version >= 2) {
            throw LuzError("LUZ: path chunk version " + std::to_string(luz.path_chunk_version) +
                           " (the client reads 0 and 1)");
        }
        uint32_t num_paths = pr.read_u32();
        if (num_paths >= 10000) {
            throw LuzError("LUZ: " + std::to_string(num_paths) + " paths; the client rejects 10000 or more");
        }
        for (uint32_t i = 0; i < num_paths; ++i) luz.paths.push_back(parse_path(pr));
        if (pr.remaining() != 0) {
            throw LuzError("LUZ: " + std::to_string(pr.remaining()) +
                           " unread byte(s) at the end of the path chunk");
        }
    }

    if (r.remaining() != 0) {
        // Files of version 30 and older can end in one u8-length string (an editor zone
        // name, empty in the version 20 file) that the client never reads: it reads
        // zone names only after version 30.
        auto rest = r.peek_bytes(r.remaining());
        if (revision <= 30 && rest[0] == rest.size() - 1) {
            luz.unread_tail.assign(rest.begin(), rest.end());
        } else {
            throw LuzError("LUZ: " + std::to_string(r.remaining()) +
                           " unread byte(s) after the last field");
        }
    }
    return luz;
}

} // anonymous namespace

LuzFile luz_parse(std::span<const uint8_t> data) {
    try {
        return parse(data);
    } catch (const std::out_of_range& e) {
        throw LuzError(std::string("LUZ: ") + e.what());
    }
}

} // namespace lu::assets
