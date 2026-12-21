#include "netdevil/zone/luz/luz_writer.h"
#include "netdevil/common/ldf/ldf_writer.h"
#include "common/binary_writer/binary_writer.h"

#include <algorithm>
#include <string>

namespace lu::assets {

static void write_vec3(BinaryWriter& w, const Vec3& v) {
    w.write_f32(v.x);
    w.write_f32(v.y);
    w.write_f32(v.z);
}

static void write_quat_wxyz(BinaryWriter& w, const Quat& q) {
    w.write_f32(q.w);
    w.write_f32(q.x);
    w.write_f32(q.y);
    w.write_f32(q.z);
}

// Mirrors LevelPath::FromBuffer (see luz_reader.cpp / LuzPath).
static void write_waypoint_config(BinaryWriter& w, const LuzPath& path, const LdfConfig& config) {
    if (config.size() > 99) {
        throw LuzError("luz_write: path '" + path.name + "' has a waypoint with " +
                       std::to_string(config.size()) + " config entries; the client reads at most 99");
    }
    ldf_write_binary(w, config);
}

static void write_path(BinaryWriter& w, const LuzPath& path) {
    const uint32_t v = path.path_version;
    if (v >= 19) throw LuzError("luz_write: path version " + std::to_string(v) + " (the client reads 0 to 18)");
    if (path.waypoints.size() >= 10000) {
        throw LuzError("luz_write: path '" + path.name + "' has " + std::to_string(path.waypoints.size()) +
                       " waypoints; the client rejects 10000 or more");
    }
    w.write_u32(v);
    w.write_wstr8_utf8(path.name);
    if (v < 3) {
        w.write_wstr8_utf8(path.type_name);
    } else {
        w.write_u32(static_cast<uint32_t>(path.path_type));
    }
    w.write_u32(path.flags);
    w.write_u32(static_cast<uint32_t>(path.behavior));

    if (v > 2 && path.path_type == LuzPathType::Property) {
        const auto& p = path.property;
        w.write_u32(p.property_path_type);
        w.write_u32(p.price);
        w.write_u32(p.rental_time);
        w.write_u64(p.associated_zone);
        if (v > 4) {
            w.write_wstr8_utf8(p.display_name);
            w.write_wstr32_utf8(p.display_desc);
        }
        if (v > 5) w.write_u32(p.property_type);
        if (v > 6) {
            w.write_u32(p.clone_limit);
            w.write_f32(p.reputation_multiplier);
            w.write_u32(p.period_type);
        }
        if (v > 7) {
            w.write_u32(p.achievement_required);
            write_vec3(w, p.zone_position);
            w.write_f32(p.max_build_height);
        }
    }
    if (v > 3 && path.path_type == LuzPathType::Spawner) {
        const auto& s = path.spawner;
        w.write_u32(s.spawned_lot);
        w.write_u32(s.respawn_time);
        w.write_s32(s.max_to_spawn);
        w.write_u32(s.num_to_maintain);
        w.write_u64(s.spawner_object_id);
        if (v > 8) w.write_bool(s.activate_on_load);
    }
    if (v > 3 && path.path_type == LuzPathType::Camera) {
        w.write_wstr8_utf8(path.camera.next_path);
        if (v > 13) w.write_bool(path.camera.rotate_player);
    }
    if (v > 12 && path.path_type == LuzPathType::MovingPlatform) {
        if (v < 18) {
            w.write_wstr8_utf8(path.platform.traveling_audio_guid);
        } else {
            w.write_bool(path.platform.time_based_movement);
        }
    }

    w.write_u32(static_cast<uint32_t>(path.waypoints.size()));
    for (const auto& wp : path.waypoints) {
        write_vec3(w, wp.position);
        if (v < 3 || path.path_type == LuzPathType::MovingPlatform) {
            write_quat_wxyz(w, wp.rotation);
            w.write_bool(wp.lock_player);
            w.write_f32(wp.platform_speed);
            w.write_f32(wp.platform_wait);
            if (v > 12) {
                w.write_wstr8_utf8(wp.depart_audio_guid);
                w.write_wstr8_utf8(wp.arrive_audio_guid);
            }
        }
        if (v < 3 || path.path_type == LuzPathType::NPC) write_waypoint_config(w, path, wp.config);
        switch (path.path_type) {
        case LuzPathType::Camera:
            write_quat_wxyz(w, wp.rotation);
            w.write_f32(wp.camera_time);
            w.write_f32(wp.camera_fov);
            w.write_f32(wp.camera_tension);
            w.write_f32(wp.camera_continuity);
            w.write_f32(wp.camera_bias);
            break;
        case LuzPathType::Racing:
            write_quat_wxyz(w, wp.rotation);
            w.write_bool(wp.is_reset_node);
            w.write_bool(wp.is_non_horizontal_camera);
            w.write_f32(wp.plane_width);
            w.write_f32(wp.plane_height);
            w.write_f32(wp.shortest_distance_to_end);
            break;
        case LuzPathType::Rail:
            write_quat_wxyz(w, wp.rotation);
            if (v > 16) w.write_f32(wp.rail_speed);
            write_waypoint_config(w, path, wp.config);
            break;
        case LuzPathType::Spawner:
            write_quat_wxyz(w, wp.rotation);
            write_waypoint_config(w, path, wp.config);
            break;
        default:
            break;
        }
    }
}

std::vector<uint8_t> luz_write(const LuzFile& luz) {
    BinaryWriter w;

    uint32_t revision = luz.version;
    if (revision < 20) revision = 20;

    w.write_u32(luz.version);

    if (revision > 35) {
        w.write_u32(luz.file_revision);
    }

    w.write_u32(luz.world_id);

    if (revision > 37) {
        write_vec3(w, luz.spawn_position);
        write_quat_wxyz(w, luz.spawn_rotation);
    }

    if (revision < 37) {
        if (luz.scenes.size() > 0xFF) {
            throw LuzError("luz_write: " + std::to_string(luz.scenes.size()) +
                           " scenes; before version 37 the count is one byte");
        }
        w.write_u8(static_cast<uint8_t>(luz.scenes.size()));
    } else {
        w.write_u32(static_cast<uint32_t>(luz.scenes.size()));
    }

    for (size_t i = 0; i < luz.scenes.size(); ++i) {
        const auto& scene = luz.scenes[i];
        if (revision < 30) {
            w.write_u32(scene.id);  // a SceneTable id only
            continue;
        }
        std::string fn = scene.filename;
        std::replace(fn.begin(), fn.end(), '/', '\\');
        w.write_string8(fn);

        if (revision > 32) {
            w.write_u32(scene.id);
            w.write_u32(scene.type);
            w.write_string8(scene.name);

            if (revision == 33) {
                w.write_f32(scene.scene_position.x);
                w.write_f32(scene.scene_position.y);
                w.write_f32(scene.scene_position.z);
                w.write_f32(scene.scene_radius);
            }

            w.write_u8(scene.color_r);
            w.write_u8(scene.color_b);
            w.write_u8(scene.color_g);
        }
    }
    if (luz.boundaries.size() > 0xFF) {
        throw LuzError("luz_write: " + std::to_string(luz.boundaries.size()) +
                       " boundaries; the count is one byte");
    }
    w.write_u8(static_cast<uint8_t>(luz.boundaries.size()));
    for (auto& b : luz.boundaries) {
        write_vec3(w, b.normal);
        write_vec3(w, b.point);
        uint32_t packed = static_cast<uint32_t>(b.dest_map_id) |
                          (static_cast<uint32_t>(b.dest_instance_id) << 16);
        w.write_u32(packed);
        w.write_u32(b.dest_scene_id);
        write_vec3(w, b.spawn_location);
    }

    w.write_string8(luz.raw_path);
    if (revision > 30) {
        w.write_string8(luz.zone_name);
        w.write_string8(luz.zone_description);
    }

    // Sections the version has no room for: refuse rather than drop them.
    if (revision < 32 && !luz.transitions.empty()) {
        throw LuzError("luz_write: version " + std::to_string(luz.version) + " has no transition section");
    }
    if (revision < 35 && !luz.paths.empty()) {
        throw LuzError("luz_write: version " + std::to_string(luz.version) + " has no path section");
    }

    if (revision >= 32) {
        const size_t points = (revision < 34 || revision >= 39) ? 2 : 5;
        w.write_u32(static_cast<uint32_t>(luz.transitions.size()));
        for (auto& trans : luz.transitions) {
            if (trans.points.size() != points) {
                throw LuzError("luz_write: a transition has " + std::to_string(trans.points.size()) +
                               " points; version " + std::to_string(luz.version) + " stores " +
                               std::to_string(points));
            }
            if (revision < 40) {
                w.write_string8(trans.name);
                w.write_f32(trans.width);
            }
            for (auto& pt : trans.points) {
                w.write_u32(pt.scene_id);
                w.write_u32(pt.layer_id);
                write_vec3(w, pt.position);
            }
        }
    }

    if (revision >= 35) {
        size_t chunk_size_pos = w.pos();
        w.write_u32(0);

        if (luz.path_chunk_version >= 2) {
            throw LuzError("luz_write: path chunk version " + std::to_string(luz.path_chunk_version) +
                           " (the client reads 0 and 1)");
        }
        if (luz.paths.size() >= 10000) {
            throw LuzError("luz_write: " + std::to_string(luz.paths.size()) +
                           " paths; the client rejects 10000 or more");
        }
        size_t chunk_start = w.pos();
        w.write_u32(luz.path_chunk_version);
        w.write_u32(static_cast<uint32_t>(luz.paths.size()));

        for (auto& path : luz.paths) write_path(w, path);

        uint32_t chunk_size = static_cast<uint32_t>(w.pos() - chunk_start);
        w.patch_u32(chunk_size_pos, chunk_size);
    }

    w.write_bytes(luz.unread_tail.data(), luz.unread_tail.size());
    return w.data();
}

} // namespace lu::assets
