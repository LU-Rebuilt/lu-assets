#pragma once

#include "netdevil/common/ldf/ldf_types.h"
#include "netdevil/zone/luz/luz_types.h"  // Vec3, Quat

#include <cstdint>
#include <span>
#include <string>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// LVL (Scene/Level) file parser — complete format per lu_formats/files/lvl.ksy.
//
// Chunked binary format. Each chunk begins with the 20-byte CHNK header:
//   magic "CHNK" (4) | chunk_id u32 (4) | header_version u16 (2) |
//   data_version u16 (2) | total_size u32 (4) | data_offset u32 (4)
//
// total_size is the FULL chunk size including the 20-byte header.
// data_offset is the absolute file offset where the chunk payload begins.
// Chunk boundary: next chunk starts at chunk_pos + total_size.
//
// Four chunk IDs (from lu_formats/files/lvl.ksy enums):
//   1000 (fib)         — file info block: version, revision, chunk offsets
//   2000 (environment) — lighting, skydome NIF paths, editor color palette
//   2001 (object)      — scene objects (LOT, position, rotation, LDF config)
//   2002 (particle)    — particle system placements (PSB paths, LDF config)
//
// RE sources (legouniverse.exe):
//   ReadLvlObjectData @ 0103ba20
//   ReadSceneAndLayer @ 004b6d00
//
// References:
//   - lcdr/lu_formats lvl.ksy (github.com/lcdr/lu_formats) — authoritative format spec
//   - DarkflameServer (github.com/DarkflameUniverse/DarkflameServer) — Zone.cpp LoadLevel()

struct LvlError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline constexpr uint32_t LVL_CHUNK_MAGIC = 0x4B4E4843; // "CHNK"

// ── Environment (chunk 2000) ──────────────────────────────────────────────────

// Per-entry in the cull data table (version >= 40).
// Controls distance-based culling per object group.
struct LvlCullVal {
    uint32_t group_id = 0;
    float    min      = 0.0f;
    float    max      = 0.0f;
};

// Scene draw-distance settings (min and max table entries, version >= 39).
struct LvlDrawDistances {
    float fog_near            = 0.0f;
    float fog_far             = 0.0f;
    float post_fog_solid      = 0.0f;
    float post_fog_fade       = 0.0f;
    float static_obj_distance = 0.0f;
    float dynamic_obj_distance= 0.0f;
};

// Scene lighting parameters.
// Verified from lu_formats/files/lvl.ksy lighting_info type.
struct LvlLightingInfo {
    // version >= 45
    float blend_time = 0.0f;        // Transition blend time for lighting changes

    // Always present
    float ambient[3]    = {};       // Ambient light color (RGB)
    float specular[3]   = {};       // Specular light color (RGB)
    float upper_hemi[3] = {};       // Upper hemisphere light color (RGB)
    Vec3  position;                 // Main light source position (a vec3 in every version;
                                    // SceneLoader::ReadLightingInfo @ 0102f8f0)

    // version >= 39
    bool            has_draw_distances = false;
    LvlDrawDistances min_draw;      // Minimum draw-distance settings
    LvlDrawDistances max_draw;      // Maximum draw-distance settings

    // version >= 40
    std::vector<LvlCullVal> cull_vals;

    // version 31–38 only (replaced by draw distances in v39)
    float fog_near = 0.0f;
    float fog_far  = 0.0f;

    // version >= 31
    float fog_color[3] = {};        // Fog color (RGB)

    // version >= 36
    float dir_light[3] = {};        // Directional light color (RGB)

    // version < 42 only
    Vec3  start_position;           // Player spawn position (moved to LUZ in v42+)
    Quat  start_rotation;           // Player spawn rotation (version 33–41)
    bool  has_spawn = false;
};

// Skydome NIF model filenames.
// Verified from lu_formats/files/lvl.ksy skydome_info type.
struct LvlSkydomeInfo {
    std::string filename;           // Main skydome NIF path (u4_str)
    // version >= 34 (all live client files are version 38+, so always present)
    std::string sky_layer_filename; // Additional sky layer NIF
    std::string ring_layer[4];      // Ring/cloud layer NIFs (0-3)
};

// Editor color palette (version >= 37, and in old unchunked files only when the
// header's no_editor_settings byte is 0; SceneLoader::ReadEditorSettings @ 0101b090).
struct LvlEditorColor { float r, g, b; };
struct LvlEditorSettings {
    std::vector<LvlEditorColor> saved_colors;
};

// Top-level environment data (chunk 2000).
struct LvlEnvironmentData {
    // Chunked files only: false when the environment chunk's lighting offset is 0. The
    // client then reads none of the three parts (EnvironmentChunk has no lighting).
    bool             has_lighting = true;
    LvlLightingInfo  lighting;
    LvlSkydomeInfo   skydome;
    LvlEditorSettings editor;
    bool             has_editor = false;  // version >= 37
};

// ── Object (chunk 2001) ───────────────────────────────────────────────────────

// A single render attribute on an object's render technique, as
// SceneLoader::ReadLvlObjectData @ 0103ba20 reads it: a 64-byte name, a u32, a byte
// and SIXTEEN floats (ReadFloats with count 0x10 at 0x0103bced). Its struct holds 4 and
// the rest overrun into the next entry: a bug, the count is one of bytes. The level editor
// of a development client writes 16 bytes, 4 floats, as lu_formats' lvl.ksy has it. So a file
// with a render technique written by the editor would be misread by the game, and none
// exists. This reader follows the game, which is what a file has to work in.
struct LvlRenderAttr {
    std::string name;           // Shader parameter name (64-byte field, up to its first NUL)
    std::vector<uint8_t> name_field; // the whole 64-byte field as stored
    // The names of these two are lu_formats'. The client copies both and uses neither.
    uint32_t    num_floats = 0;
    bool        is_color   = false;  // the byte after it
    uint8_t     is_color_byte = 0;   // that byte as stored
    float       values[16] = {};
};

// Render technique block attached to objects (version >= 7).
// Verified from lu_formats/files/lvl.ksy render_technique type.
struct LvlRenderTechnique {
    std::string              name;  // Technique name (64-byte field; only present when attrs non-empty)
    std::vector<uint8_t>     name_field; // the whole 64-byte field as stored
    std::vector<LvlRenderAttr> attrs;
};

// Node type enum values from lu_formats/files/lvl.ksy node_type enum.
// The reader keeps the u32 exactly as stored (any value, not only these). The client
// itself (SceneLoader::ReadLvlObjectData @ 0103ba20) uses a stored value only when it
// is 0..10 and treats anything else as 1 (Building); see lvl_client_node_type().
// 11 and 12 are what an editor's load gives a file's sounds and particle effects, and the
// level editor leaves objects of type 14 out when it saves.
enum class LvlNodeType : uint32_t {
    EnvironmentObj    = 0,
    Building          = 1,
    Enemy             = 2,
    NPC               = 3,
    Rebuilder         = 4,
    Spawned           = 5,
    Cannon            = 6,
    Bouncer           = 7,
    Exhibit           = 8,
    MovingPlatform    = 9,
    Springpad         = 10,
    Sound             = 11,
    Particle          = 12,
    GenericPlaceholder= 13,
    ErrorMarker       = 14,
    PlayerStart       = 15,
};

struct LvlObject {
    uint64_t    object_id  = 0;
    uint32_t    lot        = 0;             // LEGO Object Template ID
    LvlNodeType node_type  = LvlNodeType::Building; // version >= 38 only; raw stored value
    uint32_t    glom_id    = 0;             // Agglomeration group ID (version >= 32)
    Vec3        position;
    Quat        rotation;                   // Stored as XYZW; file is WXYZ, converted
    float       scale      = 1.0f;

    // Config string: u32 char_count, then char_count × UTF-16LE chars.
    // config_text is that string decoded losslessly to UTF-8 (WTF-8 for unpaired
    // surrogates); config is config_text parsed the way the client parses it
    // (ldf_parse_name_value). lvl_write writes config_text verbatim while it still
    // parses to `config`, and rebuilds the text from `config` once `config` is edited.
    std::string           config_text;
    std::vector<LdfEntry> config;           // Parsed LDF key-value config

    // Render technique (version >= 7, only when num_render_attrs > 0)
    LvlRenderTechnique render_technique;
};

// The node type the client actually uses for a stored value: 0..10 as stored, anything
// else 1 (Building). SceneLoader::ReadLvlObjectData @ 0103ba20.
inline LvlNodeType lvl_client_node_type(LvlNodeType stored) {
    uint32_t v = static_cast<uint32_t>(stored);
    return static_cast<int32_t>(v) >= 0 && v <= 10 ? stored : LvlNodeType::Building;
}

// ── Particles (chunk 2002) ────────────────────────────────────────────────────

// A particle system placement in the scene.
// effect_names is a semicolon-separated list of PSB effect paths (u4_wstr).
// config is an optional LDF config string (u4_wstr).
// Verified from lu_formats/files/lvl.ksy particle type.
// SceneLoader::LoadParticles @ 01048320.
struct LvlParticle {
    int16_t     priority     = 0;   // Spawn priority (version >= 43); the client reads it as a signed short
    Vec3        position;
    Quat        rotation;           // File is WXYZ; stored as XYZW
    std::string effect_names;       // PSB path(s), ';'-separated, UTF-8 (lossless)
    // version < 46: the NUL that ends effect_names. The level editor of a development client
    // from that time writes the names' length and then one character more, their terminator;
    // the game skips it. 0 in every file.
    uint16_t    unused_u16   = 0;
    // version >= 46: the config string, UTF-8, and parsed (see LvlObject::config_text).
    std::string config_text;
    std::vector<LdfEntry> config;   // Parsed LDF config (may be empty)
};

// ── Top-level file ─────────────────────────────────────────────────────────────

// Old (pre-CHNK) files only: the sound section (SceneLoader::LoadSounds @ 0103c110,
// version >= 5). The chunked format has no such section. Only an editor's load of the
// client makes objects of these (LOT "HF sound", node type 11). Two on-disk shapes:
//   version >= 35: position + a config string (u32 char_count + UTF-16LE), parsed like
//                  an object's config.
//   version < 35:  position + a fixed MAX_PATH (260 WCHAR, 520-byte) name buffer, which
//                  the client stores as the sound's name (e.g. "amb_birds_heavy_piratemap03").
struct LvlEnvBlock {
    Vec3 position;
    std::string config_text;            // version >= 35 (UTF-8, lossless)
    std::vector<LdfEntry> config;       // version >= 35, parsed from config_text
    std::string old_name;               // version < 35: the name up to its first U+0000
    // version < 35: the whole 520-byte buffer as stored, so bytes after the name's
    // terminator survive a write; lvl_write uses it while it still decodes to old_name.
    std::vector<uint8_t> old_name_buffer;
};

struct LvlChunkVersion {
    uint16_t header_version = 1;
    uint16_t data_version = 1;
};

struct LvlFile {
    // From the FIB (chunk 1000), or an old file's header. It selects the fields. An old-layout
    // file above 48 is refused by the client with an error and its scene does not load; in the
    // chunked layout nothing checks it. The client's own FIB writer puts 48.
    uint32_t version  = 0;
    uint32_t revision = 0;          // Build revision from fib chunk (old format: version >= 37)

    // Old pre-chunked container (no CHNK framing; the 1.10.64 client still reads it).
    // Layout, as SceneLoader::ReadLvlHeader @ 010117d0 and LoadLvlFile @ 01048a90 read it:
    //   u16 version, u16 (read and ignored; equal to version in every known file)
    //   version >= 32: u8 no_editor_settings
    //   version >= 37: u32 revision
    //   lighting, skydome
    //   version >= 37 and no_editor_settings == 0: editor settings
    //   version >= 3:  objects
    //   version >= 5:  sounds (old_env_blocks), then particles (before version 44 the
    //                  particle section may be missing: the file just ends)
    bool old_format = false;
    uint16_t old_second_version = 0;  // the header's second u16
    uint8_t no_editor_settings = 0;   // version >= 32; non-zero: no editor settings follow
    std::vector<LvlEnvBlock> old_env_blocks;  // the sound section (version >= 5)

    // Old format only: a file that ends inside its object list. The client reads on past
    // its buffer there; the readers that follow it (and this one) keep the objects read
    // before the end and stop. objects_declared_count is the count the file gives;
    // objects_truncated_tail holds the partial object's bytes so the file still
    // round-trips. Any other short read throws LvlError.
    bool objects_truncated = false;
    uint32_t objects_declared_count = 0;
    std::vector<uint8_t> objects_truncated_tail;

    // The client stops reading particles at the first one whose effect-names string is
    // empty (that particle is kept here, the rest are not read). particles_declared_count
    // is the count the file gives, particles_unread_tail the bytes the client never
    // reads, kept verbatim. Empty in every known file.
    uint32_t particles_declared_count = 0;
    std::vector<uint8_t> particles_unread_tail;

    // CHNK header_version / data_version of each chunk, as stored and written back. In
    // every known file all are 1, except the environment chunk's data version: 1 in
    // version 44 files, 2 from version 45. The client reads both and checks neither.
    // lvl_write always lays a chunk out as the editor does: 20-byte header, 0xCD up to the
    // next multiple of 16, payload, 0xCD up to the next multiple of 16 (at least one byte).
    // 0xCD is what a debug build of the editor finds in memory it has not written to.
    LvlChunkVersion    fib_chunk;
    LvlChunkVersion    objects_chunk;
    LvlChunkVersion    particles_chunk;

    LvlEnvironmentData environment;  // From chunk 2000 (may be empty/default)
    bool               has_environment = false;
    uint16_t           env_header_version = 1;  // CHNK header_version for chunk 2000
    uint16_t           env_data_version = 1;    // CHNK data_version for chunk 2000

    std::vector<LvlObject>   objects;    // From chunk 2001
    bool                     has_objects = false;
    std::vector<LvlParticle> particles;  // From chunk 2002
    bool                     has_particles = false;
};
} // namespace lu::assets
