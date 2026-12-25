#pragma once

#include "forkparticle/effect/effect_types.h"
#include "forkparticle/psb/psb_types.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct PebError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The two ends of a slider of Media FX: the "Min" and "Max" boxes beside it.
struct PebRange {
    float min = 0.0f;
    float max = 0.0f;
    bool operator==(const PebRange&) const = default;
};

// How Media FX sets up its windows for an emitter: the range of every slider of the emitter
// panel, and a few switches. The values themselves are in the emitter info. The names are
// those of the panel, matched through the controls its code ties to each offset, and of the
// text export (*CLIFE, *CVEL, ...).
struct PebEditorSettings {
    PebRange life;                               // +0x000
    PebRange velocity;                           // +0x008
    PebRange initial_scale;                      // +0x010
    PebRange inter_scale;                        // +0x018
    PebRange final_scale;                        // +0x020
    PebRange scale_ratio;                        // +0x028
    PebRange gravity;                            // +0x030
    PebRange drag;                               // +0x038
    PebRange spin;                               // +0x040
    PebRange plane_width;                        // +0x048
    PebRange plane_height;                       // +0x050
    PebRange plane_depth;                        // +0x058
    PebRange rate;                               // +0x060
    PebRange cone_radius;                        // +0x068
    std::array<uint8_t, 0x100> texture_raw{};    // +0x070 "Default.dtx" in every file
    PebRange initial_alpha;                      // +0x170
    PebRange inter_alpha1;                       // +0x178
    PebRange inter_alpha2;                       // +0x180
    PebRange final_alpha;                        // +0x188
    PebRange color_ratio1;                       // +0x190
    PebRange color_ratio2;                       // +0x198
    PebRange max_particles;                      // +0x1a0
    PebRange scale_x, scale_y, scale_z;          // +0x1a8
    PebRange rotation_x, rotation_y, rotation_z; // +0x1c0
    uint8_t hidden = 0;                          // +0x1d8 switched off in the emitter list
    std::array<float, 3> rotation{};             // +0x1d9 degrees, as in the rotation boxes
    PebRange path_radius;                        // +0x1e5 the slider only takes the maximum from
                                                 //        here; the minimum is 1 in every file
    PebRange path_velocity;                      // +0x1ed
    uint32_t on_canvas = 0;                      // +0x1f5 particles stay on the scene's canvas

    // Version 114 only: 0x84 bytes from +0x1f5 on, in place of on_canvas. Mostly floats
    // (1, 10, 1, ...); no program that writes this version is known.
    std::vector<uint8_t> v114_raw;

    std::string texture() const;
};

enum class PebForceKind : uint32_t { Repel = 0, Attract = 1, Noise = 2 };

// One of the eight places for a point force in an emitter: the force with its slider ranges.
// The game's own copy is psb.forces. (Two of LU's files have a force there but no used slot.)
struct PebForceSlot {
    // An unused slot is only this name, starting with ";;" and a NUL.
    std::array<uint8_t, 32> name_raw{';', ';'};

    std::array<uint8_t, 32> renamed_raw{};       // the text of the "Name" box; Media FX reads
                                                 // past it. The same as the name in every file
    float strength = 0.0f;
    PebRange strength_range;
    float radius = 0.0f;
    PebRange radius_range;
    PebForceKind kind = PebForceKind::Repel;
    std::array<float, 3> position{};

    bool used() const;
    std::string name() const;                    // empty for an unused slot
};

// One emitter of a project.
struct PebEmitter {
    PebEditorSettings editor_settings;

    // The emitter, as in a .psb: settings, custom data, animation track, forces, assets,
    // shader and reference assets. Its offsets are addresses of the saving program, not
    // places in the file, and its path_curve is empty: a project has the control points
    // instead. peb_to_psb() makes a complete .psb of it.
    PsbFile psb;

    // Path control points, when psb.path_flags is not 0: 1 CONE, 2 LINE.
    std::vector<std::array<float, 3>> path_points;
    std::vector<uint32_t> path_point_objects;    // CONE: the scene object of each point
    std::array<float, 3> path_origin{};          // copied to the .psb; the game does not use it

    std::array<uint8_t, 32> name_raw{};          // the name, then leftover bytes. Version
                                                 // 114 names that are longer are cut
    std::array<float, 16> transform{};           // as an effect's TRANSFORM

    std::array<PebForceSlot, 8> force_slots;     // stored only when psb.forces is not empty
    std::array<uint8_t, 32> parent_raw{};        // "NULL" without one

    std::string name() const;
    std::string parent() const;                  // empty without one
    bool hidden() const;                         // switched off in the editor's list
};

// The camera of the 3D view.
struct PebCamera {
    std::array<float, 4> position{};             // +0x00 the fourth number of each is 0
    std::array<float, 4> target{};               // +0x10
    std::array<float, 4> up{0, 1, 0, 0};         // +0x20
    std::array<float, 4> unused30{};             // +0x30 0; Media FX never uses these four
    std::array<float, 2> view_origin{};          // +0x40 0
    std::array<float, 2> view_size{1024, 768};   // +0x48
    std::array<float, 4> unused50{};             // +0x50 0; Media FX never uses these four
    float field_of_view = 0.7f;                  // +0x60 radians
    float aspect = 4.0f / 3.0f;                  // +0x64
};

// Something placed in the scene.
struct PebSceneObject {
    std::array<uint8_t, 8> type_raw{};           // ".x" model, ".lht" light, ".ctl" path point,
                                                 // ".frc" force, ".grp" group; then leftovers
    std::array<uint8_t, 32> name_raw{};
    std::array<float, 16> transform{};
    int32_t number = 0;                          // path_point_objects name an object by it

    std::string type() const;
    std::string name() const;
};

enum class PebLightKind : uint32_t { Point = 0, Directional = 1 };

// The colors are red, green, blue, alpha.
struct PebLight {
    PebLightKind kind = PebLightKind::Directional;  // +0x00 all of LU's are directional
    float radius = 50.0f;                        // +0x04 a point light's range
    std::array<float, 4> ambient{};              // +0x08 no control for it: 0
    std::array<float, 4> color{1, 1, 1, 1};      // +0x18 diffuse
    std::array<float, 4> specular{};             // +0x28 set by sliders, but not used to draw
    std::array<float, 4> emissive{1, 1, 1, 1};   // +0x38 set by sliders, but not used to draw
    uint8_t hidden = 0;                          // +0x48
    std::array<float, 3> rotation{};             // +0x49 degrees
    std::array<float, 16> transform{};           // +0x55
};

// The rectangle Media FX can keep particles on. 0 in every file: LU's artists did not use it.
struct PebCanvas {
    uint32_t enabled = 0;                        // +0x00
    int32_t width = 0;                           // +0x04
    int32_t height = 0;                          // +0x08
    uint32_t axis = 0;                           // +0x0c what it faces: 0 X, 1 Y, 2 Z
    std::array<std::array<float, 3>, 4> corners{};  // +0x10
};

// The "Render Output" window, which films the scene into pictures or a video.
struct PebRenderOutput {
    enum Format : uint32_t { Rgba32 = 1, Rgb24AndAlpha24 = 2, Rgb24 = 3 };
    enum FileType : uint32_t { Bmp = 1, Tga = 2 };
    enum Filter : uint32_t {
        None, Grayscale, SwapRedBlue, FlipV, BathroomWindow, Emboss, EnhanceDetail,
        HeavyEdge, EnhanceFocus, Relief, FlipU, HeavySoften, MediumSoften
    };

    uint32_t constant = 10;                      // +0x00 written as 10, not read
    uint32_t size_preset = 6;                    // +0x04 line of the size list; 6 is 640x480
    uint32_t video_codec = 0;                    // +0x08 0 WMV, 1 uncompressed AVI
    uint32_t format = Rgba32;                    // +0x0c
    uint32_t compress = 1;                       // +0x10 "Apply compression", for .tga
    uint32_t frame_range = 1;                    // +0x14 0: "Single", only one frame
    uint32_t custom_size = 0;                    // +0x18 1: width and height, not the preset
    uint32_t file_type = Tga;                    // +0x1c
    uint32_t filter = None;                      // +0x20
    uint32_t save_video = 1;                     // +0x24
    uint32_t save_frames = 1;                    // +0x28
    uint32_t motion_blur = 0;                    // +0x2c
    uint32_t rendering = 0;                      // +0x30 1 while a render runs
    uint32_t mask_geometry = 0;                  // +0x34
    std::array<float, 2> stage_size{1024, 768};  // +0x38 worked out again on loading
    uint8_t scale_to_stage = 1;                  // +0x40 0 only while a preview is drawn
    int32_t brightness = 0;                      // +0x41
    int32_t contrast = 0;                        // +0x45
    std::array<float, 2> last_size{};            // +0x49 of the picture or preview drawn last
    float stage_scale = 1.0f;                    // +0x51 Viewport/Stage: 1, 0.75 or 0.5
    uint32_t follow_track = 0;                   // +0x55 "AnimTrack"
    int32_t start_frame = 0;                     // +0x59
    int32_t end_frame = 10;                      // +0x5d
    int32_t frames_per_second = 24;              // +0x61 of the video
    int32_t width = 0;                           // +0x65 the "Custom" size
    int32_t height = 0;                          // +0x69
    uint32_t grayscale_alpha = 0;                // +0x6d
};

// What surrounds the emitters in the editor.
struct PebScene {
    PebCamera camera;
    int32_t empty_object_count = -1;             // the count stored when there are no objects
    std::vector<PebSceneObject> objects;
    uint32_t lighting = 1;                       // lights are on
    std::array<float, 4> ambient_light{};        // red, green, blue, alpha
    std::vector<PebLight> lights;
    PebCanvas canvas;
    PebRenderOutput output;
    std::array<uint8_t, 0x200> background_raw{}; // path of the background picture, then leftovers
    float timeline_frames = 120.0f;
    float timeline_fps = 60.0f;
    uint32_t has_director = 0;                   // 0 in every file. Version 114 has 1 here, and
                                                 // the "DirectorData" event tracks follow

    std::string background() const;              // empty without one
};

// Particle Studio project (.peb): what an artist worked on. The game loads the .psb files
// exported from it, never the project.
struct PebFile {
    uint32_t version = 110;                      // 110, or 114 (three files, read only)
    std::array<uint8_t, 0x74> header{};          // as stored; the size in it is wrong in
                                                 // nearly every file and nothing checks it
    std::vector<PebEmitter> emitters;

    PebScene scene;                              // version 110
    std::vector<uint8_t> trailing;               // after the scene: a project out of a .pkg has
                                                 // up to 31 zeros here, otherwise empty

    // Version 114: everything after the emitters, as stored.
    std::vector<uint8_t> v114_scene;
};

} // namespace lu::assets
