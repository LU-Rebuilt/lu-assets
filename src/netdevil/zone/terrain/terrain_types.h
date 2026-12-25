#pragma once

#include "netdevil/zone/luz/luz_types.h"

#include <cstdint>
#include <span>
#include <utility>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// References:
//   - DarkflameServer PR #1910 (github.com/DarkflameUniverse/DarkflameServer) — terrain math

// RAW terrain heightmap parser.
// Format verified against DarkflameServer and Ghidra RE.
//
// Binary format:
//   [u16 version] [u8 dev_flag] — when dev_flag is not 0 the client reads nothing more
//   (ReadNewTerrainFormat @ 0103b920); terrain_parse refuses such files.
//   [u32 chunk_count] [u32 chunks_width] [u32 chunks_height]
//   Per chunk (verified against legouniverse.exe 1.10.64's RAWReadChunk/RAWReadColorand-
//   LightMaps/sub_0103aaf0(texture+blend map)/RAWReadFlairData/RAWReadSceneMap/
//   RAWReadMeshData via Ghidra RE — all version gates below are as decompiled, not
//   inferred):
//     [u32 chunk_id] [u32 width] [u32 height] [f32 offset_x] [f32 offset_z]
//     if version < 32: [u32 shader_id]
//     [u32 texture_ids[4]] — terrain layer texture indices
//     [f32 scale]
//     [f32 heightmap[width*height]]
//     if version >= 32: [u32 color_map_res] [u8 color_map[color_map_res^2*4]] (BGRA)
//     else: if width > 0: [u8 color_map_full[width^2*4]] (RGBA; client stores only
//           inner (width-1)^2 — see color_map vs color_map_full)
//     if version >= 32: [u32 light_map_size] [u8 light_map[light_map_size]]
//     [u32 tex_map_res] [u8 texture_map[tex_map_res^2*4]] — RGBA for v<32,
//       BGRA for v>=32; texturemapsize is the read/store size directly, no crop
//     if version >= 32: [u8 texture_settings] [u32 blend_map_size] [u8 blend_map[...]]
//     [u32 flair_count] [TerrainFlair flairs[flair_count]]
//     Scene map (RAWReadSceneMap @ 01014200):
//       version < 31:  [u8 scene_map_full[(color_map_res+1)^2]] — read and skipped; the
//                      client's map is (color_map_res+1)^2 zeros. (The call at 0x010143d0
//                      passes (res+1)^2 as the skip size; the decompiler shows 1.)
//       version == 31: [u8 scene_map_full[(color_map_res+1)^2]] — the client keeps the
//                      inner color_map_res^2 (border row/col cropped, like the color map).
//       version >= 32: [u8 scene_map[color_map_res^2]] — used as stored.
//     if version >= 32: mesh LOD section (vert usage/sizes/tris)

struct TerrainError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// RGBA to BGRA and back.
inline void terrain_swap_red_blue(std::vector<uint8_t>& texels) {
    for (size_t i = 0; i + 3 < texels.size(); i += 4) std::swap(texels[i], texels[i + 2]);
}

// Terrain decoration object (36 bytes per flair)
struct TerrainFlair {
    uint32_t id = 0;
    float scale = 1.0f;
    Vec3 position;
    Vec3 rotation;          // Euler angles (radians)
    uint8_t r = 255, g = 255, b = 255, a = 255; // RGBA color
};

struct TerrainChunk {
    uint32_t chunk_id = 0;

    // Axis mapping (legouniverse.exe): heightmap[row * width + col], `height` rows
    // along world X and `width` columns along world Z. The sample at (row, col) is at
    // x = offset_x + row * scale, z = offset_z + col * scale.
    //   HeightFieldChunk::BuildChunkFullMesh (0x01073430) places heightmap[k*width + j]
    //   at (k*scale, h, j*scale); TerrainManager::PointToChunk (0x010660c0) takes the
    //   row from x and the column from z. HeightFieldChunk::ComputeChunkNormals
    //   (0x010699b0) works in (column, row) space and swaps the normal's X and Z at the
    //   end for the same reason.
    uint32_t width = 0;     // columns, along world Z
    uint32_t height = 0;    // rows, along world X
    float offset_x = 0;     // world-space X origin
    float offset_z = 0;     // world-space Z origin
    uint32_t shader_id = 0;        // Version < 32 only
    uint32_t texture_ids[4] = {};   // Terrain layer texture indices
    float scale = 1.0f;

    std::vector<float> heightmap;       // height rows (X) * width columns (Z)
    uint32_t color_map_res = 0;         // version < 32: width-1, version >= 32: read from file
    std::vector<uint8_t> color_map;     // color_map_res^2 * 4 bytes, always RGBA here; indexed like the heights
    std::vector<uint8_t> light_map;     // Variable size baked lighting data
    uint32_t tex_map_res = 0;           // Version >= 32
    std::vector<uint8_t> texture_map;   // tex_map_res^2 * 4 bytes, the same
    uint8_t texture_settings = 0;       // Version >= 32
    std::vector<uint8_t> blend_map;     // DDS blend map for texture splatting
    std::vector<TerrainFlair> flairs;   // Decorations
    // Per-texel scene ID, as the client holds it in memory: version >= 32 as stored
    // (color_map_res^2); version 31 the inner color_map_res^2 of scene_map_full;
    // version < 31 (color_map_res+1)^2 zeros (the client ignores the stored bytes).
    std::vector<uint8_t> scene_map;
    // version < 32 only: the (color_map_res+1)^2 scene-map bytes exactly as stored, for
    // byte-identical writes (terrain_write writes this, not scene_map, below 32).
    std::vector<uint8_t> scene_map_full;

    // Version < 32 only: the color map exactly as stored on disk — width*width texels of
    // RGBA. `color_map` above is cropped to (width-1)^2, as the client does
    // (RAWReadColorandLightMaps); this keeps the texels that crop
    // discards so terrain_write can round-trip byte-identically.
    std::vector<uint8_t> color_map_full;

    // Trailing per-chunk mesh LOD section (version >= 32; the rest only when vert_count > 0).
    // Field names from the client's RAW reader RE: meshVertUsage, meshVertSize, meshTri.
    uint32_t mesh_vert_count = 0;              // "vertSize" in the client
    std::vector<uint16_t> mesh_vert_usage;     // [mesh_vert_count]
    uint16_t mesh_vert_size[16] = {};          // per-LOD vertex counts
    std::vector<uint16_t> mesh_tris[16];       // per-LOD triangle index lists
};

struct TerrainFile {
    uint16_t version = 0;
    uint8_t dev_flag = 0;           // Development/debug flag byte
    uint32_t chunk_count = 0;
    uint32_t chunks_width = 0;      // along world Z; chunk i is at Z number i % chunks_width
    uint32_t chunks_height = 0;     // along world X; and at X number i / chunks_width
    std::vector<TerrainChunk> chunks;
};
} // namespace lu::assets
