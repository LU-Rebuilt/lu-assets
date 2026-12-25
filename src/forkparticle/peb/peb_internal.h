#pragma once

// The records of a .peb that are only fixed fields in a row, once for reading and writing:
// `io` takes each field in the order it is stored.

#include "forkparticle/peb/peb_types.h"

namespace lu::assets::peb_detail {

inline constexpr size_t kSettingsSize = 0x1f9;
inline constexpr size_t kSettingsSize114 = 0x279;
inline constexpr size_t kSettingsCommon = 0x1f5;   // the part both versions share
inline constexpr size_t kUsedSlotRest = 72;        // a used force slot after its first name
inline constexpr size_t kSceneObjectSize = 108;
inline constexpr size_t kLightSize = 149;

template <class IO, class S>
void settings_fields(IO& io, S& s) {
    io(s.life, s.velocity, s.initial_scale, s.inter_scale, s.final_scale, s.scale_ratio, s.gravity, s.drag,
       s.spin, s.plane_width, s.plane_height, s.plane_depth, s.rate, s.cone_radius, s.texture_raw,
       s.initial_alpha, s.inter_alpha1, s.inter_alpha2, s.final_alpha, s.color_ratio1, s.color_ratio2,
       s.max_particles, s.scale_x, s.scale_y, s.scale_z, s.rotation_x, s.rotation_y, s.rotation_z,
       s.hidden, s.rotation, s.path_radius, s.path_velocity);
}

template <class IO, class S>
void slot_fields(IO& io, S& s) {  // of a used slot, after its name
    io(s.renamed_raw, s.strength, s.strength_range, s.radius, s.radius_range, s.kind, s.position);
}

template <class IO, class C>
void camera_fields(IO& io, C& c) {
    io(c.position, c.target, c.up, c.unused30, c.view_origin, c.view_size, c.unused50, c.field_of_view, c.aspect);
}

template <class IO, class O>
void object_fields(IO& io, O& o) {
    io(o.type_raw, o.name_raw, o.transform, o.number);
}

template <class IO, class L>
void light_fields(IO& io, L& l) {
    io(l.kind, l.radius, l.ambient, l.color, l.specular, l.emissive, l.hidden, l.rotation, l.transform);
}

template <class IO, class S>
void scene_tail_fields(IO& io, S& s) {  // after the lights
    auto& c = s.canvas;
    io(c.enabled, c.width, c.height, c.axis, c.corners);
    auto& o = s.output;
    io(o.constant, o.size_preset, o.video_codec, o.format, o.compress, o.frame_range, o.custom_size, o.file_type,
       o.filter, o.save_video, o.save_frames, o.motion_blur, o.rendering, o.mask_geometry, o.stage_size,
       o.scale_to_stage, o.brightness, o.contrast, o.last_size, o.stage_scale, o.follow_track, o.start_frame,
       o.end_frame, o.frames_per_second, o.width, o.height, o.grayscale_alpha);
    io(s.background_raw, s.timeline_frames, s.timeline_fps, s.has_director);
}

} // namespace lu::assets::peb_detail
