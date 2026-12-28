#pragma once

// Internal: the attributes of the structs of version 5.2 and later, once for the reader and the
// writer. `v(name, field)` is called for every attribute, in the order the files have them.

#include "lego/lxfml/lxfml_types.h"

namespace lu::assets::lxfml_detail {

template <class V, class T> void view_fields(V& v, T& x) {
    v("cameraFocusPoint", x.focus_point);
    v("cameraDistance", x.distance);
    v("visibleFitting", x.visible_fitting);
    v("subBuildFitting", x.sub_build_fitting);
    v("inBricksFitting", x.in_bricks_fitting);
    v("rangeFitting", x.range_fitting);
    v("preferredFitting", x.preferred_fitting);
    v("originRef", x.origin);
    v("pivot", x.pivot);
    v("rotation", x.rotation);
    v("cameraScaleFactor", x.scale_factor);
    v("position", x.position);
    v("explosionArrowColor", x.explosion_arrow_color);
    v("explosionArrowStyle", x.explosion_arrow_style);
    v("functionArrowColor", x.function_arrow_color);
}

// Instruction, step, sub-build and extra view: refID, cameraType, uuid, name, view.
template <class V, class T> void head_fields(V& v, T& x) {
    if constexpr (requires { x.ref_id; }) v("refID", x.ref_id);
    v("cameraType", x.view.camera_type);
    v("uuid", x.uuid);
    v("name", x.name);
    view_fields(v, x.view);
}

template <class V, class T> void steps_fields(V& v, T& x) {
    v("name", x.steps_name);
    v("cameraType", x.steps_view.camera_type);
    view_fields(v, x.steps_view);
}

template <class V, class T> void explode_fields(V& v, T& x) {
    v("refID", x.ref_id);
    v("uuid", x.uuid);
    v("name", x.name);
    v("explodeRef", x.explode_ref);
    v("position", x.position);
    v("rotation", x.rotation);
    v("explosionPosition", x.explosion_position);
    v("explosionRotation", x.explosion_rotation);
}

template <class V, class T> void arrow_fields(V& v, T& x) {
    v("boneRef", x.bone);
    v("position", x.position);
    v("headTangent", x.head_tangent);
    v("tailTangent", x.tail_tangent);
    v("headOffset", x.head_offset);
    v("tailOffset", x.tail_offset);
}

template <class V, class T> void step_brick_fields(V& v, T& x) {
    v("name", x.name);
    v("brickRef", x.brick);
}

template <class V, class T> void bag_fields(V& v, T& x) {
    v("uuid", x.uuid);
    v("name", x.name);
}

template <class V, class T> void sticker_fields(V& v, T& x) {
    v("stuckToPartRef", x.stuck_to_part);
    v("anchor", x.anchor);
}

} // namespace lu::assets::lxfml_detail
