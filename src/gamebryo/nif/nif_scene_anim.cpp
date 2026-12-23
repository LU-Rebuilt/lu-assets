#include "gamebryo/nif/nif_scene_anim.h"

#include "gamebryo/nif/nif_anim.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace lu::assets {

namespace {

constexpr float kUnset = -3.4e38f;  // a channel without a value holds -FLT_MAX

float number(const NifObject& o, const char* name) {
    const NifValue* v = o.find(name);
    return v ? (v->is_int() ? static_cast<float>(v->as_int()) : v->as_float()) : 0.0f;
}
int64_t whole(const NifObject& o, const char* name, int64_t missing = -1) {
    const NifValue* v = o.find(name);
    return v && v->is_int() ? v->as_int() : missing;
}
const NifValue* field(const NifValue::Fields& fields, const char* name) {
    for (const auto& f : fields) if (f.name == name) return &f.value;
    return nullptr;
}
const NifObject* object(const NifFile& nif, int64_t block) {
    return block >= 0 && block < static_cast<int64_t>(nif.objects.size()) ? &nif.objects[static_cast<size_t>(block)] : nullptr;
}

std::optional<float> set_value(float v) { return v <= kUnset ? std::nullopt : std::optional(v); }

using Matrix = std::array<float, 16>;  // column by column
Matrix matrix(const Vec3& t, Quat q, float s) {
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n > 0) q = {q.x / n, q.y / n, q.z / n, q.w / n};
    else q = {0, 0, 0, 1};
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    return {s * (1 - 2 * (y * y + z * z)), s * 2 * (x * y + z * w), s * 2 * (x * z - y * w), 0,
            s * 2 * (x * y - z * w), s * (1 - 2 * (x * x + z * z)), s * 2 * (y * z + x * w), 0,
            s * 2 * (x * z + y * w), s * 2 * (y * z - x * w), s * (1 - 2 * (x * x + y * y)), 0,
            t.x, t.y, t.z, 1};
}
Matrix operator*(const Matrix& a, const Matrix& b) {  // b first
    Matrix m{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t r = 0; r < 4; ++r)
            for (size_t k = 0; k < 4; ++k) m[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
    return m;
}

// A KeyGroup of floats or vectors
template <class Key, class Take>
uint32_t read_keys(const NifObject& data, size_t width, std::vector<Key>& out, Take take) {
    const NifValue* group = data.find("Data");
    if (!group) return 0;
    const auto& fields = group->fields();
    const NifValue* type = field(fields, "Interpolation");
    const NifValue* keys = field(fields, "Keys");
    if (!type || !keys) return 0;
    const auto kind = static_cast<uint32_t>(type->as_int());
    const size_t stride = 1 + width + (kind == 2 ? 2 * width : kind == 3 ? 3 : 0);
    const auto& f = keys->floats();
    for (size_t at = 0; at + stride <= f.size(); at += stride) {
        Key k{};
        k.time = f[at];
        k.value = take(&f[at + 1]);
        if (kind == 2) {
            k.in_tangent = take(&f[at + 1 + width]);
            k.out_tangent = take(&f[at + 1 + 2 * width]);
        }
        out.push_back(k);
    }
    return kind;
}

} // namespace

float NifControllerClock::length() const {
    return stop > start && frequency != 0 ? (stop - start) / std::abs(frequency) : 0.0f;
}

float NifControllerClock::key_time(float seconds) const {
    float t = seconds * frequency + phase;
    const float span = stop - start;
    if (span == 0) {
        t = start;
    } else if (cycle() == Cycle::Loop) {
        t = std::fmod(t - start, span) + start;
        if (t < start) t += span;
    } else if (cycle() == Cycle::Reverse) {
        t = std::fmod(t, 2 * span);
        if (t < 0) t += 2 * span;
        if (t > span) t = 2 * span - t;
        t += start;
    }
    if (t > stop) t = stop;
    else if (t < start) t = start;
    return backwards() ? stop - (t - start) : t;
}

std::string NifScenePlayer::kind_of(const Track& t) {
    switch (t.sets) {
        case Track::Sets::Transform: return "transform";
        case Track::Sets::Visibility: return "visibility";
        case Track::Sets::Color: return "material color";
        case Track::Sets::Alpha: return "transparency";
        case Track::Sets::Texture: break;
    }
    return "texture";
}

bool NifScenePlayer::read(Track& t, const std::string& type, const NifFile& nif, int64_t block) {
    const NifObject* interpolator = object(nif, block);
    if (!interpolator) return false;
    const NifObject* data = object(nif, whole(*interpolator, "Data"));
    if (type == "NiTransformController" && interpolator->type == "NiTransformInterpolator") {
        t.sets = Track::Sets::Transform;
        for (const auto& i : nif.transform_interpolators) {
            if (i.block_index != static_cast<uint32_t>(block)) continue;
            if (i.translation.x > kUnset) t.translation = i.translation;
            if (i.rotation.w > kUnset) t.rotation = i.rotation;
            t.scale = set_value(i.scale);
            for (const auto& d : nif.transform_data)
                if (static_cast<int32_t>(d.block_index) == i.data_ref) t.transform = d;
        }
    } else if (type == "NiVisController" && interpolator->type == "NiBoolInterpolator") {
        t.sets = Track::Sets::Visibility;
        const int64_t v = whole(*interpolator, "Value", 2);
        if (v == 0 || v == 1) t.scale = static_cast<float>(v);  // 2: not set
        if (data)
            if (const NifValue* group = data->find("Data"))
                if (const NifValue* keys = field(group->fields(), "Keys"))
                    for (const NifValue& k : keys->list()) {
                        NifKeyFloat f{};
                        f.time = field(k.fields(), "Time")->as_float();
                        f.value = static_cast<float>(field(k.fields(), "Value")->as_int());
                        t.floats.push_back(f);
                    }
        t.key_type = 5;  // the value of a key holds until the next one
    } else if (type == "NiMaterialColorController" && interpolator->type == "NiPoint3Interpolator") {
        t.sets = Track::Sets::Color;
        if (const NifValue* v = interpolator->find("Value")) {
            const auto& f = v->floats();
            if (f.size() == 3 && f[0] > kUnset) t.translation = Vec3{f[0], f[1], f[2]};
        }
        if (data) t.key_type = read_keys(*data, 3, t.vectors, [](const float* f) { return Vec3{f[0], f[1], f[2]}; });
    } else if ((type == "NiAlphaController" || type == "NiTextureTransformController") && interpolator->type == "NiFloatInterpolator") {
        t.sets = type == "NiAlphaController" ? Track::Sets::Alpha : Track::Sets::Texture;
        t.scale = set_value(number(*interpolator, "Value"));
        if (data) t.key_type = read_keys(*data, 1, t.floats, [](const float* f) { return *f; });
    } else {
        return false;
    }
    return true;
}

NifScenePlayer::NifScenePlayer(const NifFile& nif) : nodes_(nif.nodes), materials_(nif.materials) {
    for (const auto& p : nif.texturing_properties) texturing_.insert(p.block_index);
    for (size_t i = 0; i < nodes_.size(); ++i) node_at_[nodes_[i].block_index] = i;
    for (const auto& n : nodes_)
        for (int32_t c : n.children)
            if (c >= 0 && node_at_.count(static_cast<uint32_t>(c))) parent_.emplace(static_cast<uint32_t>(c), n.block_index);

    // In the order of each chain: a later controller of the same value wins.
    std::set<int64_t> not_first;
    auto is_controller = [](const NifObject& o) { return o.find("Next Controller") && o.find("Frequency"); };
    for (const auto& o : nif.objects) if (is_controller(o)) not_first.insert(whole(o, "Next Controller"));
    std::vector<const NifObject*> controllers;
    for (size_t i = 0; i < nif.objects.size(); ++i) {
        if (!is_controller(nif.objects[i]) || not_first.count(static_cast<int64_t>(i))) continue;
        size_t steps = 0;
        for (const NifObject* o = &nif.objects[i]; o && is_controller(*o) && steps++ < nif.objects.size(); o = object(nif, whole(*o, "Next Controller")))
            controllers.push_back(o);
    }
    for (const NifObject* o : controllers) {
        Track t;
        t.clock.flags = static_cast<uint16_t>(whole(*o, "Flags", 0));
        t.clock.frequency = number(*o, "Frequency");
        t.clock.phase = number(*o, "Phase");
        t.clock.start = number(*o, "Start Time");
        t.clock.stop = number(*o, "Stop Time");
        const int64_t target = whole(*o, "Target"), interpolator = whole(*o, "Interpolator");
        const NifObject* on = object(nif, target);
        if (!t.clock.runs() || !on || !object(nif, interpolator)) continue;
        t.target = static_cast<uint32_t>(target);
        t.which = static_cast<int>(o->type == "NiMaterialColorController" ? whole(*o, "Target Color", 0) & 7 : whole(*o, "Operation", 0));
        t.slot = static_cast<uint32_t>(whole(*o, "Texture Slot", 0));
        t.shader_map = whole(*o, "Shader Map", 0) != 0;
        if (!read(t, o->type, nif, interpolator)) {
            left_out_.push_back(o->type + " on " + on->type);
            continue;
        }
        ++kinds_[kind_of(t)];
        if (t.moves()) length_ = std::max(length_, t.clock.length());
        tracks_.push_back(std::move(t));
    }
}

void NifScenePlayer::stop() {
    sequence_.clear();
    sequence_length_ = 0;
}

std::vector<std::string> NifScenePlayer::play(const NifFile& kf, size_t index) {
    if (index >= kf.sequences.size()) throw NifError("the .kf file has no sequence " + std::to_string(index));
    stop();
    const NifControllerSequence& s = kf.sequences[index];
    // The first node of a name, from the root down
    std::map<std::string, uint32_t> by_name;
    std::set<uint32_t> seen;
    auto name = [&](const auto& self, const NifNode& n) -> void {
        if (!seen.insert(n.block_index).second) return;
        by_name.emplace(n.name, n.block_index);
        for (int32_t c : n.children)
            if (const auto at = node_at_.find(static_cast<uint32_t>(c)); c >= 0 && at != node_at_.end()) self(self, nodes_[at->second]);
    };
    for (const auto& n : nodes_) if (!parent_.count(n.block_index)) name(name, n);
    std::set<uint32_t> materials;
    for (const auto& m : materials_) materials.insert(m.block_index);

    std::vector<std::string> missing;
    for (const auto& c : s.controlled_blocks) {
        const auto node = by_name.find(c.node_name);
        if (node == by_name.end()) {
            if (std::find(missing.begin(), missing.end(), c.node_name) == missing.end()) missing.push_back(c.node_name);
            continue;
        }
        Track t;
        // NiControllerSequence::ComputeScaledTime 0x011ba5a0 knows two ways: again from the start, or stay at the end
        t.clock = {static_cast<uint16_t>(0x08 | (s.cycle_type == 0 ? 0 : 4)), s.frequency, s.start_time, s.start_time, s.stop_time};
        t.target = node->second;
        if (!read(t, c.controller_type, kf, c.interpolator_ref)) continue;
        if (t.sets == Track::Sets::Color || t.sets == Track::Sets::Alpha || t.sets == Track::Sets::Texture) {
            // On the node's own property. The ID says which part of it (GetCtlrID of the controllers).
            const std::set<uint32_t>& properties = t.sets == Track::Sets::Texture ? texturing_ : materials;
            const auto& of_node = nodes_[node_at_.at(node->second)].properties;
            const auto p = std::find_if(of_node.begin(), of_node.end(), [&](int32_t r) { return r >= 0 && properties.count(static_cast<uint32_t>(r)); });
            if (p == of_node.end()) continue;
            t.target = static_cast<uint32_t>(*p);
            const std::string& id = c.controller_id;
            if (t.sets == Track::Sets::Color) {
                static const std::map<std::string, int> colors = {{"AMB", 0}, {"DIFF", 1}, {"SPEC", 2}, {"SELF_ILLUM", 3}};
                const auto which = colors.find(id);
                if (which == colors.end()) continue;
                t.which = which->second;
            } else if (t.sets == Track::Sets::Texture) {  // "0-1-TT_TRANSLATE_U": not a shader map, slot 1
                static const std::map<std::string, int> operations = {
                    {"TT_TRANSLATE_U", 0}, {"TT_TRANSLATE_V", 1}, {"TT_ROTATE", 2}, {"TT_SCALE_U", 3}, {"TT_SCALE_V", 4}};
                const size_t first = id.find('-'), second = first == id.npos ? id.npos : id.find('-', first + 1);
                if (second == id.npos) continue;
                const auto which = operations.find(id.substr(second + 1));
                if (which == operations.end()) continue;
                t.shader_map = id.substr(0, first) != "0";
                t.slot = static_cast<uint32_t>(std::strtoul(id.c_str() + first + 1, nullptr, 10));
                t.which = which->second;
            }
        }
        sequence_.push_back(std::move(t));
    }
    if (s.stop_time > s.start_time && s.frequency != 0) sequence_length_ = (s.stop_time - s.start_time) / std::abs(s.frequency);
    return missing;
}

NifPose NifScenePlayer::at(float seconds) const {
    std::map<uint32_t, Matrix> local;
    std::map<uint32_t, bool> hidden;
    std::map<uint32_t, NifMaterial> materials;
    std::map<uint32_t, std::vector<NifGeometryState::Texture>> textures;  // by texturing property
    for (const auto& m : materials_) materials.emplace(m.block_index, m);

    std::set<uint32_t> moving;  // materials
    auto apply = [&](const Track& t) {
        const float time = t.clock.key_time(seconds);
        auto one = [&]() -> std::optional<float> {
            if (t.floats.empty()) return t.scale;
            return nif_sample_float_keys(t.floats, t.key_type, time, 0);
        };
        switch (t.sets) {
            case Track::Sets::Transform: {
                const auto at = node_at_.find(t.target);
                if (at == node_at_.end()) break;
                const NifNode& n = nodes_[at->second];
                Vec3 move = t.translation.value_or(n.translation);
                Quat turn = t.rotation.value_or(n.rotation);
                float scale = t.scale.value_or(n.scale);
                if (t.transform) {
                    move = nif_sample_translation(*t.transform, time, move);
                    turn = nif_sample_rotation(*t.transform, time, turn);
                    scale = nif_sample_scale(*t.transform, time, scale);
                }
                local[t.target] = matrix(move, turn, scale);
                break;
            }
            case Track::Sets::Visibility:
                if (const auto v = one()) hidden[t.target] = *v == 0;
                break;
            case Track::Sets::Color: {
                const auto m = materials.find(t.target);
                if (m == materials.end() || (t.vectors.empty() && !t.translation)) break;
                Vec3 c = nif_sample_vec3_keys(t.vectors, t.key_type, time, t.translation.value_or(Vec3{}));
                c = {std::clamp(c.x, 0.0f, 1.0f), std::clamp(c.y, 0.0f, 1.0f), std::clamp(c.z, 0.0f, 1.0f)};
                NifMaterial& to = m->second;
                moving.insert(t.target);
                if (t.which == 0) to.ambient = c;
                if (t.which == 1) to.diffuse = c;
                if (t.which == 2) to.specular = c;
                if (t.which == 3) to.emissive = c;
                break;
            }
            case Track::Sets::Alpha: {
                const auto m = materials.find(t.target);
                if (const auto v = one(); v && m != materials.end()) {
                    m->second.alpha = *v;
                    moving.insert(t.target);
                }
                break;
            }
            case Track::Sets::Texture: {
                const auto v = one();
                if (!v) break;
                auto& list = textures[t.target];
                auto to = std::find_if(list.begin(), list.end(), [&](const auto& x) { return x.slot == t.slot && x.shader_map == t.shader_map; });
                if (to == list.end()) to = list.insert(to, {t.slot, t.shader_map, {}, {}, {}, {}, {}});
                if (t.which == 0) to->move_u = *v;
                if (t.which == 1) to->move_v = *v;
                if (t.which == 2) to->turn = *v;
                if (t.which == 3) to->scale_u = *v;
                if (t.which == 4) to->scale_v = *v;
                break;
            }
        }
    };
    for (const Track& t : tracks_) apply(t);
    for (const Track& t : sequence_) apply(t);

    NifPose out;
    auto world = [&](const auto& self, const NifNode& n, size_t depth) -> Matrix {
        if (const auto known = out.nodes.find(n.block_index); known != out.nodes.end()) return known->second;
        const auto own = local.find(n.block_index);
        Matrix m = own == local.end() ? matrix(n.translation, n.rotation, n.scale) : own->second;
        const auto up = parent_.find(n.block_index);
        if (up != parent_.end() && depth <= nodes_.size()) m = self(self, nodes_[node_at_.at(up->second)], depth + 1) * m;
        out.nodes.emplace(n.block_index, m);
        return m;
    };
    for (const NifNode& n : nodes_) world(world, n, 0);
    for (const NifNode& n : nodes_) {
        if (n.data_ref < 0) continue;
        NifGeometryState s;
        s.world = out.nodes.at(n.block_index);
        bool material = false, texturing = false;
        const NifNode* at = &n;
        for (size_t depth = 0; at && depth <= nodes_.size(); ++depth) {
            const auto h = hidden.find(at->block_index);
            if (h == hidden.end() ? (at->flags & 1) != 0 : h->second) s.visible = false;
            for (int32_t p : at->properties) {  // the nearest property of a kind counts
                if (p < 0) continue;
                const auto block = static_cast<uint32_t>(p);
                if (const auto m = materials.find(block); m != materials.end() && !material) {
                    material = s.has_material = true;
                    auto rgb = [](const Vec3& c) { return std::array<float, 3>{c.x, c.y, c.z}; };
                    s.ambient = rgb(m->second.ambient);
                    s.diffuse = rgb(m->second.diffuse);
                    s.specular = rgb(m->second.specular);
                    s.emissive = rgb(m->second.emissive);
                    s.alpha = m->second.alpha;
                    s.material_moves = moving.count(block) > 0;
                }
                if (!texturing && texturing_.count(block)) {
                    texturing = true;
                    if (const auto x = textures.find(block); x != textures.end()) s.textures = x->second;
                }
            }
            const auto up = parent_.find(at->block_index);
            at = up == parent_.end() ? nullptr : &nodes_[node_at_.at(up->second)];
        }
        out.geometry.emplace(n.block_index, std::move(s));
    }
    return out;
}

bool nif_skin(const NifFile& nif, const NifRenderMesh& mesh, const NifPose& pose, std::vector<float>& vertices, std::vector<float>& normals) {
    if (!mesh.is_skinned) return false;
    const NifSkinData* data = nullptr;
    for (const auto& i : nif.skin_instances)
        if (i.block_index == mesh.skin_instance_block)
            for (const auto& d : nif.skin_data) if (static_cast<int32_t>(d.block_index) == i.data_ref) data = &d;
    if (!data) return false;
    std::vector<Matrix> bones;
    for (size_t b = 0; b < mesh.skin_bone_node_blocks.size() && b < data->bones.size(); ++b) {
        const auto node = pose.nodes.find(static_cast<uint32_t>(mesh.skin_bone_node_blocks[b]));
        const auto& bind = data->bones[b];
        bones.push_back((node == pose.nodes.end() ? matrix({}, {0, 0, 0, 1}, 1) : node->second) * matrix(bind.translation, bind.rotation, bind.scale));
    }
    const auto rest = pose.geometry.find(mesh.source_node_block);
    vertices.assign(mesh.vertices.size() * 3, 0);
    normals.assign(mesh.vertices.size() * 3, 0);
    for (size_t v = 0; v < mesh.vertices.size(); ++v) {
        const auto& from = mesh.vertices[v];
        auto add = [&](const Matrix& m, float w) {
            for (size_t k = 0; k < 3; ++k) {
                vertices[v * 3 + k] += w * (m[k] * from.position[0] + m[4 + k] * from.position[1] + m[8 + k] * from.position[2] + m[12 + k]);
                normals[v * 3 + k] += w * (m[k] * from.normal[0] + m[4 + k] * from.normal[1] + m[8 + k] * from.normal[2]);
            }
        };
        float total = 0;
        if (v < mesh.vertex_influences.size())
            for (const auto& i : mesh.vertex_influences[v]) if (i.bone_index < bones.size()) total += i.weight;
        if (total <= 0) {  // no bone: with its node
            if (rest != pose.geometry.end()) add(rest->second.world, 1);
            continue;
        }
        for (const auto& i : mesh.vertex_influences[v]) if (i.bone_index < bones.size()) add(bones[i.bone_index], i.weight / total);
    }
    return true;
}

NifFile nif_without_transforms(const NifFile& nif) {
    NifFile out = nif;
    for (auto& n : out.nodes) {
        n.translation = {0, 0, 0};
        n.rotation = {0, 0, 0, 1};
        n.scale = 1;
    }
    return out;
}

} // namespace lu::assets
