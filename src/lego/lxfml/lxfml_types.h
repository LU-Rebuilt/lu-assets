#pragma once

#include "netdevil/zone/luz/luz_types.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// References:
//   - lu-toolbox (github.com/Squareville/lu-toolbox) — LXFML import pipeline and transform conventions
//   - NexusDashboard (github.com/DarkflameUniverse/NexusDashboard) — LXFML parsing reference

// LXFML (LEGO XML Format Markup Language) brick model parser.
// Brick models (see README.md for corpus counts).
// Read from the lossless XML tree in common/xml.
//
// Top-level structure:
//   <LXFML versionMajor="4|5" versionMinor="..." name="...">
//     <Meta>
//       <Application name="..." versionMajor="..." versionMinor="..."/>
//       <Brand name="..."/>
//       <BrickSet version="..."/>
//     </Meta>
//     <Cameras>
//       <!-- Format A (v4 LDD): angle-axis + target -->
//       <Camera refID="..." fieldOfView="..." distance="..." angle="..."
//               ax="..." ay="..." az="..." tx="..." ty="..." tz="..."/>
//       <!-- Format B (v5 LDDExt/LU): 4x3 matrix, same layout as Bone -->
//       <Camera refID="..." fieldOfView="..." distance="..."
//               transformation="r00,...,r22,tx,ty,tz"/>
//     </Cameras>
//     <!-- v5 LU: Bricks/Part/Bone hierarchy -->
//     <Bricks cameraRef="...">
//       <Brick refID="..." designID="...">
//         <Part refID="..." designID="..." materials="..." decoration="...">
//           <Bone refID="..." transformation="12 floats"/>
//         </Part>
//       </Brick>
//     </Bricks>
//     <!-- v4 LDD: Scene placement hierarchy -->
//     <Scene cameraRefID="...">
//       <Model name="...">
//         <Group refID="..." [name] angle ax ay az tx ty tz>
//           <Part refID="..." [name] designID materialID angle ax ay az tx ty tz/>
//           <Joint type="hinge">
//             <GroupRef groupRef="..." ax ay az zx zy zz tx ty tz/>
//           </Joint>
//         </Group>
//       </Model>
//     </Scene>
//     <!-- RigidSystems: articulated rigid body groups with physics joints -->
//     <RigidSystems>
//       <RigidSystem>
//         <Rigid refID="..." transformation="12 floats" boneRefs="0,1,..."/>
//         <Joint type="hinge">
//           <RigidRef rigidRef="..." a="x,y,z" z="x,y,z" t="x,y,z"/>
//         </Joint>
//       </RigidSystem>
//     </RigidSystems>
//     <!-- GroupSystems: usually empty; 151 files have groups -->
//     <GroupSystems><GroupSystem/></GroupSystems>
//     <!-- BuildingInstructions: usually empty; 2 files have steps -->
//     <BuildingInstructions/>
//   </LXFML>

struct LxfmlError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ── What has no field ─────────────────────────────────────────────────────────
//
// Versions 5.2 to 9.1 have about a hundred kinds of elements. The model has fields for what a
// brick model and its building instruction consist of; the rest is kept as it stands, so that
// nothing gets lost:
//   - LxfmlNode holds a whole element without interpreting it.
//   - LxfmlSource, in most structs below, holds how an element was written: every attribute with
//     its original spelling, the order of the children, and the children without a field.
// lxfml_write uses the original spelling of an attribute as long as the field still has that
// value, and the field's value once it was changed. A struct made by hand leaves `source` empty.
// Up to version 5.0 `source` is filled for one thing only: the color some programs write to a Part.

struct LxfmlNode {
    // The element name, or "#comment" / "#text" for a comment or stray text, which is in `text`.
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;  // in file order
    std::string text;           // text of an element without child elements
    bool self_closed = true;    // "<A/>" rather than "<A></A>", when there is nothing inside
    std::vector<LxfmlNode> children;

    const std::string* attr(std::string_view attr_name) const {
        for (const auto& [k, v] : attrs)
            if (k == attr_name) return &v;
        return nullptr;
    }

    bool operator==(const LxfmlNode&) const = default;
};

struct LxfmlSource {
    struct Attr {
        std::string name;
        std::string value;
        bool has_field = false;  // a field of the struct holds it as well

        bool operator==(const Attr&) const = default;
    };
    std::vector<Attr> attrs;
    // The children as runs of equal names; "*" stands for the next of `other`.
    std::vector<std::pair<std::string, uint32_t>> order;
    std::vector<LxfmlNode> other;
    bool self_closed = true;

    // An attribute that has no field.
    const std::string* attr(std::string_view attr_name) const {
        for (const auto& a : attrs)
            if (a.name == attr_name) return &a.value;
        return nullptr;
    }

    bool operator==(const LxfmlSource&) const = default;
};

// A behavior of version 5.0: a name with keys and values. The game reads them below <LXFML> in a
// <Behaviors> element, and in Brick, Part, Bone and Group as direct children. It keeps and saves
// them; nothing acts on them.
struct LxfmlBehavior {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;  // Key, Value

    bool operator==(const LxfmlBehavior&) const = default;
};

// ── Meta ──────────────────────────────────────────────────────────────────────

struct LxfmlApplication {
    std::string name;
    int32_t version_major = 0;
    int32_t version_minor = 0;
    // Some 6.x to 9.x files have "2.2.3" as version_major: 0 here, the text in `source`.
    LxfmlSource source;

    bool operator==(const LxfmlApplication&) const = default;
};

// Any other <Meta> child. LDD's own part database (its Assemblies/*.lxfml) writes
// <Author name>, one <Annotation key="value"/> per catalog field (platformid,
// maingroupname, designname, ...), <DefaultCamera lat lon> and <PartMap ...>.
struct LxfmlMetaItem {
    size_t position = 0;  // index among the <Meta> children
    std::string element;
    std::vector<std::pair<std::string, std::string>> attrs;  // in file order
    std::string text;     // 2.0: <Description lang="en">text</Description>

    bool operator==(const LxfmlMetaItem&) const = default;
};

struct LxfmlMeta {
    LxfmlApplication application;
    std::string brand;              // <Brand name="..."/>
    std::string brick_set_version;  // <BrickSet version="..."/>
    std::vector<LxfmlMetaItem> other;
    LxfmlSource source;  // after 5.0: the order
    LxfmlSource brand_source, brick_set_source;

    bool operator==(const LxfmlMeta&) const = default;
};

// ── Cameras ───────────────────────────────────────────────────────────────────

struct LxfmlCamera {
    int32_t ref_id = 0;
    std::string name;           // optional attribute
    float field_of_view = 80.0f;
    // orthographic="true|false", after fieldOfView (seen in LDD 3.1 files).
    bool has_orthographic = false;
    bool orthographic = false;
    bool has_distance = true;  // early files and other programs leave it out
    float distance = 0.0f;

    // Format B (v5): 4x3 matrix [r00,r01,r02, r10,r11,r12, r20,r21,r22, tx,ty,tz]
    // Same layout as LxfmlBone::transform. Present when transformation="" attr exists.
    bool has_transformation = false;
    float transformation[12] = {1,0,0, 0,1,0, 0,0,1, 0,0,0};

    // Format A (v4): separate angle-axis rotation + look-at target.
    // angle = rotation angle (degrees), ax/ay/az = rotation axis (normalized),
    // tx/ty/tz = camera target (look-at) position.
    float angle = 0.0f;
    float ax = 0.0f, ay = 1.0f, az = 0.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    LxfmlSource source;

    bool operator==(const LxfmlCamera&) const = default;
};

// ── Bricks (main LU placement format) ────────────────────────────────────────

struct LxfmlBone {
    int32_t ref_id = 0;
    // Most Bone elements use a 4x3 transformation matrix (12 comma-separated floats:
    // [r00,r01,r02, r10,r11,r12, r20,r21,r22, tx,ty,tz]), but a real minority
    // (7,421/349,850 in the client corpus) instead use separate angle-axis + translation
    // attributes, matching Camera's two formats. Exactly one of the two is present.
    bool has_transformation = true;
    float transform[12] = {1,0,0, 0,1,0, 0,0,1, 0,0,0};
    float angle = 0.0f;
    float ax = 0.0f, ay = 1.0f, az = 0.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;

    std::string uuid;                      // from 8.0 on, in place of ref_id
    std::vector<LxfmlBehavior> behaviors;  // 5.0
    std::vector<LxfmlNode> properties;     // 5.4 on: the children of <Behaviors>
    LxfmlSource source;

    bool operator==(const LxfmlBone&) const = default;
};

// Where a sticker is stuck (5.10 on). The part it is on: a refID, from 8.0 on a uuid.
struct LxfmlSticker {
    std::string stuck_to_part;
    std::optional<std::array<double, 2>> anchor;
    LxfmlSource source;

    bool operator==(const LxfmlSticker&) const = default;
};

struct LxfmlPart {
    int32_t ref_id = 0;
    int32_t design_id = 0;
    std::string materials;       // comma-separated material IDs, e.g. "21" or "26,1"
    std::string decoration;      // optional: comma-separated decoration IDs
    std::vector<LxfmlBone> bones;

    // 5.4 on. materials has a second number per surface there: "26:0,1:0".
    std::string design_revision;   // the B of designID="3024;B"
    std::string uuid;              // from 8.0 on, in place of ref_id
    std::string part_type;         // "rigid", "flex" or "sticker"
    std::string sticker_sheet_id;  // number and revision: "1041211;E"
    std::string variant_id;
    std::vector<LxfmlSticker> stickers;
    std::vector<LxfmlBehavior> behaviors;  // 5.0
    std::vector<LxfmlNode> properties;     // 5.4 on: the children of <Behaviors>
    LxfmlSource source;

    bool operator==(const LxfmlPart&) const = default;
};

struct LxfmlBrick {
    int32_t ref_id = 0;
    int32_t design_id = 0;
    bool has_item_nos = false;
    std::string item_nos;
    std::vector<LxfmlPart> parts;

    std::string design_revision;      // 5.4 on, as in LxfmlPart
    std::string uuid;                 // 5.4 on; from 8.0 on in place of ref_id
    std::string decoration_brief_id;  // number and revision of the decoration
    std::vector<LxfmlBehavior> behaviors;  // 5.0
    std::vector<LxfmlNode> properties;     // 5.4 on: the children of <Behaviors>
    LxfmlSource source;

    bool operator==(const LxfmlBrick&) const = default;
};

// ── RigidSystems (physics articulation) ───────────────────────────────────────

// Reference to a Rigid element within a Joint constraint. Most use the compact
// a/z/t vec3 form; a real minority (1,274/61,338 in the client corpus) instead use the
// same 9-scalar ax/ay/az/zx/zy/zz/tx/ty/tz form as GroupRef. Exactly one is present.
struct LxfmlRigidRef {
    int32_t rigid_ref = 0;
    bool has_vec3_form = true;
    float a[3] = {};    // constraint primary axis (vec3 form)
    float z[3] = {};    // constraint z-axis (vec3 form)
    float t[3] = {};    // anchor position (vec3 form)
    float ax = 0.0f, ay = 0.0f, az = 0.0f;  // constraint axis (scalar form)
    float zx = 0.0f, zy = 0.0f, zz = 1.0f;  // constraint z-axis (scalar form)
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;  // anchor position (scalar form)
    std::string rigid_uuid;       // from 8.0 on, in place of rigid_ref
    std::optional<int32_t> side;  // 5.4 on: 0 or 1
    LxfmlSource source;

    bool operator==(const LxfmlRigidRef&) const = default;
};

// Reference to a Scene Group within a Joint constraint.
struct LxfmlGroupRef {
    int32_t group_ref = 0;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;  // constraint axis
    float zx = 0.0f, zy = 0.0f, zz = 1.0f;  // constraint z-axis
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;  // anchor position

    bool operator==(const LxfmlGroupRef&) const = default;
};

// Physics joint between two rigid bodies or scene groups.
// type is "hinge" or "ball", the two the client's ReadJoint (0x00966de0) accepts
// (corpus: 30,686 hinge, 409 ball). From 5.4 on there are also cylindrical, prismatic, free and
// prismaticAPerpendicularHinge.
struct LxfmlJoint {
    std::string type;
    std::vector<LxfmlRigidRef> rigid_refs;   // present in RigidSystem joints
    std::vector<LxfmlGroupRef> group_refs;   // present in Scene/GroupSystem joints
    LxfmlSource source;                      // 5.4 on: <PhysicsAttribute>, the gears

    bool operator==(const LxfmlJoint&) const = default;
};

// A rigid body consisting of one or more bones sharing a transformation.
// boneRefs lists the refID values of Bone elements that make up this rigid. Most use
// a transformation matrix; a real minority (1,062/29,311 in the client corpus) instead
// use angle-axis + translation, matching Bone's two formats.
struct LxfmlRigid {
    int32_t ref_id = 0;
    bool has_transformation = true;
    float transformation[12] = {1,0,0, 0,1,0, 0,0,1, 0,0,0};
    float angle = 0.0f;
    float ax = 0.0f, ay = 1.0f, az = 0.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    std::vector<int32_t> bone_refs;  // parsed from "0,1,2" boneRefs attribute
    std::string uuid;                     // from 8.0 on, in place of ref_id
    std::vector<std::string> bone_uuids;  // from 8.0 on, in place of bone_refs
    LxfmlSource source;

    bool operator==(const LxfmlRigid&) const = default;
};

// One articulated rigid body system — a set of rigids connected by joints.
struct LxfmlRigidSystem {
    std::vector<LxfmlRigid> rigids;
    std::vector<LxfmlJoint> joints;
    LxfmlSource source;

    bool operator==(const LxfmlRigidSystem&) const = default;
};

// ── GroupSystems (real data, contrary to the old "always empty" assumption) ─────
//
// A logical grouping of parts by reference, with its own transform/pivot — distinct
// from both LxfmlSceneGroup (v4) and LxfmlV2Group (v2); this is the <Group> element
// found inside <GroupSystems><GroupSystem>. Recursively nestable (a Group's children
// can themselves be Group elements — real files exercise this). Present with real
// data in 151/3744 corpus files; every other file has either no GroupSystems
// element or exactly one empty <GroupSystem> child (see LxfmlFile::group_system_count).
struct LxfmlGroupSystemGroup {
    float transformation[12] = {1,0,0, 0,1,0, 0,0,1, 0,0,0};
    float pivot[3] = {0,0,0};
    std::vector<int32_t> part_refs;   // parsed from "18,22,0,..." partRefs attribute
    std::vector<LxfmlGroupSystemGroup> children; // nested Group elements
    std::vector<LxfmlBehavior> behaviors;

    bool operator==(const LxfmlGroupSystemGroup&) const = default;
};

// ── Models (v2 LDD-native placement format, 6/3744 corpus files) ───────
//
// A wholly distinct sub-format from v4 Scene / v5 Bricks: uses rotation-pivot
// attributes (rotPivW/X/Y/Z, a quaternion) instead of angle-axis or a matrix, has
// per-brick assembly grouping and per-part SubBrick material overrides, and formats
// every float as fixed 8-decimal-place ("%.8f"-style) rather than the 17-significant-
// digit scheme v4/v5 use. Real files show attributes emitted in strict alphabetical
// order (confirmed against all 6 real samples, including optional attrs like
// assemblyID/assemblyRefID slotting into their alphabetical position) — so the writer
// doesn't need a hardcoded per-element attribute order for this format, just "sort
// present attributes alphabetically."

struct LxfmlSubBrick {
    int32_t material_id = 0;
    int32_t surface_id = 0;

    bool operator==(const LxfmlSubBrick&) const = default;
};

// Note: all float fields on LxfmlV2Brick/LxfmlV2Group/LxfmlV2Model below are DOUBLE
// precision, unlike every other LXFML struct (which uses float32 matching the file
// format's 17-significant-digit round-trip scheme). Verified against real v2 files:
// values like "rotPivX=\"-6.40000001\"" only round-trip exactly as a double — the
// nearest float32 is a genuinely different value ("-6.400000095367431640625" exactly,
// vs the file's exact "-6.40000001000000029..."), so v2's fixed-8-decimal-place format
// must be authored from double-precision floats, not float32 like v4/v5.
struct LxfmlV2Brick {
    double angle = 0.0;
    double ax = 0.0, ay = 0.0, az = 0.0;
    bool has_assembly = false;
    int32_t assembly_id = 0;
    int32_t assembly_ref_id = 0;
    int32_t brick_id = 0;
    std::string brick_name;
    int32_t brick_ref_id = 0;
    bool has_material_id = true; // rare real files omit this attribute entirely
    int32_t material_id = 0;
    int32_t object_unique_id = 0;
    double rot_piv_w = 1.0, rot_piv_x = 0.0, rot_piv_y = 0.0, rot_piv_z = 0.0;
    double x = 0.0, y = 0.0, z = 0.0;
    std::vector<LxfmlSubBrick> sub_bricks;

    bool operator==(const LxfmlV2Brick&) const = default;
};

// Records the interleaving of Brick/Group children within a v2 Group or Model — real
// files freely mix "some Bricks, then a Group, then more Bricks" siblings in a single
// parent, so a plain "all bricks then all groups" split (like every other LXFML variant
// uses) loses real ordering information needed for byte-perfect write-back.
struct LxfmlV2ChildRef {
    enum class Kind { Brick, Group } kind;
    size_t index; // index into the parent's bricks or groups vector

    bool operator==(const LxfmlV2ChildRef&) const = default;
};

struct LxfmlV2Group {
    double angle = 0.0;
    double ax = 0.0, ay = 0.0, az = 0.0;
    bool has_assembly = false;
    int32_t assembly_id = 0;
    int32_t group_id = 0;
    std::string group_name;
    int32_t group_ref_id = 0;
    int32_t object_unique_id = 0;
    double rot_piv_w = 1.0, rot_piv_x = 0.0, rot_piv_y = 0.0, rot_piv_z = 0.0;
    double x = 0.0, y = 0.0, z = 0.0;
    std::vector<LxfmlV2Brick> bricks;
    std::vector<LxfmlV2Group> groups; // Groups can nest inside Groups
    std::vector<LxfmlV2ChildRef> child_order; // real document order of the above two

    bool operator==(const LxfmlV2Group&) const = default;
};

struct LxfmlV2Model {
    double angle = 0.0;
    double ax = 0.0, ay = 0.0, az = 0.0;
    std::string model_name;
    double rot_piv_w = 1.0, rot_piv_x = 0.0, rot_piv_y = 0.0, rot_piv_z = 0.0;
    double x = 0.0, y = 0.0, z = 0.0;
    std::vector<LxfmlV2Group> groups;
    // A real minority of v2 files (1/6 in the client corpus) has Brick elements as
    // DIRECT children of Model, with no intermediate Group wrapper at all.
    std::vector<LxfmlV2Brick> bricks;
    std::vector<LxfmlV2ChildRef> child_order; // real document order of the above two

    bool operator==(const LxfmlV2Model&) const = default;
};

// ── Scene (v4 LDD placement format) ──────────────────────────────────────────

// Per-surface material override on a Scene Part. Real but rare (24 occurrences
// across the client corpus).
struct LxfmlSubMaterial {
    int32_t surface_id = 0;
    int32_t material_id = 0;

    bool operator==(const LxfmlSubMaterial&) const = default;
};

// Per-surface decoration override on a Scene Part. Real but rare (9 occurrences
// across the client corpus).
struct LxfmlDecoration {
    int32_t surface_id = 0;
    int32_t decoration_id = 0;

    bool operator==(const LxfmlDecoration&) const = default;
};

// A brick placed in the Scene hierarchy. Uses angle-axis + translation,
// not a Bone transformation matrix.
struct LxfmlScenePart {
    int32_t ref_id = 0;
    std::string name;         // optional
    int32_t design_id = 0;
    int32_t material_id = 0;
    std::string item_nos;     // optional stock number string
    bool has_assembly = false;  // real but uncommon: assembly grouping, same idea as
    int32_t assembly_id = 0;    // v2's Brick assemblyID/assemblyRefID (not observed to
    int32_t assembly_ref_id = 0; // co-occur with item_nos in the real corpus)
    float angle = 0.0f;       // rotation angle (degrees)
    float ax = 0.0f, ay = 1.0f, az = 0.0f;  // rotation axis
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;  // translation
    std::vector<LxfmlSubMaterial> sub_materials;
    std::vector<LxfmlDecoration> decorations;

    // When there are no sub_materials/decorations, real files write this element as
    // either self-closed (89.3% of childless instances) or open-tag/close-tag-on-next-
    // line with no real content (10.7%) — a genuine per-instance choice, not something
    // derivable from the part's other fields. Ignored when sub_materials/decorations
    // is non-empty (always open in that case).
    bool empty_self_closed = true;

    bool operator==(const LxfmlScenePart&) const = default;
};

// A logical group of parts in the Scene with a shared transform.
struct LxfmlSceneGroup {
    int32_t ref_id = 0;
    std::string name;
    float angle = 0.0f;
    float ax = 0.0f, ay = 1.0f, az = 0.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    std::vector<LxfmlScenePart> parts;
    std::vector<LxfmlJoint> joints;

    // Same per-instance self-closed-vs-open-empty choice as LxfmlScenePart::
    // empty_self_closed — applies when parts and joints are both empty.
    bool empty_self_closed = true;

    bool operator==(const LxfmlSceneGroup&) const = default;
};

struct LxfmlSceneModel {
    std::string name;
    std::vector<LxfmlSceneGroup> groups;
    std::vector<LxfmlJoint> joints; // Joint elements at the Model level (sibling of
                                     // Group, not nested inside one) — real files use
                                     // both placements.

    bool operator==(const LxfmlSceneModel&) const = default;
};

struct LxfmlScene {
    bool has_camera_ref_id = true; // real files omit this attribute 773/1,702 of the time
    int32_t camera_ref_id = -1;
    std::vector<LxfmlSceneModel> models;

    bool operator==(const LxfmlScene&) const = default;
};

// ── BuildingInstructions content (real but very rare: 2 corpus files) ──
//
// A nested build sequence, spelled differently by version:
//   v4: <Step name=... [cameraRefID=...]><PartRef partRefID=.../> ... nested <Step> ...
//   v5: <BuildingInstruction name=...><Camera cameraRef=.../>
//         <Step name=...><Camera cameraRef=.../><PartRef partRef=.../> ... nested <Step> ...
// (client: v5 partRef 0x967403, cameraRef 0x967608). The writer goes by the file's format.

struct LxfmlPartRef {
    int32_t part_ref_id = 0;
    std::string exploded;  // the game reads it in version 5; no known file has it

    bool operator==(const LxfmlPartRef&) const = default;
};

// v5: a <Camera cameraRef> among the steps of an instruction or step.
struct LxfmlStepCamera {
    int32_t camera_ref = 0;
    int32_t before_step = 0;  // stands before this one of the parent's `steps`

    bool operator==(const LxfmlStepCamera&) const = default;
};

struct LxfmlStep {
    std::string name;
    bool has_camera_ref_id = false;        // v4
    int32_t camera_ref_id = 0;
    std::vector<LxfmlStepCamera> cameras;  // v5
    std::vector<LxfmlPartRef> part_refs;
    std::vector<LxfmlStep> steps; // nested sub-steps
    std::string exploded;  // as in LxfmlPartRef

    bool operator==(const LxfmlStep&) const = default;
};

struct LxfmlBuildingInstruction {
    std::string name;                      // v5
    std::vector<LxfmlStepCamera> cameras;  // v5
    std::vector<LxfmlStep> steps;
    bool has_camera_ref_id = false;        // 2.0
    int32_t camera_ref_id = 0;

    bool operator==(const LxfmlBuildingInstruction&) const = default;
};

// ── Building instructions from 5.2 on ─────────────────────────────────────────
//
// <BuildingInstruction> / <Steps> / <Step>, with sub-builds that hold steps again. Up to 7.0 there
// is one below the root, from 8.0 on they are in <BuildingInstructions>.
//
// References and ids are text here: a refID ("12") up to 7.0, a uuid from 8.0 on (stickers,
// bricks and origins; steps have both from 5.9 to 7.0). Angles and boxes are as in the file;
// the schemas describe them.

// How a step, sub-build or picture is looked at. Every attribute can be missing.
struct LxfmlView {
    std::string camera_type;  // "standard", "standardReverse", "minifigureStandard", ...
    std::optional<std::array<double, 3>> focus_point;
    std::optional<double> distance;
    std::optional<double> scale_factor;
    // Boxes: two opposite corners.
    std::optional<std::array<double, 6>> visible_fitting, sub_build_fitting, in_bricks_fitting, range_fitting;
    std::string preferred_fitting;  // "visible", "subBuild" or "inBrick"
    std::string origin;             // a bone, or "none"
    std::optional<std::array<double, 3>> pivot, rotation, position;
    std::string explosion_arrow_color, explosion_arrow_style, function_arrow_color;

    bool operator==(const LxfmlView&) const = default;
};

// <In>: a brick that the step adds.
struct LxfmlStepBrick {
    std::string name;  // design number and catalog name
    std::string brick;
    LxfmlSource source;

    bool operator==(const LxfmlStepBrick&) const = default;
};

struct LxfmlExplodeArrow {
    std::string bone;
    std::optional<std::array<double, 3>> position, head_tangent, tail_tangent;
    std::optional<double> head_offset, tail_offset;
    LxfmlSource source;

    bool operator==(const LxfmlExplodeArrow&) const = default;
};

// <Explode>: parts that are drawn away from their place. From 8.0 on one inside another can be a
// mere reference: `explode_ref`.
struct LxfmlExplode {
    std::string ref_id, uuid, name, explode_ref;
    std::optional<std::array<double, 3>> position, explosion_position;
    std::optional<std::array<double, 4>> rotation, explosion_rotation;  // x, y, z, w
    std::vector<std::string> parts;  // one <Parts partRefs="1,2"/>, from 8.0 on <Part partRef/> each
    std::vector<LxfmlExplodeArrow> arrows;
    std::vector<LxfmlExplode> explodes;
    LxfmlSource source;

    bool operator==(const LxfmlExplode&) const = default;
};

// A picture besides that of the step. `kind` is the element: "ExtraView", "StartImageView",
// "EndOnHighView" or "RealSizeView". Its <Added>, <Removed>, <Ghosted> and <FunctionArrows> are in
// source.other.
struct LxfmlExtraView {
    std::string kind = "ExtraView";
    std::string uuid, name;
    LxfmlView view;
    std::vector<LxfmlExplode> explodes;
    LxfmlSource source;

    bool operator==(const LxfmlExtraView&) const = default;
};

// <CameraFittingRange range="first,last">: steps that share one view, counted from 0.
struct LxfmlFittingRange {
    int32_t first = 0, last = 0;

    bool operator==(const LxfmlFittingRange&) const = default;
};

struct LxfmlSubBuild;

struct LxfmlBuildStep {
    std::string ref_id, uuid, name;
    LxfmlView view;
    std::vector<LxfmlStepBrick> bricks;
    std::vector<LxfmlSubBuild> sub_builds;
    std::vector<LxfmlExplode> explodes;
    std::vector<LxfmlExtraView> views;
    std::vector<LxfmlNode> properties;  // the children of <Behaviors>
    LxfmlSource source;                 // among others <MultiBuild>, <FunctionArrows>, 5.2: <Animate>

    bool operator==(const LxfmlBuildStep&) const;
};

struct LxfmlSubBuild {
    std::string ref_id, uuid, name;
    LxfmlView view;
    std::vector<LxfmlBuildStep> steps;
    std::vector<LxfmlFittingRange> fitting_ranges;
    std::vector<LxfmlExtraView> views;
    std::vector<LxfmlNode> properties;
    LxfmlSource source;

    bool operator==(const LxfmlSubBuild&) const = default;
};

inline bool LxfmlBuildStep::operator==(const LxfmlBuildStep&) const = default;

struct LxfmlInstruction {
    std::string uuid, name;
    LxfmlView view;  // 5.2 and some of 5.4; later on it is on <Steps>

    // <Steps>
    std::string steps_name;
    LxfmlView steps_view;
    std::vector<LxfmlBuildStep> steps;
    std::vector<LxfmlFittingRange> fitting_ranges;
    std::vector<LxfmlExtraView> views;
    LxfmlSource steps_source;

    LxfmlSource source;  // <VisibilityRanges>, <ExplodeRanges>, <Configuration>, 5.2: <Animations>

    bool operator==(const LxfmlInstruction&) const = default;
};

// ── Bags (7.0 on) ─────────────────────────────────────────────────────────────
//
// Every brick of the model is in exactly one bag. `kind` is the element: "LooseBag" (one, always
// there), "NumberedBag" (in the order of the numbers), "ExcludedBag" or "ColorSortedBag".
struct LxfmlBag {
    std::string kind = "NumberedBag";
    std::string uuid, name;
    std::vector<std::string> bricks;  // uuid of each brick
    LxfmlSource source;

    bool operator==(const LxfmlBag&) const = default;
};

// ── File root ─────────────────────────────────────────────────────────────────
//
// Presence of each optional top-level element is tracked explicitly (has_* flags)
// rather than inferred from "is the vector non-empty", since e.g. a real v5 file could
// legitimately have zero cameras yet still contain a (self-closing) <Cameras/> element
// — the writer needs to know whether to emit the element at all, separately from how
// many children it has.

// Which top-level placement format this file uses. Exactly one is ever present in a
// real file (2035 Bricks / 1703 Scene / 6 Models out of 3744 corpus files) — the
// writer picks the matching serializer based on this rather than re-deriving it from
// which vector happens to be non-empty.
enum class LxfmlFormat {
    Bricks,   // v5: <Bricks><Brick><Part><Bone transformation="matrix"/>
    Scene,    // v4: <Scene><Model><Group><Part angle=... ax=... .../>
    Models,   // v2: <Models><Model><Group><Brick rotPivW=... .../>
    None,     // no placement element at all (seen in a handful of meta-only files)
};

struct LxfmlFile {
    int32_t version_major = 0;
    int32_t version_minor = 0;
    std::string name;

    // 277/3744 real files use "\r\r\n" as the line ending EVERYWHERE in the file
    // (not just after the declaration); the other 2179 use plain "\r\n" — a clean,
    // whole-file, binary split with zero mixed files, evidently from a distinct save
    // path in whatever wrote these particular files (all still Windows-newline-based,
    // just with an extra stray \r). Preserved for byte-perfect round-trip.
    bool uses_double_cr_line_endings = false;

    LxfmlFormat format = LxfmlFormat::None;

    bool has_meta = false;
    LxfmlMeta meta;

    bool has_cameras = false;
    std::vector<LxfmlCamera> cameras;

    // v5 LU brick placement (format == Bricks)
    bool has_bricks_camera_ref = false;
    int32_t bricks_camera_ref = -1;  // cameraRef attribute on <Bricks>
    std::vector<LxfmlBrick> bricks;

    // v4 LDD scene placement (format == Scene)
    LxfmlScene scene;

    // v2 LDD-native placement (format == Models)
    std::vector<LxfmlV2Model> v2_models;

    bool has_rigid_systems = false;
    std::vector<LxfmlRigidSystem> rigid_systems;

    // GroupSystems: one entry per <GroupSystem> child (always exactly 1 in every real
    // file, but modeled as a vector rather than assumed). Each GroupSystem holds zero
    // or more top-level <Group> elements (see LxfmlGroupSystemGroup) — real files are
    // usually empty here (contrary to the format's old "always empty" assumption; see
    // LxfmlGroupSystemGroup's doc comment), but 151/3744 corpus files have real grouping data.
    bool has_group_systems = false;
    std::vector<std::vector<LxfmlGroupSystemGroup>> group_systems;

    // BuildingInstructions: present in 3 shapes in real files — self-closed
    // (<BuildingInstructions/>), open-empty with whitespace, or fully absent. The vast
    // majority of real files (3742/3744) are one of these 3 shapes with no real content;
    // exactly 1 real file has genuine <BuildingInstruction><Step>... data (see
    // LxfmlBuildingInstruction), in which case the shape is OpenEmpty and
    // building_instruction_data holds the parsed content.
    enum class ElementShape { Absent, SelfClosed, OpenEmpty };
    ElementShape building_instructions = ElementShape::Absent;
    std::vector<LxfmlBuildingInstruction> building_instruction_data;

    // Prepacks: v2-format files only, always self-closed and empty in real samples.
    bool has_prepacks = false;

    // From here on: what 5.2 and later have, and behaviors of 5.0.

    std::vector<LxfmlBehavior> behaviors;        // 5.0: <Behaviors> below the root
    std::vector<LxfmlInstruction> instructions;  // 5.2 on
    std::vector<LxfmlBag> bags;                  // 7.0 on

    // Style of the file. An empty declaration stands for the usual one.
    std::string declaration;          // with a byte-order mark, if there is one
    bool uses_lf_line_endings = false;
    bool space_before_slash = false;  // " />"
    bool final_line_ending = true;

    // The root element. source.other has the elements below it that have no field: <BIGraph>,
    // <Configurations>, <ExternalReferences>, and the <GroupSystems> of 5.4 on (selection sets as
    // <BrickGroupSystem>; up to 6.x also the bags).
    LxfmlSource source;
    LxfmlSource cameras_source, bricks_source, rigid_systems_source, bags_source;
    LxfmlSource building_instructions_source;

    // What the source held that this model does not: element paths ("LXFML/Meta/
    // Annotation"), attributes ("LXFML/Bricks/Brick@foo"), text, comments, and numbers
    // that did not parse. Empty for a file the model holds completely; lxfml_write
    // cannot reproduce anything listed here.
    std::vector<std::string> unmodeled;

    bool operator==(const LxfmlFile&) const = default;
};
} // namespace lu::assets
