#include "gamebryo/nif/nif_geometry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace lu::assets {

namespace {

struct Transform {
    Vec3 translation = {0, 0, 0};
    Quat rotation = {0, 0, 0, 1};
    float scale = 1.0f;
};

struct LodAssignment {
    uint32_t parent_block = 0;
    uint32_t level = 0;
    float near_distance = 0.0f;
    float far_distance = 0.0f;
    bool never_drawn = false;   // a child past the last range: no distance selects it
    Vec3 center;
};

Vec3 rotate_vec(const Quat& q, const Vec3& v) {
    Vec3 u{q.x, q.y, q.z};
    float s = q.w;

    Vec3 cross1{
        u.y * v.z - u.z * v.y,
        u.z * v.x - u.x * v.z,
        u.x * v.y - u.y * v.x
    };
    Vec3 cross2{
        u.y * cross1.z - u.z * cross1.y,
        u.z * cross1.x - u.x * cross1.z,
        u.x * cross1.y - u.y * cross1.x
    };

    return {
        v.x + 2.0f * (s * cross1.x + cross2.x),
        v.y + 2.0f * (s * cross1.y + cross2.y),
        v.z + 2.0f * (s * cross1.z + cross2.z)
    };
}

Vec3 transform_point(const Transform& t, const Vec3& v) {
    Vec3 scaled{v.x * t.scale, v.y * t.scale, v.z * t.scale};
    Vec3 rotated = rotate_vec(t.rotation, scaled);
    return {
        rotated.x + t.translation.x,
        rotated.y + t.translation.y,
        rotated.z + t.translation.z
    };
}

Quat multiply_quat(const Quat& a, const Quat& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

Quat normalize_quat(const Quat& q) {
    float len_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (len_sq <= 0.0f) return {0, 0, 0, 1};
    float inv_len = 1.0f / std::sqrt(len_sq);
    return {q.x * inv_len, q.y * inv_len, q.z * inv_len, q.w * inv_len};
}

Transform local_transform(const NifNode& node) {
    Transform transform;
    transform.translation = node.translation;
    transform.rotation = normalize_quat(node.rotation);
    transform.scale = node.scale;
    return transform;
}

Transform compose_transform(const Transform& parent, const Transform& child) {
    Transform out;
    out.translation = transform_point(parent, child.translation);
    out.rotation = normalize_quat(multiply_quat(parent.rotation, child.rotation));
    out.scale = parent.scale * child.scale;
    return out;
}

Transform compute_world_transform(
    const NifNode& node,
    const std::unordered_map<uint32_t, const NifNode*>& node_by_block,
    const std::unordered_map<uint32_t, uint32_t>& parent_by_block,
    std::unordered_map<uint32_t, Transform>& world_by_block,
    std::unordered_set<uint32_t>& visiting) {

    auto cached = world_by_block.find(node.block_index);
    if (cached != world_by_block.end()) return cached->second;

    Transform local = local_transform(node);
    if (!visiting.insert(node.block_index).second) {
        return local;
    }

    Transform world = local;
    auto parent_it = parent_by_block.find(node.block_index);
    if (parent_it != parent_by_block.end() && parent_it->second != node.block_index) {
        auto parent_node_it = node_by_block.find(parent_it->second);
        if (parent_node_it != node_by_block.end()) {
            Transform parent_world = compute_world_transform(
                *parent_node_it->second, node_by_block, parent_by_block, world_by_block, visiting);
            world = compose_transform(parent_world, local);
        }
    }

    visiting.erase(node.block_index);
    world_by_block[node.block_index] = world;
    return world;
}

NifRenderMaterial default_material() {
    NifRenderMaterial mat;
    mat.name = "Default";
    return mat;
}

template <typename T>
const T* find_by_block(const std::unordered_map<uint32_t, const T*>& by_block, int32_t block) {
    if (block < 0) return nullptr;
    auto it = by_block.find(static_cast<uint32_t>(block));
    return it == by_block.end() ? nullptr : it->second;
}

std::string texture_filename(
    const std::unordered_map<uint32_t, const NifTextureRef*>& textures,
    int32_t texture_ref) {
    const NifTextureRef* tex = find_by_block(textures, texture_ref);
    return tex && tex->use_external ? tex->filename : std::string{};
}

template <typename T>
struct ResolvedProperty {
    const T* value = nullptr;
    NifRenderPropertySource source;
};

template <typename T>
ResolvedProperty<T> property_on_node(
    const NifNode& node,
    const std::unordered_map<uint32_t, const T*>& properties,
    uint32_t inheritance_depth) {

    ResolvedProperty<T> result;
    uint32_t matches = 0;
    for (int32_t prop_ref : node.properties) {
        const T* value = find_by_block(properties, prop_ref);
        if (!value) continue;
        ++matches;
        if (!result.value) result.value = value;
    }
    if (result.value) {
        result.source.present = true;
        result.source.property_block = result.value->block_index;
        result.source.owner_node_block = node.block_index;
        result.source.inheritance_depth = inheritance_depth;
        result.source.duplicates_on_owner = matches > 0 ? matches - 1 : 0;
    }
    return result;
}

template <typename T>
ResolvedProperty<T> nearest_property(
    const NifNode& node,
    const std::unordered_map<uint32_t, const NifNode*>& node_by_block,
    const std::unordered_map<uint32_t, uint32_t>& parent_by_block,
    const std::unordered_map<uint32_t, const T*>& properties) {

    const NifNode* current = &node;
    uint32_t depth = 0;
    std::unordered_set<uint32_t> visited;
    while (current && visited.insert(current->block_index).second) {
        ResolvedProperty<T> result = property_on_node(*current, properties, depth);
        if (result.value) return result;

        auto parent_it = parent_by_block.find(current->block_index);
        if (parent_it == parent_by_block.end()) break;
        auto node_it = node_by_block.find(parent_it->second);
        if (node_it == node_by_block.end()) break;
        current = node_it->second;
        ++depth;
    }
    return {};
}

void populate_property_sources(
    NifRenderPropertySources& sources,
    const ResolvedProperty<NifMaterial>& material,
    const ResolvedProperty<NifTexturingProperty>& texturing,
    const ResolvedProperty<NifAlphaProperty>& alpha,
    const ResolvedProperty<NifVertexColorProperty>& vertex_color,
    const ResolvedProperty<NifZBufferProperty>& z_buffer,
    const ResolvedProperty<NifSpecularProperty>& specular,
    const ResolvedProperty<NifShadeProperty>& shade,
    const ResolvedProperty<NifStencilProperty>& stencil) {

    sources.material = material.source;
    sources.texturing = texturing.source;
    sources.alpha = alpha.source;
    sources.vertex_color = vertex_color.source;
    sources.z_buffer = z_buffer.source;
    sources.specular = specular.source;
    sources.shade = shade.source;
    sources.stencil = stencil.source;
}

NifRenderMaterial build_material_for_node(
    const NifNode& node,
    const std::unordered_map<uint32_t, const NifNode*>& node_by_block,
    const std::unordered_map<uint32_t, uint32_t>& parent_by_block,
    const std::unordered_map<uint32_t, const NifMaterial*>& materials,
    const std::unordered_map<uint32_t, const NifTexturingProperty*>& texturing_props,
    const std::unordered_map<uint32_t, const NifTextureRef*>& textures,
    const std::unordered_map<uint32_t, const NifAlphaProperty*>& alpha_props,
    const std::unordered_map<uint32_t, const NifVertexColorProperty*>& vertex_color_props,
    const std::unordered_map<uint32_t, const NifZBufferProperty*>& z_buffer_props,
    const std::unordered_map<uint32_t, const NifSpecularProperty*>& specular_props,
    const std::unordered_map<uint32_t, const NifShadeProperty*>& shade_props,
    const std::unordered_map<uint32_t, const NifStencilProperty*>& stencil_props) {

    NifRenderMaterial out = default_material();

    std::vector<std::pair<uint32_t, std::string>> ordered_source_textures;
    ordered_source_textures.reserve(textures.size());
    for (const auto& [block_index, texture] : textures) {
        if (texture && !texture->filename.empty()) {
            ordered_source_textures.emplace_back(block_index, texture->filename);
        }
    }
    std::sort(ordered_source_textures.begin(), ordered_source_textures.end());
    out.source_textures.reserve(ordered_source_textures.size());
    for (const auto& [_, filename] : ordered_source_textures) {
        out.source_textures.push_back(filename);
    }

    const auto direct_material = property_on_node(node, materials, 0);
    const auto direct_texturing = property_on_node(node, texturing_props, 0);
    const auto direct_alpha = property_on_node(node, alpha_props, 0);
    const auto direct_vertex_color = property_on_node(node, vertex_color_props, 0);
    const auto direct_z_buffer = property_on_node(node, z_buffer_props, 0);
    const auto direct_specular = property_on_node(node, specular_props, 0);
    const auto direct_shade = property_on_node(node, shade_props, 0);
    const auto direct_stencil = property_on_node(node, stencil_props, 0);
    populate_property_sources(
        out.direct_property_sources,
        direct_material, direct_texturing, direct_alpha, direct_vertex_color,
        direct_z_buffer, direct_specular, direct_shade, direct_stencil);

    // Preserve legacy visual behavior for now: active material/texture/alpha
    // fields still come only from the geometry node's direct properties.
    const NifMaterial* src_mat = direct_material.value;

    if (src_mat) {
        out.name = src_mat->name.empty() ? "NIF Material" : src_mat->name;
        out.ambient[0] = src_mat->ambient.x;
        out.ambient[1] = src_mat->ambient.y;
        out.ambient[2] = src_mat->ambient.z;
        out.diffuse[0] = src_mat->diffuse.x;
        out.diffuse[1] = src_mat->diffuse.y;
        out.diffuse[2] = src_mat->diffuse.z;
        out.diffuse[3] = src_mat->alpha;
        out.specular[0] = src_mat->specular.x;
        out.specular[1] = src_mat->specular.y;
        out.specular[2] = src_mat->specular.z;
        out.specular[3] = src_mat->glossiness;
        out.emissive[0] = src_mat->emissive.x;
        out.emissive[1] = src_mat->emissive.y;
        out.emissive[2] = src_mat->emissive.z;
    }

    const NifTexturingProperty* tex_prop = direct_texturing.value;

    if (tex_prop) {
        const NifTextureRef* diffuse_texture = find_by_block(
            textures, tex_prop->base_texture_source_ref);
        out.diffuse_texture = diffuse_texture && diffuse_texture->use_external
            ? diffuse_texture->filename
            : std::string{};
        if (diffuse_texture) {
            out.diffuse_texture_has_alpha_format = true;
            out.diffuse_texture_alpha_format = diffuse_texture->alpha_format;
        }
        out.diffuse_texture_has_clamp_mode = tex_prop->base_texture_has_clamp_mode;
        out.diffuse_texture_clamp_mode = tex_prop->base_texture_clamp_mode;
        out.diffuse_texture_transform = tex_prop->base_texture_transform;
        out.dark_texture = texture_filename(textures, tex_prop->dark_texture_source_ref);
        out.dark_texture_has_clamp_mode = tex_prop->dark_texture_has_clamp_mode;
        out.dark_texture_clamp_mode = tex_prop->dark_texture_clamp_mode;
        out.dark_texture_transform = tex_prop->dark_texture_transform;
        out.detail_texture = texture_filename(textures, tex_prop->detail_texture_source_ref);
        out.detail_texture_has_clamp_mode = tex_prop->detail_texture_has_clamp_mode;
        out.detail_texture_clamp_mode = tex_prop->detail_texture_clamp_mode;
        out.detail_texture_transform = tex_prop->detail_texture_transform;
        out.gloss_texture = texture_filename(textures, tex_prop->gloss_texture_source_ref);
        out.gloss_texture_has_clamp_mode = tex_prop->gloss_texture_has_clamp_mode;
        out.gloss_texture_clamp_mode = tex_prop->gloss_texture_clamp_mode;
        out.gloss_texture_transform = tex_prop->gloss_texture_transform;
        out.glow_texture = texture_filename(textures, tex_prop->glow_texture_source_ref);
        out.glow_texture_has_clamp_mode = tex_prop->glow_texture_has_clamp_mode;
        out.glow_texture_clamp_mode = tex_prop->glow_texture_clamp_mode;
        out.glow_texture_transform = tex_prop->glow_texture_transform;
        out.bump_texture = texture_filename(textures, tex_prop->bump_texture_source_ref);
        out.bump_texture_has_clamp_mode = tex_prop->bump_texture_has_clamp_mode;
        out.bump_texture_clamp_mode = tex_prop->bump_texture_clamp_mode;
        out.bump_texture_transform = tex_prop->bump_texture_transform;
        out.normal_texture = texture_filename(textures, tex_prop->normal_texture_source_ref);
        out.normal_texture_has_clamp_mode = tex_prop->normal_texture_has_clamp_mode;
        out.normal_texture_clamp_mode = tex_prop->normal_texture_clamp_mode;
        out.normal_texture_transform = tex_prop->normal_texture_transform;
        out.parallax_texture = texture_filename(textures, tex_prop->parallax_texture_source_ref);
        out.parallax_texture_has_clamp_mode = tex_prop->parallax_texture_has_clamp_mode;
        out.parallax_texture_clamp_mode = tex_prop->parallax_texture_clamp_mode;
        out.parallax_texture_transform = tex_prop->parallax_texture_transform;
        out.parallax_offset = tex_prop->parallax_offset;
        out.shader_textures.reserve(tex_prop->shader_textures.size());
        for (const auto& slot : tex_prop->shader_textures) {
            NifRenderShaderTexture render_slot;
            render_slot.texture = texture_filename(textures, slot.source_ref);
            render_slot.has_clamp_mode = slot.has_clamp_mode;
            render_slot.clamp_mode = slot.clamp_mode;
            render_slot.transform = slot.transform;
            render_slot.map_id = slot.map_id;
            out.shader_textures.push_back(std::move(render_slot));
        }
    }

    const NifAlphaProperty* alpha = direct_alpha.value;
    if (alpha) {
        // Keep alpha as parsed property data. Renderers may combine this with
        // texture format, material alpha, shader family, and pass policy.
        out.has_alpha_property = true;
        out.alpha_flags = alpha->flags;
        out.alpha_threshold = alpha->threshold;
    }

    const auto resolved_material = nearest_property(
        node, node_by_block, parent_by_block, materials);
    const auto resolved_texturing = nearest_property(
        node, node_by_block, parent_by_block, texturing_props);
    const auto resolved_alpha = nearest_property(
        node, node_by_block, parent_by_block, alpha_props);
    const auto resolved_vertex_color = nearest_property(
        node, node_by_block, parent_by_block, vertex_color_props);
    const auto resolved_z_buffer = nearest_property(
        node, node_by_block, parent_by_block, z_buffer_props);
    const auto resolved_specular = nearest_property(
        node, node_by_block, parent_by_block, specular_props);
    const auto resolved_shade = nearest_property(
        node, node_by_block, parent_by_block, shade_props);
    const auto resolved_stencil = nearest_property(
        node, node_by_block, parent_by_block, stencil_props);
    populate_property_sources(
        out.resolved_state.sources,
        resolved_material, resolved_texturing, resolved_alpha, resolved_vertex_color,
        resolved_z_buffer, resolved_specular, resolved_shade, resolved_stencil);

    if (resolved_alpha.value) {
        out.resolved_state.has_alpha = true;
        out.resolved_state.alpha_flags = resolved_alpha.value->flags;
        out.resolved_state.alpha_threshold = resolved_alpha.value->threshold;
    }
    if (resolved_vertex_color.value) {
        out.resolved_state.has_vertex_color = true;
        out.resolved_state.vertex_color_flags = resolved_vertex_color.value->flags;
    }
    if (resolved_z_buffer.value) {
        out.resolved_state.has_z_buffer = true;
        out.resolved_state.z_buffer_flags = resolved_z_buffer.value->flags;
    }
    if (resolved_specular.value) {
        out.resolved_state.has_specular = true;
        out.resolved_state.specular_flags = resolved_specular.value->flags;
    }
    if (resolved_shade.value) {
        out.resolved_state.has_shade = true;
        out.resolved_state.shade_flags = resolved_shade.value->flags;
    }
    if (resolved_stencil.value) {
        out.resolved_state.has_stencil = true;
        out.resolved_state.stencil_flags = resolved_stencil.value->flags;
        out.resolved_state.stencil_ref = resolved_stencil.value->stencil_ref;
        out.resolved_state.stencil_mask = resolved_stencil.value->stencil_mask;
    }

    const NifNode* current = &node;
    uint32_t sort_depth = 0;
    std::unordered_set<uint32_t> sort_visited;
    while (current && sort_visited.insert(current->block_index).second) {
        if (current->type_name == "NiSortAdjustNode" && current->has_sorting_mode) {
            out.resolved_state.has_sort_adjust = true;
            out.resolved_state.sort_adjust_node_block = current->block_index;
            out.resolved_state.sort_adjust_inheritance_depth = sort_depth;
            out.resolved_state.sorting_mode = current->sorting_mode;
            break;
        }
        auto parent_it = parent_by_block.find(current->block_index);
        if (parent_it == parent_by_block.end()) break;
        auto node_it = node_by_block.find(parent_it->second);
        if (node_it == node_by_block.end()) break;
        current = node_it->second;
        ++sort_depth;
    }

    return out;
}

void assign_lod_to_descendants(
    uint32_t block,
    const LodAssignment& assignment,
    const std::unordered_map<uint32_t, const NifNode*>& node_by_block,
    std::unordered_map<uint32_t, LodAssignment>& lod_by_node,
    std::unordered_set<uint32_t>& visiting) {

    if (!visiting.insert(block).second) return;

    auto node_it = node_by_block.find(block);
    if (node_it == node_by_block.end()) {
        visiting.erase(block);
        return;
    }

    lod_by_node[block] = assignment;
    for (int32_t child_ref : node_it->second->children) {
        if (child_ref < 0) continue;
        assign_lod_to_descendants(
            static_cast<uint32_t>(child_ref), assignment, node_by_block, lod_by_node, visiting);
    }

    visiting.erase(block);
}

void populate_skinning(
    const NifNode& node,
    size_t vertex_count,
    const std::unordered_map<uint32_t, const NifNode*>& node_by_block,
    const std::unordered_map<uint32_t, const NifSkinInstance*>& skin_instances,
    const std::unordered_map<uint32_t, const NifSkinData*>& skin_data,
    const std::unordered_map<uint32_t, const NifSkinPartition*>& skin_partitions,
    NifRenderMesh& out) {

    const NifSkinInstance* skin = find_by_block(skin_instances, node.skin_instance_ref);
    if (!skin) return;

    const NifSkinData* data = find_by_block(skin_data, skin->data_ref);
    if (!data) return;

    out.is_skinned = true;
    out.skin_instance_block = skin->block_index;
    out.skeleton_root_block = skin->skeleton_root_ref;
    out.skin_bone_node_blocks = skin->bone_refs;
    out.skin_bone_names.reserve(skin->bone_refs.size());
    for (int32_t bone_ref : skin->bone_refs) {
        std::string name;
        if (bone_ref >= 0) {
            auto bone_it = node_by_block.find(static_cast<uint32_t>(bone_ref));
            if (bone_it != node_by_block.end()) name = bone_it->second->name;
        }
        out.skin_bone_names.push_back(std::move(name));
    }

    out.vertex_influences.resize(vertex_count);
    const size_t bone_count = std::min(skin->bone_refs.size(), data->bones.size());
    for (size_t bone_index = 0; bone_index < bone_count; ++bone_index) {
        const NifSkinBoneData& bone = data->bones[bone_index];
        for (const NifSkinWeight& weight : bone.weights) {
            if (weight.vertex_index >= vertex_count || weight.weight <= 0.0f) continue;
            out.vertex_influences[weight.vertex_index].push_back({
                static_cast<uint16_t>(bone_index),
                weight.weight
            });
        }
    }

    for (auto& influences : out.vertex_influences) {
        std::sort(influences.begin(), influences.end(),
            [](const NifRenderSkinInfluence& a, const NifRenderSkinInfluence& b) {
                return a.weight > b.weight;
            });
    }

    if (!data->has_vertex_weights) {
        const NifSkinPartition* skin_partition =
            find_by_block(skin_partitions, skin->skin_partition_ref);
        if (skin_partition) {
            for (const NifSkinPartitionBlock& partition : skin_partition->partitions) {
                if (!partition.has_vertex_weights || !partition.has_bone_indices) continue;
                const size_t weights_per_vertex = partition.num_weights_per_vertex;
                for (size_t partition_vertex = 0;
                     partition_vertex < partition.num_vertices;
                     ++partition_vertex) {
                    const size_t geometry_vertex = partition.has_vertex_map
                        ? partition.vertex_map[partition_vertex]
                        : partition_vertex;
                    if (geometry_vertex >= out.vertex_influences.size()) continue;
                    for (size_t slot = 0; slot < weights_per_vertex; ++slot) {
                        const size_t value_index = partition_vertex * weights_per_vertex + slot;
                        if (value_index >= partition.vertex_weights.size() ||
                            value_index >= partition.bone_indices.size()) continue;
                        const float weight = partition.vertex_weights[value_index];
                        const uint8_t local_bone = partition.bone_indices[value_index];
                        if (weight <= 0.0f || local_bone >= partition.bones.size()) continue;
                        const uint16_t bone_index = partition.bones[local_bone];
                        auto& influences = out.vertex_influences[geometry_vertex];
                        auto existing = std::find_if(
                            influences.begin(), influences.end(),
                            [&](const NifRenderSkinInfluence& influence) {
                                return influence.bone_index == bone_index;
                            });
                        if (existing == influences.end()) {
                            influences.push_back({bone_index, weight});
                        } else {
                            existing->weight = std::max(existing->weight, weight);
                        }
                    }
                }
            }
            for (auto& influences : out.vertex_influences) {
                std::sort(influences.begin(), influences.end(),
                    [](const NifRenderSkinInfluence& a, const NifRenderSkinInfluence& b) {
                        return a.weight > b.weight;
                    });
            }
        }
    }
}

} // namespace

NifExtractionResult extractNifGeometry(const NifFile& nif,
                                        float pos_x, float pos_y, float pos_z,
                                        float scale) {
    NifExtractionResult result;
    NifRenderExtractionResult render = extractNifRenderGeometry(nif);

    for (NifRenderMesh& mesh : render.meshes) {
        NifExtractedMesh em;
        em.vertices.reserve(mesh.vertices.size() * 3);
        em.normals.reserve(mesh.vertices.size() * 3);
        em.uvs.reserve(mesh.vertices.size() * 2);
        for (const NifRenderVertex& v : mesh.vertices) {
            em.vertices.push_back(v.position[0] * scale + pos_x);
            em.vertices.push_back(v.position[1] * scale + pos_y);
            em.vertices.push_back(v.position[2] * scale + pos_z);
            em.normals.insert(em.normals.end(), v.normal, v.normal + 3);
            em.uvs.insert(em.uvs.end(), v.uv, v.uv + 2);
        }
        em.indices = std::move(mesh.indices);
        em.name = std::move(mesh.name);
        em.lod_level = mesh.lod_level;
        em.lod_never_drawn = mesh.lod_never_drawn;
        em.block_index = mesh.source_mesh_block;
        em.node_block = mesh.source_node_block;

        result.total_vertices += static_cast<uint32_t>(mesh.vertices.size());
        result.total_triangles += static_cast<uint32_t>(em.indices.size() / 3);
        result.meshes.push_back(std::move(em));
    }
    return result;
}

NifRenderExtractionResult extractNifRenderGeometry(const NifFile& nif) {
    NifRenderExtractionResult result;

    // Build block-index maps once so property and data refs can be resolved
    // without changing the parsed NIF model or duplicating lookup loops in each
    // viewer/importer.
    std::unordered_map<uint32_t, const NifNode*> node_by_block;
    for (const auto& node : nif.nodes) {
        node_by_block[node.block_index] = &node;
    }

    std::unordered_map<uint32_t, uint32_t> parent_by_block;
    std::unordered_set<uint32_t> multiple_parent_blocks;
    for (const auto& node : nif.nodes) {
        for (int32_t child_ref : node.children) {
            if (child_ref < 0) continue;
            uint32_t child_block = static_cast<uint32_t>(child_ref);
            if (node_by_block.find(child_block) == node_by_block.end()) continue;
            auto existing = parent_by_block.find(child_block);
            if (existing == parent_by_block.end()) {
                parent_by_block.emplace(child_block, node.block_index);
            } else if (existing->second != node.block_index) {
                multiple_parent_blocks.insert(child_block);
            }
        }
    }

    std::unordered_map<uint32_t, const NifMesh*> mesh_by_block;
    for (const auto& mesh : nif.meshes) {
        mesh_by_block[mesh.block_index] = &mesh;
    }

    std::unordered_map<uint32_t, const NifMaterial*> material_by_block;
    for (const auto& material : nif.materials) {
        material_by_block[material.block_index] = &material;
    }

    std::unordered_map<uint32_t, const NifTexturingProperty*> texturing_by_block;
    for (const auto& prop : nif.texturing_properties) {
        texturing_by_block[prop.block_index] = &prop;
    }

    std::unordered_map<uint32_t, const NifTextureRef*> texture_by_block;
    for (const auto& tex : nif.textures) {
        texture_by_block[tex.block_index] = &tex;
    }

    std::unordered_map<uint32_t, const NifAlphaProperty*> alpha_by_block;
    for (const auto& alpha : nif.alpha_properties) {
        alpha_by_block[alpha.block_index] = &alpha;
    }

    std::unordered_map<uint32_t, const NifVertexColorProperty*> vertex_color_by_block;
    for (const auto& prop : nif.vertex_color_properties) {
        vertex_color_by_block[prop.block_index] = &prop;
    }

    std::unordered_map<uint32_t, const NifZBufferProperty*> z_buffer_by_block;
    for (const auto& prop : nif.z_buffer_properties) {
        z_buffer_by_block[prop.block_index] = &prop;
    }

    std::unordered_map<uint32_t, const NifSpecularProperty*> specular_by_block;
    for (const auto& prop : nif.specular_properties) {
        specular_by_block[prop.block_index] = &prop;
    }

    std::unordered_map<uint32_t, const NifShadeProperty*> shade_by_block;
    for (const auto& prop : nif.shade_properties) {
        shade_by_block[prop.block_index] = &prop;
    }

    std::unordered_map<uint32_t, const NifStencilProperty*> stencil_by_block;
    for (const auto& prop : nif.stencil_properties) {
        stencil_by_block[prop.block_index] = &prop;
    }

    std::unordered_map<uint32_t, const NifRangeLODData*> range_lod_by_block;
    for (const auto& range_data : nif.range_lod_data) {
        range_lod_by_block[range_data.block_index] = &range_data;
    }

    std::unordered_map<uint32_t, const NifSkinInstance*> skin_instance_by_block;
    for (const auto& skin : nif.skin_instances) {
        skin_instance_by_block[skin.block_index] = &skin;
    }

    std::unordered_map<uint32_t, const NifSkinData*> skin_data_by_block;
    for (const auto& skin : nif.skin_data) {
        skin_data_by_block[skin.block_index] = &skin;
    }
    std::unordered_map<uint32_t, const NifSkinPartition*> skin_partition_by_block;
    for (const auto& skin : nif.skin_partitions) {
        skin_partition_by_block[skin.block_index] = &skin;
    }

    std::unordered_map<uint32_t, Transform> world_by_block;
    std::unordered_map<uint32_t, LodAssignment> lod_by_node;

    for (const auto& lod_node : nif.nodes) {
        if (lod_node.type_name != "NiLODNode") continue;

        const NifRangeLODData* range_data = find_by_block(range_lod_by_block, lod_node.lod_data_ref);
        const auto& ranges = range_data ? range_data->ranges : lod_node.lod_ranges;
        if (ranges.empty()) continue;

        Vec3 center = range_data ? range_data->center : lod_node.lod_center;
        std::unordered_set<uint32_t> visiting_transform;
        Transform lod_world = compute_world_transform(
            lod_node, node_by_block, parent_by_block, world_by_block, visiting_transform);
        Vec3 world_center = transform_point(lod_world, center);

        for (size_t level = 0; level < lod_node.children.size(); ++level) {
            int32_t child_ref = lod_node.children[level];
            if (child_ref < 0) continue;

            LodAssignment assignment;
            assignment.parent_block = lod_node.block_index;
            assignment.level = static_cast<uint32_t>(level);
            assignment.never_drawn = level >= ranges.size();
            if (!assignment.never_drawn) {
                assignment.near_distance = ranges[level].first;
                assignment.far_distance = ranges[level].second;
            }
            assignment.center = world_center;

            std::unordered_set<uint32_t> visiting_lod;
            assign_lod_to_descendants(
                static_cast<uint32_t>(child_ref), assignment, node_by_block, lod_by_node, visiting_lod);
        }
    }

    for (const auto& node : nif.nodes) {
        // A renderable mesh is defined by a scene node referencing geometry.
        // Loose geometry blocks are skipped on purpose; rendering them would
        // mask missing/broken node refs and lose authored transforms/properties.
        if (node.data_ref < 0) continue;
        auto mesh_it = mesh_by_block.find(static_cast<uint32_t>(node.data_ref));
        if (mesh_it == mesh_by_block.end()) continue;

        const NifMesh& src = *mesh_it->second;
        if (src.vertices.empty() || src.triangles.empty()) continue;

        std::unordered_set<uint32_t> visiting;
        Transform transform = compute_world_transform(
            node, node_by_block, parent_by_block, world_by_block, visiting);

        NifRenderMesh out;
        out.name = node.name.empty() ? "NIF Mesh" : node.name;
        out.source_mesh_block = src.block_index;
        out.source_node_block = node.block_index;
        const NifNode* chain_node = &node;
        std::unordered_set<uint32_t> chain_visited;
        while (chain_node) {
            if (!chain_visited.insert(chain_node->block_index).second) {
                out.parent_cycle_detected = true;
                break;
            }
            out.source_node_chain.push_back({
                chain_node->block_index,
                chain_node->name,
                chain_node->type_name
            });
            if (multiple_parent_blocks.count(chain_node->block_index) != 0) {
                out.multiple_parents_detected = true;
            }
            auto parent_it = parent_by_block.find(chain_node->block_index);
            if (parent_it == parent_by_block.end()) break;
            auto parent_node_it = node_by_block.find(parent_it->second);
            if (parent_node_it == node_by_block.end()) break;
            chain_node = parent_node_it->second;
        }
        out.has_vertex_colors = src.has_vertex_colors;
        auto lod_it = lod_by_node.find(node.block_index);
        if (lod_it != lod_by_node.end()) {
            out.has_lod_range = !lod_it->second.never_drawn;
            out.lod_never_drawn = lod_it->second.never_drawn;
            out.lod_parent_block = lod_it->second.parent_block;
            out.lod_level = lod_it->second.level;
            out.lod_near = lod_it->second.near_distance;
            out.lod_far = lod_it->second.far_distance;
            out.lod_center[0] = lod_it->second.center.x;
            out.lod_center[1] = lod_it->second.center.y;
            out.lod_center[2] = lod_it->second.center.z;
        }
        out.material = build_material_for_node(
            node, node_by_block, parent_by_block,
            material_by_block, texturing_by_block, texture_by_block, alpha_by_block,
            vertex_color_by_block, z_buffer_by_block, specular_by_block,
            shade_by_block, stencil_by_block);
        populate_skinning(
            node, src.vertices.size(), node_by_block, skin_instance_by_block,
            skin_data_by_block, skin_partition_by_block, out);

        out.vertices.reserve(src.vertices.size());
        for (size_t vertex_index = 0; vertex_index < src.vertices.size(); ++vertex_index) {
            const auto& v = src.vertices[vertex_index];
            NifRenderVertex rv;
            Vec3 p = transform_point(transform, v.position);
            Vec3 n = rotate_vec(transform.rotation, v.normal);

            rv.position[0] = p.x;
            rv.position[1] = p.y;
            rv.position[2] = p.z;
            rv.normal[0] = n.x;
            rv.normal[1] = n.y;
            rv.normal[2] = n.z;
            Vec3 tangent = rotate_vec(transform.rotation, v.tangent);
            Vec3 bitangent = rotate_vec(transform.rotation, v.bitangent);
            rv.tangent[0] = tangent.x;
            rv.tangent[1] = tangent.y;
            rv.tangent[2] = tangent.z;
            rv.bitangent[0] = bitangent.x;
            rv.bitangent[1] = bitangent.y;
            rv.bitangent[2] = bitangent.z;
            rv.uv[0] = v.u;
            rv.uv[1] = v.v;
            if (!src.extra_uv_sets.empty() && vertex_index < src.extra_uv_sets[0].size()) {
                rv.uv2[0] = src.extra_uv_sets[0][vertex_index].u;
                rv.uv2[1] = src.extra_uv_sets[0][vertex_index].v;
            } else {
                rv.uv2[0] = v.u;
                rv.uv2[1] = v.v;
            }
            rv.color[0] = v.r;
            rv.color[1] = v.g;
            rv.color[2] = v.b;
            rv.color[3] = v.a;
            out.vertices.push_back(rv);
        }

        out.indices.reserve(src.triangles.size() * 3);
        for (const auto& tri : src.triangles) {
            if (tri.a < src.vertices.size() && tri.b < src.vertices.size() &&
                tri.c < src.vertices.size()) {
                out.indices.push_back(tri.a);
                out.indices.push_back(tri.b);
                out.indices.push_back(tri.c);
            }
        }

        result.total_vertices += static_cast<uint32_t>(out.vertices.size());
        result.total_triangles += static_cast<uint32_t>(out.indices.size() / 3);
        result.meshes.push_back(std::move(out));
    }

    return result;
}

} // namespace lu::assets
