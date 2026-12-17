#include "netdevil/zone/terrain/terrain_reader.h"
#include "common/binary_reader/binary_reader.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace lu::assets {

// Reads .raw terrain the way the 1.10.64 client does (legouniverse.exe):
//   ReadNewTerrainFormat     @ 0103b920  (header)
//   RAWReadChunk             @ 0103b770  (one chunk: the functions below, in order)
//   RAWReadTextureIDs        @ 010108c0
//   RAWReadHeightmap         @ 010143e0
//   RAWReadColorandLightMaps @ 0102e3e0
//   RAWReadTextureMap        @ 0103aaf0
//   RAWReadFlairData         @ 0101af20
//   RAWReadSceneMap          @ 01014200
//   RAWReadMeshData          @ 01014010
// No sanity caps and no early exits: every count is used as stored, and a read past the
// end of the file throws TerrainError naming the chunk.
static void parse_chunk(BinaryReader& r, uint16_t version, TerrainChunk& chunk) {
    chunk.chunk_id = r.read_u32();
    chunk.width    = r.read_u32();
    chunk.height   = r.read_u32();
    chunk.offset_x = r.read_f32();
    chunk.offset_z = r.read_f32();

    if (version < 32) chunk.shader_id = r.read_u32();
    for (auto& id : chunk.texture_ids) id = r.read_u32();
    chunk.scale = r.read_f32();

    size_t hm_count = static_cast<size_t>(chunk.width) * chunk.height;
    auto hm = r.read_bytes(hm_count * 4);
    chunk.heightmap.resize(hm_count);
    std::memcpy(chunk.heightmap.data(), hm.data(), hm.size());

    // Colour map. version < 32: no resolution field; the client uses width - 1 (as a
    // 32-bit int) and, when width > 0, reads width*width BGRA texels, keeping the inner
    // (width-1)^2 swizzled to RGBA. version >= 32: u32 resolution, then res^2 RGBA texels
    // (none when it is 0).
    if (version < 32) {
        chunk.color_map_res = chunk.width - 1;  // wraps to 0xFFFFFFFF for width 0, like the client's int
        if (chunk.width > 0) {
            size_t w = chunk.width;
            auto raw = r.read_bytes(w * w * 4);
            chunk.color_map_full.assign(raw.begin(), raw.end());
            size_t res = w - 1;
            chunk.color_map.resize(res * res * 4);
            size_t out = 0;
            for (size_t y = 0; y < res; ++y) {
                for (size_t x = 0; x < res; ++x) {
                    size_t src = (y * w + x) * 4;
                    chunk.color_map[out + 0] = raw[src + 2]; // R
                    chunk.color_map[out + 1] = raw[src + 1]; // G
                    chunk.color_map[out + 2] = raw[src + 0]; // B
                    chunk.color_map[out + 3] = raw[src + 3]; // A
                    out += 4;
                }
            }
        }
    } else {
        chunk.color_map_res = r.read_u32();
        size_t res = chunk.color_map_res;
        auto cm = r.read_bytes(res * res * 4);
        chunk.color_map.assign(cm.begin(), cm.end());
    }

    // Light map (a DDS file in memory): version >= 32 only.
    if (version >= 32) {
        uint32_t lm_size = r.read_u32();
        auto lm = r.read_bytes(lm_size);
        chunk.light_map.assign(lm.begin(), lm.end());
    }

    // Texture map: every version; res^2 texels, BGRA on disk before version 32.
    chunk.tex_map_res = r.read_u32();
    {
        size_t res = chunk.tex_map_res;
        auto raw = r.read_bytes(res * res * 4);
        if (version < 32) {
            chunk.texture_map.resize(raw.size());
            for (size_t i = 0; i + 3 < raw.size(); i += 4) {
                chunk.texture_map[i + 0] = raw[i + 2]; // R
                chunk.texture_map[i + 1] = raw[i + 1]; // G
                chunk.texture_map[i + 2] = raw[i + 0]; // B
                chunk.texture_map[i + 3] = raw[i + 3]; // A
            }
        } else {
            chunk.texture_map.assign(raw.begin(), raw.end());
        }
    }
    // Texture settings byte + blend map (a DDS file in memory): version >= 32 only.
    if (version >= 32) {
        chunk.texture_settings = r.read_u8();
        uint32_t blend_size = r.read_u32();
        auto bm = r.read_bytes(blend_size);
        chunk.blend_map.assign(bm.begin(), bm.end());
    }

    // Flairs: u32 count, 36 bytes each.
    uint32_t flair_count = r.read_u32();
    r.check_remaining(static_cast<size_t>(flair_count) * 36);
    chunk.flairs.reserve(flair_count);
    for (uint32_t f = 0; f < flair_count; ++f) {
        TerrainFlair flair;
        flair.id = r.read_u32();
        flair.scale = r.read_f32();
        flair.position.x = r.read_f32();
        flair.position.y = r.read_f32();
        flair.position.z = r.read_f32();
        flair.rotation.x = r.read_f32();
        flair.rotation.y = r.read_f32();
        flair.rotation.z = r.read_f32();
        flair.r = r.read_u8();
        flair.g = r.read_u8();
        flair.b = r.read_u8();
        flair.a = r.read_u8();
        chunk.flairs.push_back(flair);
    }

    // Scene map (see TerrainChunk::scene_map / scene_map_full). (res+1) is 32-bit, like
    // the client's, so width 0 (res 0xFFFFFFFF) gives an empty map.
    if (version < 32) {
        uint32_t full = chunk.color_map_res + 1;
        size_t full_bytes = static_cast<size_t>(full) * full;
        auto raw = r.read_bytes(full_bytes);
        chunk.scene_map_full.assign(raw.begin(), raw.end());
        if (version < 31) {
            // Read and skipped; the client's map is all zeros.
            chunk.scene_map.assign(full_bytes, 0);
        } else {
            uint32_t res = chunk.color_map_res;
            chunk.scene_map.reserve(static_cast<size_t>(res) * res);
            for (uint32_t y = 0; y < res; ++y) {
                for (uint32_t x = 0; x < res; ++x) {
                    chunk.scene_map.push_back(chunk.scene_map_full[static_cast<size_t>(y) * full + x]);
                }
            }
        }
    } else {
        size_t res = chunk.color_map_res;
        auto sm = r.read_bytes(res * res);
        chunk.scene_map.assign(sm.begin(), sm.end());
    }

    // Mesh LOD data: version >= 32 only, and only when the vertex count is not 0.
    if (version >= 32) {
        chunk.mesh_vert_count = r.read_u32();
        if (chunk.mesh_vert_count != 0) {
            r.check_remaining(static_cast<size_t>(chunk.mesh_vert_count) * 2);
            chunk.mesh_vert_usage.resize(chunk.mesh_vert_count);
            for (auto& u : chunk.mesh_vert_usage) u = r.read_u16();
            for (auto& sz : chunk.mesh_vert_size) sz = r.read_u16();
            for (auto& tris : chunk.mesh_tris) {
                uint16_t tri_count = r.read_u16();
                tris.resize(tri_count);
                for (auto& t : tris) t = r.read_u16();
            }
        }
    }
}

TerrainFile terrain_parse(std::span<const uint8_t> data) {
    BinaryReader r(data);
    TerrainFile terrain;
    try {
        terrain.version  = r.read_u16();
        terrain.dev_flag = r.read_u8();
    } catch (const std::out_of_range& e) {
        throw TerrainError(std::string("RAW: header: ") + e.what());
    }
    // The client reads nothing more when this byte is set (ReadNewTerrainFormat): such
    // a file holds no terrain for it. Not something to load as terrain, so it is refused.
    if (terrain.dev_flag != 0) {
        throw TerrainError("RAW: the byte after the version is " + std::to_string(terrain.dev_flag) +
                           "; the client reads no terrain from such a file");
    }

    uint32_t chunk_index = 0;
    try {
        terrain.chunk_count   = r.read_u32();
        terrain.chunks_width  = r.read_u32();
        terrain.chunks_height = r.read_u32();
        for (; chunk_index < terrain.chunk_count; ++chunk_index) {
            TerrainChunk chunk;
            parse_chunk(r, terrain.version, chunk);
            terrain.chunks.push_back(std::move(chunk));
        }
    } catch (const std::out_of_range& e) {
        throw TerrainError("RAW: chunk " + std::to_string(chunk_index) + " of " +
                           std::to_string(terrain.chunk_count) + ": " + e.what());
    }
    if (r.remaining() != 0) {
        throw TerrainError("RAW: " + std::to_string(r.remaining()) + " unread byte(s) after the last chunk");
    }
    return terrain;
}

TerrainMesh terrain_generate_mesh(const TerrainFile& terrain) {
    TerrainMesh out;

    for (const auto& chunk : terrain.chunks) {
        if (chunk.heightmap.empty() || chunk.width <= 1 || chunk.height <= 1) continue;

        // The client's layout (legouniverse.exe): heightmap[row * width + col], with
        // `height` rows along world X and `width` columns along world Z.
        //   HeightFieldChunk::BuildChunkFullMesh (0x01073430): the vertex for
        //     heightmap[k * width + j] sits at (k * scale, height, j * scale).
        //   TerrainManager::PointToChunk (0x010660c0) / GetHeightFieldValue
        //     (0x01069330): row = round((x - offsetX) / scale) clamped to height-1,
        //     col = round((z - offsetZ) / scale) clamped to width-1.
        //   RAWReadChunk (0x0103b770) reads the chunk offset as X then Z.
        uint32_t w = chunk.width;  // columns, along Z
        uint32_t h = chunk.height; // rows, along X
        float s = chunk.scale;
        if (s <= 0) s = 1.0f;

        uint32_t baseIdx = static_cast<uint32_t>(out.vertices.size() / 3);

        for (uint32_t row = 0; row < h; ++row) {
            for (uint32_t col = 0; col < w; ++col) {
                uint32_t idx = row * w + col;
                float y = (idx < chunk.heightmap.size()) ? chunk.heightmap[idx] : 0.0f;
                out.vertices.push_back(chunk.offset_x + static_cast<float>(row) * s);
                out.vertices.push_back(y);
                out.vertices.push_back(chunk.offset_z + static_cast<float>(col) * s);
            }
        }

        // Two triangles per cell, in the client's order (BuildChunkFullMesh):
        // (r,c) (r,c+1) (r+1,c) and (r+1,c) (r,c+1) (r+1,c+1). They face up (+Y).
        for (uint32_t row = 0; row + 1 < h; ++row) {
            for (uint32_t col = 0; col + 1 < w; ++col) {
                uint32_t a = baseIdx + row * w + col;
                uint32_t b = a + 1;
                uint32_t c = a + w;
                uint32_t d = c + 1;
                out.indices.push_back(a); out.indices.push_back(b); out.indices.push_back(c);
                out.indices.push_back(c); out.indices.push_back(b); out.indices.push_back(d);
                out.triangle_count += 2;
            }
        }
    }

    return out;
}

static void heightGradient(float t, float* rgb) {
    t = std::max(0.0f, std::min(1.0f, t));
    if (t < 0.5f) {
        float s = t * 2.0f;
        rgb[0] = 0.1f*(1-s)+0.1f*s; rgb[1] = 0.2f*(1-s)+0.8f*s; rgb[2] = 0.8f*(1-s)+0.2f*s;
    } else {
        float s = (t-0.5f)*2.0f;
        rgb[0] = 0.1f*(1-s)+0.9f*s; rgb[1] = 0.8f*(1-s)+0.3f*s; rgb[2] = 0.2f*(1-s)+0.1f*s;
    }
}

// Official LU scene template colors (146 entries) — from the game client.
// Scene ID 0 = grey (default), IDs 1-145 = distinct colors for scene separation.
static void sceneIdToColor(uint8_t id, float* rgb) {
    static const float pal[][3] = {
        {0.502f,0.502f,0.502f},{1.0f,0.0f,0.0f},{0.0f,1.0f,0.0f},{0.0f,0.0f,1.0f},
        {1.0f,1.0f,0.0f},{1.0f,0.0f,1.0f},{0.0f,1.0f,1.0f},{0.502f,0.0f,1.0f},
        {1.0f,0.502f,0.0f},{1.0f,0.502f,0.502f},{0.502f,0.251f,0.0f},{0.502f,0.0f,0.251f},
        {0.0f,0.502f,0.251f},{0.251f,0.0f,0.502f},{0.875f,0.0f,0.251f},{0.251f,0.875f,0.502f},
        {1.0f,0.749f,0.0f},{1.0f,0.251f,0.063f},{0.251f,0.0f,0.875f},{0.749f,0.063f,0.063f},
        {0.063f,0.749f,0.063f},{1.0f,0.502f,1.0f},{0.937f,0.871f,0.804f},{0.804f,0.584f,0.459f},
        {0.992f,0.851f,0.710f},{0.471f,0.859f,0.886f},{0.529f,0.663f,0.420f},{1.0f,0.643f,0.455f},
        {0.980f,0.906f,0.710f},{0.624f,0.506f,0.439f},{0.992f,0.486f,0.431f},{0.0f,0.0f,0.0f},
        {0.675f,0.898f,0.933f},{0.122f,0.459f,0.996f},{0.635f,0.635f,0.816f},{0.4f,0.6f,0.8f},
        {0.051f,0.596f,0.729f},{0.451f,0.4f,0.741f},{0.871f,0.365f,0.514f},{0.796f,0.255f,0.329f},
        {0.706f,0.404f,0.302f},{1.0f,0.498f,0.286f},{0.918f,0.494f,0.365f},{0.690f,0.718f,0.776f},
        {1.0f,1.0f,0.6f},{0.110f,0.827f,0.635f},{1.0f,0.667f,0.8f},{0.867f,0.267f,0.573f},
        {0.114f,0.675f,0.839f},{0.737f,0.365f,0.345f},{0.867f,0.580f,0.459f},{0.604f,0.808f,0.922f},
        {1.0f,0.737f,0.851f},{0.992f,0.859f,0.427f},{0.169f,0.424f,0.769f},{0.937f,0.804f,0.722f},
        {0.431f,0.318f,0.376f},{0.808f,1.0f,0.114f},{0.427f,0.682f,0.506f},{0.765f,0.392f,0.773f},
        {0.8f,0.4f,0.4f},{0.906f,0.776f,0.592f},{0.988f,0.851f,0.459f},{0.659f,0.894f,0.627f},
        {0.584f,0.569f,0.549f},{0.110f,0.675f,0.471f},{0.067f,0.392f,0.706f},{0.941f,0.910f,0.569f},
        {1.0f,0.114f,0.808f},{0.698f,0.925f,0.365f},{0.365f,0.463f,0.796f},{0.792f,0.216f,0.404f},
        {0.231f,0.690f,0.561f},{0.988f,0.706f,0.835f},{1.0f,0.957f,0.310f},{1.0f,0.741f,0.533f},
        {0.965f,0.392f,0.686f},{0.667f,0.941f,0.820f},{0.804f,0.290f,0.298f},{0.929f,0.820f,0.612f},
        {0.592f,0.604f,0.667f},{0.784f,0.220f,0.353f},{0.937f,0.596f,0.667f},{0.992f,0.737f,0.706f},
        {0.102f,0.282f,0.463f},{0.188f,0.729f,0.561f},{0.773f,0.294f,0.549f},{0.098f,0.455f,0.824f},
        {0.729f,0.722f,0.424f},{1.0f,0.459f,0.220f},{1.0f,0.169f,0.169f},{0.973f,0.835f,0.408f},
        {0.902f,0.659f,0.843f},{0.255f,0.290f,0.298f},{1.0f,0.431f,0.290f},{0.110f,0.663f,0.788f},
        {1.0f,0.812f,0.671f},{0.773f,0.816f,0.902f},{0.992f,0.867f,0.902f},{0.082f,0.502f,0.471f},
        {0.988f,0.455f,0.992f},{0.969f,0.561f,0.655f},{0.557f,0.271f,0.522f},{0.455f,0.259f,0.784f},
        {0.616f,0.506f,0.729f},{1.0f,0.286f,0.424f},{0.839f,0.541f,0.349f},{0.443f,0.294f,0.137f},
        {1.0f,0.282f,0.816f},{0.933f,0.125f,0.302f},{1.0f,0.325f,0.286f},{0.753f,0.267f,0.561f},
        {0.122f,0.808f,0.796f},{0.471f,0.318f,0.663f},{1.0f,0.608f,0.667f},{0.988f,0.157f,0.278f},
        {0.463f,1.0f,0.478f},{0.624f,0.886f,0.749f},{0.647f,0.412f,0.310f},{0.541f,0.475f,0.365f},
        {0.271f,0.808f,0.635f},{0.804f,0.773f,0.761f},{0.502f,0.855f,0.922f},{0.925f,0.918f,0.745f},
        {1.0f,0.812f,0.282f},{0.992f,0.369f,0.325f},{0.980f,0.655f,0.424f},{0.094f,0.655f,0.710f},
        {0.922f,0.780f,0.875f},{0.988f,0.537f,0.675f},{0.859f,0.843f,0.824f},{0.871f,0.667f,0.533f},
        {0.467f,0.867f,0.906f},{1.0f,1.0f,0.4f},{0.573f,0.431f,0.682f},{0.196f,0.290f,0.698f},
        {0.969f,0.325f,0.580f},{1.0f,0.627f,0.537f},{0.561f,0.314f,0.616f},{1.0f,1.0f,1.0f},
        {0.635f,0.678f,0.816f},{0.988f,0.424f,0.522f},{0.804f,0.643f,0.871f},{0.988f,0.910f,0.514f},
        {0.773f,0.890f,0.518f},{1.0f,0.682f,0.259f},
    };
    const float* c = (id < 146) ? pal[id] : pal[0];
    rgb[0]=c[0]; rgb[1]=c[1]; rgb[2]=c[2];
}

TerrainVertexColors terrain_generate_colors(const TerrainFile& terrain, TerrainColorMode mode) {
    TerrainVertexColors out;

    // Compute global height range
    float hMin = 1e30f, hMax = -1e30f;
    for (const auto& chunk : terrain.chunks)
        for (float h : chunk.heightmap) { hMin = std::min(hMin, h); hMax = std::max(hMax, h); }
    float hRange = hMax - hMin;
    if (hRange < 0.01f) hRange = 1.0f;

    for (const auto& chunk : terrain.chunks) {
        if (chunk.heightmap.empty() || chunk.width <= 1 || chunk.height <= 1) continue;
        // Same vertex order as terrain_generate_mesh: heightmap index row * width + col.
        uint32_t w = chunk.width, h = chunk.height;

        for (uint32_t zi = 0; zi < h; ++zi) {
            for (uint32_t xi = 0; xi < w; ++xi) {
                uint32_t idx = zi * w + xi;
                float y = (idx < chunk.heightmap.size()) ? chunk.heightmap[idx] : 0.0f;
                float rgb[3] = {0.6f, 0.6f, 0.6f};

                switch (mode) {
                case TerrainColorMode::HeightGradient:
                    heightGradient((y - hMin) / hRange, rgb);
                    break;
                case TerrainColorMode::ColorMap:
                    if (!chunk.color_map.empty() && chunk.color_map_res > 0 && w > 1 && h > 1) {
                        float ci = (static_cast<float>(xi) / (w-1)) * (chunk.color_map_res-1);
                        float cj = (static_cast<float>(zi) / (h-1)) * (chunk.color_map_res-1);
                        uint32_t cu = std::min(static_cast<uint32_t>(ci), chunk.color_map_res-1);
                        uint32_t cv = std::min(static_cast<uint32_t>(cj), chunk.color_map_res-1);
                        uint32_t ti = (cu * chunk.color_map_res + cv) * 4;
                        if (ti + 3 < chunk.color_map.size()) {
                            rgb[0] = chunk.color_map[ti]/255.0f;
                            rgb[1] = chunk.color_map[ti+1]/255.0f;
                            rgb[2] = chunk.color_map[ti+2]/255.0f;
                        }
                    } else {
                        heightGradient((y - hMin) / hRange, rgb);
                    }
                    break;
                case TerrainColorMode::SceneMap:
                    if (!chunk.scene_map.empty() && chunk.color_map_res > 0 && w > 1 && h > 1) {
                        float ci = (static_cast<float>(xi) / (w-1)) * (chunk.color_map_res-1);
                        float cj = (static_cast<float>(zi) / (h-1)) * (chunk.color_map_res-1);
                        uint32_t cu = std::min(static_cast<uint32_t>(ci), chunk.color_map_res-1);
                        uint32_t cv = std::min(static_cast<uint32_t>(cj), chunk.color_map_res-1);
                        uint32_t si = cu * chunk.color_map_res + cv;
                        if (si < chunk.scene_map.size()) sceneIdToColor(chunk.scene_map[si], rgb);
                    }
                    break;
                case TerrainColorMode::TextureWeights:
                    if (!chunk.texture_map.empty() && chunk.tex_map_res > 0 && w > 1 && h > 1) {
                        float ci = (static_cast<float>(xi) / (w-1)) * (chunk.tex_map_res-1);
                        float cj = (static_cast<float>(zi) / (h-1)) * (chunk.tex_map_res-1);
                        uint32_t cu = std::min(static_cast<uint32_t>(ci), chunk.tex_map_res-1);
                        uint32_t cv = std::min(static_cast<uint32_t>(cj), chunk.tex_map_res-1);
                        uint32_t ti = (cu * chunk.tex_map_res + cv) * 4;
                        if (ti + 3 < chunk.texture_map.size()) {
                            rgb[0] = chunk.texture_map[ti]/255.0f;
                            rgb[1] = chunk.texture_map[ti+1]/255.0f;
                            rgb[2] = chunk.texture_map[ti+2]/255.0f;
                        }
                    } else {
                        heightGradient((y - hMin) / hRange, rgb);
                    }
                    break;
                }
                out.colors.push_back(rgb[0]); out.colors.push_back(rgb[1]); out.colors.push_back(rgb[2]);
            }
        }
    }

    return out;
}

} // namespace lu::assets
