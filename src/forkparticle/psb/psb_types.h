#pragma once
// PSB (Particle System Binary): one Fork Particle emitter, as LEGO Universe loads it from
// forkp/effects/**.psb. See README.md in this folder for the full layout and the evidence.
//
// A .psb is a memory image. It starts with the emitter info, a fixed 0x1a4-byte record.
// The info's pointers are stored as byte offsets, and the data they point at follows the
// info. LU copies the file into memory (ParticleSystem::sub_010c8f60 @ 0x010c8f60). It then
// calls frkPPropertyPrepare (0x007cedf0), which adds the image's address to every offset whose
// count is non-zero:
//
//   count   offset  what
//   0x114   0x118   point forces, 0x20 bytes each
//   0x11c   0x120   custom data: its size in bytes, then a chunk list
//   0x124   0x12c   assets (textures), 0x40 bytes each. 0x128 is then set to the 0x12c pointer
//   0x130   0x134   emission assets, 0x40 bytes each
//   0x138   0x13c   animation track: its size in bytes; the track's own offsets are from the
//                   track (_frkAnmParseImage 0x007cfcd0)
//   0x170   0x17c   path flags; the path's sampled linear curve (_frkPathPrepare 0x007c8310)
//   0x174   0x178   path control points. These are never in the file: the offset holds the
//                   exporting tool's heap address
//   0x180   0x184   shader assets, 0x40 bytes each
//   0x194   0x198   reference assets, 0x40 bytes each (child emitters, found by name)
//
// Each animation key holds a frame number followed by a full emitter info. A key's offsets
// are from the key itself (_frkPAnmPrepare 0x007cfe20), and only its custom data, track,
// assets, forces and emission assets are fixed up.
//
// The reader accounts for every byte of the file, and throws PsbError if any is left over.
// The writer places every structure at its stored offset, so a parse→write round trip
// reproduces the file byte for byte. After editing counts or arrays, call psb_relayout()
// (psb_writer.h). It recomputes every offset in the order MediaFX's exporter
// (FUN_00417570) lays the file out. Every LU file follows that order.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct PsbError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct PsbColor {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
};

inline constexpr uint32_t kPsbInfoSize = 0x1a4;      // frkPropertyGetSize (0x007ce6d0)
inline constexpr uint32_t kPsbAssetSize = 0x40;
inline constexpr uint32_t kPsbForceSize = 0x20;
inline constexpr uint32_t kPsbChunkHeaderSize = 0x2c;
inline constexpr uint32_t kPsbTrackHeaderSize = 0x40;
inline constexpr uint32_t kPsbCurveHeaderSize = 0x1c;
inline constexpr uint32_t kPsbFormatVersion = 112;    // MediaFX's import refuses anything else

// Asset types (the record's first int). LU's renderer only looks at type 1: the first
// type-1 asset is the texture it binds (sub_010cdbf0 / sub_010ce3f0). The other values seen
// are leftovers of the exporting tool; see README.md.
enum class PsbAssetType : int32_t {
    None = 0,
    Texture = 1,
    Model = 2,          // a .PAX mesh used by MediaFX's GeomObjectDLL (callback FUN_0046b880)
    RefEmitter = 3,
};

// One 0x40-byte asset record (assets, emission assets, shader assets, reference assets).
struct PsbAsset {
    int32_t type = 0;                    // +0x00 (in reference assets: the exporter's heap address)
    std::array<uint8_t, 0x28> key{};     // +0x04 NUL-terminated name. For textures it is a path
                                         //       under res/; for reference assets, the child
                                         //       emitter's name. Kept whole: bytes after the
                                         //       NUL are left over from the exporter
    std::array<float, 4> uv{};           // +0x2c u_min, v_min, u_max, v_max (sprite atlas cell)
    uint32_t data_pointer = 0;           // +0x3c the runtime's per-asset pointer. MediaFX zeroes
                                         //       it in the first record only, so later records
                                         //       hold its heap addresses

    std::string key_string() const;
    void set_key(const std::string& s);  // throws PsbError if s does not fit with its NUL
};

// One point force (0x20 bytes). LU's particle physics (sub_01093fc0) reads the first 6
// floats. A force with strength 0 is skipped.
struct PsbForce {
    std::array<float, 3> position{};     // +0x00 in emitter space
    float strength = 0.0f;               // +0x0c
    float radius = 0.0f;                 // +0x10 no effect beyond this distance
    float type = 0.0f;                   // +0x14 0 = repel, 1 = attract, 2 = turbulence
                                         //       (random direction, scaled by strength)
    std::array<float, 2> unused{};       // +0x18 not read by LU; MediaFX's *FORCE line prints them
};

// One custom data chunk: a 0x2c-byte header, then `data`. Particle Studio plugins write
// these: a plugin registers a chunk type, and the plugin host stores what it returns.
// LU never reads custom data: none of the frkPChunk* / frkPCustomData* accessors
// (0x007ced20–0x007cede0) is called, and its own emitter code does not read 0x11c/0x120.
struct PsbChunk {
    std::array<uint8_t, 0x20> key{};     // +0x00 (usually all zeros; a few hold heap leftovers)
    int32_t type = 0;                    // +0x20 the type id the host assigned to the plugin
    int32_t version = 0;                 // +0x28
    std::vector<uint8_t> data;           // +0x2c, size stored at +0x24

    // Particle Studio's CustomDataDLL chunk (type 3 in LU's files, version 52, 0x170 bytes).
    // Built by its EmitterCreated callback (CustomDataDLL FUN_10001500). The callback that
    // runs on each update (FUN_10001aa0) copies the emitter's 4x4 matrix in again.
    struct CustomData {
        int32_t instance_id = 0;             // +0x000 the plugin's running counter
        int32_t value = 0;                   // +0x004 editable in the plugin's dialog (0 in LU)
        std::array<uint8_t, 0x128> name{};   // +0x008 "Custom Data" by default
        std::array<float, 16> matrix{};      // +0x130 the emitter's transform (Studio emitter +0x110)
    };
    static constexpr int32_t kCustomDataVersion = 52;
    static constexpr size_t kCustomDataSize = 0x170;
    std::optional<CustomData> as_custom_data() const;  // when version 52 and size 0x170
};

struct PsbEmitterInfo;

// An animation key: a frame number and a complete emitter info.
struct PsbAnimKey;

// The animation track (_t_frkanmtrk, 0x40-byte header). Track flag bits choose which fields
// frkPAnmProcess (0x007cef70) interpolates between keys. With none of 0xffff00 set it
// steps to the current key.
struct PsbAnimTrack {
    std::array<uint8_t, 0x20> name{};    // +0x00
    uint32_t flags = 0;                  // +0x20 0x1 LOOP, 0x100 cone radius, 0x200 gravity,
                                         //       0x400 shape (plane w/h/d), 0x800 emission rate,
                                         //       0x1000 life, 0x2000 spin, 0x4000 drag,
                                         //       0x8000 max particles, 0x10000 rotation,
                                         //       0x20000 scale, 0x40000 tint
    float fps = 60.0f;                   // +0x24 key frames per second
    uint32_t keys_offset = 0x40;         // +0x2c offset of the key-offset table (from the track)
    uint32_t interp_flags_offset = 0x40; // +0x34 (+0x30 count is always 0 in LU's files)
    uint32_t notes_offset = 0;           // +0x3c (+0x38 count is always 0 in LU's files)
    std::vector<uint32_t> key_offsets;   // offset of each key from the track
    std::vector<PsbAnimKey> keys;        // +0x28 count

    std::string name_string() const;
};

// Everything in a 0x1a4-byte emitter info, plus the arrays its offsets point at. Field
// names follow MediaFX's *TAG names where it has one (its text serializer, FUN_004179b0).
struct PsbEmitterInfo {
    // ── 0x00-0x0f: written by MediaFX's exporter (FUN_00417570), never read by LU ──
    uint32_t header_size = 80;           // 0x00 always 0x50, a constant of the exporter
    uint32_t data_size = kPsbInfoSize;   // 0x04 always 0x1a4, the info's size
    uint32_t particle_id = 0;            // 0x08 MediaFX's emitter serial: a session counter
                                         //      (DAT_005a1570) given to each emitter it creates
                                         //      or imports. Not the emitter's index in its effect
    uint32_t section_offset = kPsbFormatVersion;  // 0x0c format version: 112 (4 files: 111,
                                                  //      19 files: 116). MediaFX's import
                                                  //      (FUN_0041d820) rejects anything else
                                                  //      with "PSB format not up to date."

    PsbColor initial_color;              // 0x10 *PICOLOR
    PsbColor trans_color_1;              // 0x20 *PTCOLOR1
    PsbColor trans_color_2;              // 0x30 *PTCOLOR2
    PsbColor final_color;                // 0x40 *PFCOLOR
    float color_ratio_1 = 0.0f;          // 0x50 *PCOLORRATIO
    float color_ratio_2 = 0.0f;          // 0x54 *PCOLORRATIO2
    float life_min = 0.0f;               // 0x58 *PLIFEMIN
    float life_var = 0.0f;               // 0x5c *PLIFEVAR (the maximum, not a delta)
    float vel_min = 0.0f;                // 0x60 *PVELMIN
    float vel_var = 0.0f;                // 0x64 *PVELVAR (the maximum)
    uint32_t flags = 0;                  // 0x68 *PFLAGS
    float initial_scale = 0.0f;          // 0x6c *PISCALE
    float trans_scale = 0.0f;            // 0x70 *PTSCALE
    float final_scale = 0.0f;            // 0x74 *PFSCALE
    float scale_ratio = 0.0f;            // 0x78 *PSCALERATIO
    float rot_min = 0.0f;                // 0x7c *PROTMIN
    float rot_var = 0.0f;                // 0x80 *PROTVAR
    float drag = 0.0f;                   // 0x84 *PDRAG
    std::array<float, 4> scale{};        // 0x88 *SCALE. LU reads [0] and [1] (x0.5); [3] is padding
    std::array<float, 4> rotation{};     // 0x98 *ROTATION. LU reads [0] (degrees); [3] is padding
    PsbColor tint;                       // 0xa8 *TINT
    float iscale_var = 0.0f;             // 0xb8 *ISCALEMIN
    float tscale_var = 0.0f;             // 0xbc *TSCALEMIN
    float fscale_var = 0.0f;             // 0xc0 *FSCALEMIN
    float sim_life = 0.0f;               // 0xc4 *ESIMLIFE (pre-start time)
    float emitter_life = 100.0f;         // 0xc8 *ELIFE
    float emit_rate = 0.0f;              // 0xcc *ERATE
    float gravity = 0.0f;                // 0xd0 *EGRAVITY
    float plane_w = 0.0f;                // 0xd4 *EPLANEW
    float plane_h = 0.0f;                // 0xd8 *EPLANEH
    float plane_d = 0.0f;                // 0xdc *EPLANED
    float cone_radius = 0.0f;            // 0xe0 *ECONERAD
    float max_particles = 0.0f;          // 0xe4 *EMAXPARTICLE
    uint32_t volume_type = 0;            // 0xe8 *EVOLUME: low byte volume, next byte particle
                                         //      shape (frkPPropertyGetShape 0x007cead0)
    std::array<float, 3> bounds_min{};   // 0xec *BOUNDINGBOXMIN
    std::array<float, 3> bounds_max{};   // 0xf8 *BOUNDINGBOXMAX
    int32_t num_burst = 0;               // 0x104 *NBURST, an integer (90, 50, 15, 5 seen)
    float anim_speed = 0.0f;             // 0x108 *ANMSPEED (flipbook frames per second)
    int32_t blend_mode = 0;              // 0x10c *EBLENDMODE, see PsbBlendMode
    float time_delta_mult = 1.0f;        // 0x110 *TDELTAMULT
    int32_t num_point_forces = 0;        // 0x114 *NUMPOINTFORCES
    uint32_t forces_offset = 0;          // 0x118
    int32_t custom_data_size = 0;        // 0x11c bytes of custom data
    uint32_t custom_data_offset = 0;     // 0x120
    int32_t num_assets = 0;              // 0x124 *NUMASSETS
    uint32_t current_asset = 0;          // 0x128 a runtime pointer, holds the exporter's heap address
    uint32_t assets_offset = 0;          // 0x12c
    int32_t num_emission_assets = 0;     // 0x130 *NUMEMISSIONASSETS
    uint32_t emission_assets_offset = 0; // 0x134
    int32_t anim_track_size = 0;         // 0x138 bytes of animation track (0 = none)
    uint32_t anim_track_offset = 0;      // 0x13c
    float emitter_offset_x = 0.0f;       // 0x140 *OFFSET: the emitter group's offset
    float emitter_offset_y = 0.0f;       // 0x144
    float emitter_offset_z = 0.0f;       // 0x148
    uint32_t group_offset_w = 0;         // 0x14c padding of that vector (0 in every file)
    std::array<uint8_t, 0x20> group_name{};  // 0x150
    uint32_t path_flags = 0;             // 0x170 non-zero: a path curve is present
    int32_t num_path_points = 0;         // 0x174 control points (not stored in the file)
    uint32_t path_points_offset = 0;     // 0x178 the exporter's heap address
    uint32_t path_curve_offset = 0;      // 0x17c
    int32_t num_shader_assets = 0;       // 0x180
    uint32_t shader_assets_offset = 0;   // 0x184
    float path_dist_min = 0.0f;          // 0x188 "Minimum particle distance from path"
    float path_dist_var = 0.0f;          // 0x18c "Path particle distance variance"
    float path_speed = 0.0f;             // 0x190 "Emitter speed on path"
    int32_t num_ref_assets = 0;          // 0x194
    uint32_t ref_assets_offset = 0;      // 0x198
    float delay_min = 0.0f;              // 0x19c not read by LU
    float delay_max = 0.0f;              // 0x1a0 not read by LU

    // ── the data the offsets point at ──
    std::vector<PsbAsset> assets;            // textures
    std::vector<PsbAsset> emission_assets;   // not read by LU
    std::vector<PsbForce> forces;
    std::vector<PsbChunk> custom_data;
    std::vector<PsbAnimTrack> anim_track;    // 0 or 1 (a vector because keys nest infos)

    std::string group_name_string() const;
};

struct PsbAnimKey {
    uint32_t frame = 0;                  // +0x00 the key's frame number (at track fps)
    PsbEmitterInfo info;                 // +0x04 its offsets are from the key's start
};

// The sampled path curve (_t_frklinearcurve, 0x1c bytes, then the points and segments).
struct PsbPathCurve {
    float length = 0.0f;                 // +0x04
    uint32_t points_offset = 0;          // +0x08 from the file's start
    uint32_t segments_offset = 0;        // +0x0c from the file's start
    std::array<float, 3> origin{};       // +0x10
    std::vector<std::array<float, 3>> points;    // count at +0x00
    std::vector<std::array<float, 3>> segments;  // the same count
};

// EBLENDMODE values. MediaFX's combo box (FUN_004636d0) offers 0-4. LU maps the value to one
// of five render batches (sub_01092380), each with its own NiAlphaProperty (sub_010c7a80),
// shader and place in the frame (0x0109e430).
enum class PsbBlendMode : int32_t {
    Normal = 0,              // batch 0: SRCALPHA / INVSRCALPHA
    Emissive = 1,            // batch 1: ONE / ONE
    Subtractive = 2,         // batch 4: SRCALPHA / INVSRCALPHA with the overlay shader:
                             // see README.md. Not a subtraction
    MonochromaticLightMap = 3,  // batch 0: SRCALPHA / INVSRCALPHA
    ColorLightMap = 4,       // batch 3: SRCALPHA / INVSRCALPHA, alpha test > 127, z-write on
    Mode5 = 5,               // not in MediaFX's list; LU: batch 0
    Mode6 = 6,               // not in MediaFX's list; LU: batch 2, SRCALPHA / ONE (additive
                             // weighted by alpha). The most common value in LU's files
};

struct PsbFile : PsbEmitterInfo {
    // Only the file's own info has these fixed up (frkPPropertyPrepare); in a key they are
    // plain numbers.
    std::vector<PsbAsset> shader_assets;
    std::vector<PsbAsset> ref_assets;    // child emitters: LU looks each key up by name
                                         // (sub_010ce250) and spawns it from particles
                                         // (sub_010d2f90)
    std::optional<PsbPathCurve> path_curve;

    // Convenience views of `assets`, kept for the tools.
    std::vector<std::string> textures;       // key of every type-1 asset, in order
    struct UVRect { float u_min = 0, v_min = 0, u_max = 1, v_max = 1; };
    std::vector<UVRect> texture_uv_rects;    // one per asset (all types), from PsbAsset::uv
    std::string emitter_name;                // key of the first reference asset, if any
};

// The UV rectangle the tools show for an asset: its uv when it is a plausible atlas cell,
// otherwise the whole texture (0,0)-(1,1). Some records hold exporter leftovers there.
PsbFile::UVRect psb_asset_uv_rect(const PsbAsset& a);

} // namespace lu::assets
