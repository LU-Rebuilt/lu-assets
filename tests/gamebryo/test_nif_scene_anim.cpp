// Tests for nif_scene_anim: the controllers a NIF carries itself.
#include <gtest/gtest.h>
#include "gamebryo/nif/nif_scene_anim.h"
#include "gamebryo/nif/nif_texture.h"

#include <fstream>

using namespace lu::assets;

namespace {

NifValue num(int64_t v) { return {v}; }
NifValue real(float v) { return {v}; }

NifControllerClock clock_of(uint16_t flags, float start, float stop, float frequency = 1, float phase = 0) {
    return {flags, frequency, phase, start, stop};
}

NifObject controller(const char* type, int64_t target, int64_t interpolator, std::vector<NifField> more = {}, int64_t next = -1, uint16_t flags = 0x0C) {
    NifObject o{type, {{"Next Controller", num(next)}, {"Flags", num(flags)}, {"Frequency", real(1)}, {"Phase", real(0)},
                       {"Start Time", real(0)}, {"Stop Time", real(2)}, {"Target", num(target)}, {"Interpolator", num(interpolator)}}};
    for (auto& f : more) o.fields.push_back(std::move(f));
    return o;
}
NifObject floats(const char* type, NifValue::Floats keys) {
    return {type, {{"Data", {NifValue::Fields{{"Num Keys", num(2)}, {"Interpolation", num(1)}, {"Keys", {std::move(keys)}}}}}}};
}

// A node (block 0) at 10, 0, 0 with a shape (1) that has a material (2)
NifFile small() {
    NifFile f;
    NifNode root, shape;
    root.block_index = 0;
    root.translation = {10, 0, 0};
    root.rotation = {0, 0, 0, 1};
    root.children = {1};
    shape.block_index = 1;
    shape.translation = {0, 5, 0};
    shape.rotation = {0, 0, 0, 1};
    shape.data_ref = 90;
    shape.properties = {2};
    f.nodes = {root, shape};
    NifMaterial m;
    m.block_index = 2;
    f.materials = {m};
    f.objects = {{"NiNode", {}}, {"NiTriShape", {}}, {"NiMaterialProperty", {}}};
    return f;
}

} // namespace

TEST(NifControllerClock, TimesAsTheClientDoes) {
    const auto loop = clock_of(0x08, 1, 3);
    EXPECT_TRUE(loop.runs());
    EXPECT_FLOAT_EQ(loop.key_time(1.5f), 1.5f);
    EXPECT_FLOAT_EQ(loop.key_time(3.5f), 1.5f);
    EXPECT_FLOAT_EQ(loop.key_time(0.5f), 2.5f);       // before the start: from the end
    EXPECT_FLOAT_EQ(clock_of(0x08, 0, 2, 2, 0.5f).key_time(0.5f), 1.5f);
    EXPECT_FLOAT_EQ(clock_of(0x08, 0, 2, 2).length(), 1.0f);

    const auto reverse = clock_of(0x0A, 0, 2);
    EXPECT_FLOAT_EQ(reverse.key_time(1.5f), 1.5f);
    EXPECT_FLOAT_EQ(reverse.key_time(2.5f), 1.5f);
    EXPECT_FLOAT_EQ(reverse.key_time(4.5f), 0.5f);

    const auto clamp = clock_of(0x0C, 0, 2);
    EXPECT_FLOAT_EQ(clamp.key_time(9), 2);
    EXPECT_FLOAT_EQ(clock_of(0x1C, 0, 2).key_time(0.5f), 1.5f);  // backwards
    EXPECT_FLOAT_EQ(clock_of(0x08, 1, 1).key_time(7), 1);

    EXPECT_FALSE(clock_of(0x04, 0, 2).runs());        // not active
    EXPECT_FALSE(clock_of(0x28, 0, 2).runs());        // a manager plays it
}

TEST(NifScenePlayer, MovesHidesAndColors) {
    NifFile f = small();
    // 3, 4, 5: the root moves along x from 10 to 30; what is not given stays
    f.objects.push_back(controller("NiTransformController", 0, 4));
    f.objects.push_back({"NiTransformInterpolator", {{"Data", num(5)}}});
    f.objects.push_back({"NiTransformData", {}});
    NifTransformInterpolator i;
    i.block_index = 4;
    i.data_ref = 5;
    i.translation = {-3.402823466e38f, -3.402823466e38f, -3.402823466e38f};
    i.rotation = {-3.402823466e38f, -3.402823466e38f, -3.402823466e38f, -3.402823466e38f};
    i.scale = -3.402823466e38f;
    f.transform_interpolators = {i};
    NifTransformData d;
    d.block_index = 5;
    d.translation_key_type = 1;
    d.num_translation_keys = 2;
    d.translation_keys.resize(2);
    d.translation_keys[0] = {0, {10, 0, 0}, {}, {}, {}};
    d.translation_keys[1] = {2, {30, 0, 0}, {}, {}, {}};
    f.transform_data = {d};
    // 6, 7, 8: the root is hidden from second 1 on
    f.objects.push_back(controller("NiVisController", 0, 7));
    f.objects.push_back({"NiBoolInterpolator", {{"Value", num(2)}, {"Data", num(8)}}});
    auto key = [](float t, int64_t v) { return NifValue{NifValue::Fields{{"Time", real(t)}, {"Value", num(v)}}}; };
    f.objects.push_back({"NiBoolData", {{"Data", {NifValue::Fields{{"Num Keys", num(2)}, {"Interpolation", num(1)},
                                                                   {"Keys", {NifValue::List{key(0, 1), key(1, 0)}}}}}}}});
    // 9, 10, 11: the emissive color goes from black to more than white; 12, 13, 14: alpha
    f.objects.push_back(controller("NiMaterialColorController", 2, 10, {{"Target Color", num(3)}}, 12));
    f.objects.push_back({"NiPoint3Interpolator", {{"Value", {NifValue::Floats{0, 0, 0}}}, {"Data", num(11)}}});
    f.objects.push_back(floats("NiPosData", {0, 0, 0, 0, 2, 1, 4, 0.5f}));
    f.objects.push_back(controller("NiAlphaController", 2, 13));
    f.objects.push_back({"NiFloatInterpolator", {{"Value", real(0)}, {"Data", num(14)}}});
    f.objects.push_back(floats("NiFloatData", {0, 1, 2, 0}));

    const NifScenePlayer p(f);
    EXPECT_TRUE(p.animated());
    EXPECT_FLOAT_EQ(p.length(), 2);
    EXPECT_EQ(p.kinds(), (std::map<std::string, int>{{"transform", 1}, {"visibility", 1}, {"material color", 1}, {"transparency", 1}}));
    auto s = p.at(0.5f).geometry.at(1);
    EXPECT_FLOAT_EQ(s.world[12], 15);
    EXPECT_FLOAT_EQ(s.world[13], 5);
    EXPECT_FLOAT_EQ(s.world[0], 1);
    EXPECT_TRUE(s.visible);
    EXPECT_TRUE(s.material_moves);
    EXPECT_FLOAT_EQ(s.alpha, 0.75f);
    s = p.at(1).geometry.at(1);
    EXPECT_FALSE(s.visible);
    EXPECT_EQ(s.emissive, (std::array<float, 3>{0.5f, 1, 0.25f}));  // 2 is cut to 1
    EXPECT_FLOAT_EQ(p.at(99).geometry.at(1).world[12], 30);                  // clamped
}

TEST(NifScenePlayer, MovesTexturesAndTurns) {
    NifFile f = small();
    f.nodes[1].properties.push_back(9);
    NifTexturingProperty tex;
    tex.block_index = 9;
    f.texturing_properties = {tex};
    f.objects.resize(10);
    f.objects[3] = controller("NiTextureTransformController", 9, 4, {{"Shader Map", num(0)}, {"Texture Slot", num(4)}, {"Operation", num(1)}});
    f.objects[4] = {"NiFloatInterpolator", {{"Value", real(0)}, {"Data", num(5)}}};
    f.objects[5] = floats("NiFloatData", {0, 0, 2, 1});
    f.objects[9].type = "NiTexturingProperty";
    // A quarter turn about z without keys
    f.objects[6] = controller("NiTransformController", 0, 7);
    f.objects[7] = {"NiTransformInterpolator", {{"Data", num(-1)}}};
    NifTransformInterpolator i;
    i.block_index = 7;
    i.translation = {0, 0, 0};
    i.rotation = {0, 0, 0.70710678f, 0.70710678f};
    i.scale = 2;
    f.transform_interpolators = {i};
    const auto s = NifScenePlayer(f).at(0.5f).geometry.at(1);
    ASSERT_EQ(s.textures.size(), 1u);
    EXPECT_EQ(s.textures[0].slot, 4u);
    EXPECT_FLOAT_EQ(s.textures[0].move_v.value_or(9), 0.25f);
    EXPECT_FALSE(s.textures[0].scale_u);
    EXPECT_NEAR(s.world[12], -10, 1e-4);  // 0, 5, 0 turned and twice as far
    EXPECT_NEAR(s.world[13], 0, 1e-4);
    EXPECT_FALSE(s.material_moves);
}

TEST(NifScenePlayer, NothingToPlay) {
    NifFile f = small();
    EXPECT_FALSE(NifScenePlayer(f).animated());
    f.objects.push_back(controller("NiTransformController", 0, 99));  // no interpolator: a .kf brings it
    EXPECT_FALSE(NifScenePlayer(f).animated());
    f.nodes[0].flags = 1;
    EXPECT_FALSE(NifScenePlayer(f).at(0).geometry.at(1).visible);
}

TEST(NifScenePlayer, PlaysAKfByNodeNames) {
    NifFile f = small();
    f.nodes[0].name = "Root";
    f.nodes[1].name = "Arm";
    NifFile kf;
    kf.objects = {{"NiTransformInterpolator", {{"Data", num(-1)}}},
                  {"NiPoint3Interpolator", {{"Value", {NifValue::Floats{0, 0, 0}}}, {"Data", num(2)}}},
                  floats("NiPosData", {1, 0, 0, 0, 3, 1, 1, 1})};
    NifTransformInterpolator i;
    i.block_index = 0;
    i.translation = {0, 7, 0};
    i.rotation = {0, 0, 0, 1};
    i.scale = 1;
    kf.transform_interpolators = {i};
    NifControllerSequence s;
    s.start_time = 1;
    s.stop_time = 3;
    s.frequency = 2;
    auto block = [](int32_t ref, const char* node, const char* type, const char* id) {
        NifControlledBlock b;
        b.interpolator_ref = ref;
        b.node_name = node;
        b.controller_type = type;
        b.controller_id = id;
        return b;
    };
    s.controlled_blocks = {block(0, "Arm", "NiTransformController", ""), block(1, "Arm", "NiMaterialColorController", "DIFF"),
                           block(0, "Gone", "NiTransformController", "")};
    kf.sequences = {s};
    NifScenePlayer p(f);
    EXPECT_EQ(p.play(kf), std::vector<std::string>{"Gone"});
    EXPECT_FLOAT_EQ(p.length(), 1);
    const auto pose = p.at(0.25f);
    EXPECT_FLOAT_EQ(pose.geometry.at(1).world[13], 7);
    EXPECT_FLOAT_EQ(pose.geometry.at(1).diffuse[0], 0.25f);  // key time 1.5
    EXPECT_FLOAT_EQ(pose.nodes.at(0)[12], 10);
    p.stop();
    EXPECT_FLOAT_EQ(p.at(0).geometry.at(1).world[13], 5);
    EXPECT_THROW(p.play(kf, 1), NifError);
}

TEST(NifSkin, FollowsItsBones) {
    NifFile f = small();
    NifNode bone;
    bone.block_index = 5;
    bone.translation = {0, 0, 3};
    bone.rotation = {0, 0, 0, 1};
    f.nodes.push_back(bone);
    f.nodes[0].children.push_back(5);
    NifSkinInstance instance;
    instance.block_index = 6;
    instance.data_ref = 7;
    NifSkinData data;
    data.block_index = 7;
    data.bones.resize(2);
    for (auto& b : data.bones) b.rotation = {0, 0, 0, 1};
    data.bones[1].translation = {0, 0, -3};
    f.skin_instances = {instance};
    f.skin_data = {data};
    NifRenderMesh m;
    m.is_skinned = true;
    m.skin_instance_block = 6;
    m.source_node_block = 1;
    m.skin_bone_node_blocks = {0, 5};
    m.vertices.resize(3);
    for (auto& v : m.vertices) v.position[0] = 1;
    m.vertex_influences = {{{0, 1.0f}}, {{0, 0.5f}, {1, 0.5f}}, {}};
    std::vector<float> v, n;
    ASSERT_TRUE(nif_skin(f, m, NifScenePlayer(f).at(0), v, n));
    EXPECT_FLOAT_EQ(v[0], 11);
    EXPECT_FLOAT_EQ(v[3], 11);     // both bones agree at rest
    EXPECT_FLOAT_EQ(v[5], 0);
    EXPECT_FLOAT_EQ(v[7], 5);      // without a bone: with its node
    EXPECT_FLOAT_EQ(n[1], 1);
    m.is_skinned = false;
    EXPECT_FALSE(nif_skin(f, m, NifScenePlayer(f).at(0), v, n));
}

TEST(NifTexture, MatrixOfEachMethod) {
    auto at = [](const std::array<float, 6>& m, float u, float v) { return std::pair(m[0] * u + m[1] * v + m[2], m[3] * u + m[4] * v + m[5]); };
    NifTextureTransform t;
    EXPECT_EQ(at(nif_texture_matrix(t), 0.25f, 0.75f), std::pair(0.25f, 0.75f));
    t.enabled = true;
    t.translation = {0.5f, 0.25f};
    t.scale = {2, 4};
    auto p = at(nif_texture_matrix(t), 1, 1);
    EXPECT_FLOAT_EQ(p.first, 2.5f);
    EXPECT_FLOAT_EQ(p.second, 4.25f);
    t.method = 2;  // v from the other side
    p = at(nif_texture_matrix(t), 1, 1);
    EXPECT_FLOAT_EQ(p.first, 2.5f);
    EXPECT_FLOAT_EQ(p.second, -3.25f);
    t.method = 1;
    p = at(nif_texture_matrix(t), 1, 1);
    EXPECT_FLOAT_EQ(p.first, 1);
    EXPECT_FLOAT_EQ(p.second, 5);
    NifGeometryState::Texture moved;
    moved.move_u = 0.75f;
    EXPECT_FLOAT_EQ(at(nif_texture_matrix({}, &moved), 0, 1).first, 0.75f);
}

TEST(NifTexture, EmbeddedPictures) {
    NifFile f;
    auto channel = [](int64_t type) { return NifValue{NifValue::Fields{{"Type", num(type)}}}; };
    NifValue level{NifValue::Fields{{"Width", num(2)}, {"Height", num(1)}, {"Offset", num(0)}}};
    f.objects = {{"NiPixelData", {{"Pixel Format", num(0)}, {"Bits Per Pixel", num(24)}, {"Channels", {NifValue::List{channel(2), channel(1), channel(0), channel(19)}}},
                                  {"Mipmaps", {NifValue::List{level}}}, {"Pixel Data", {NifValue::Bytes{1, 2, 3, 4, 5, 6}}}}},
                 {"NiPixelData", {{"Pixel Format", num(4)}, {"Bits Per Pixel", num(0)}, {"Mipmaps", {NifValue::List{level}}},
                                  {"Pixel Data", {NifValue::Bytes{0x00, 0xF8, 0, 0, 0, 0, 0, 0}}}}}};
    EXPECT_EQ(nif_embedded_texture(f, 0).rgba, (std::vector<uint8_t>{3, 2, 1, 255, 6, 5, 4, 255}));
    EXPECT_EQ(nif_embedded_texture(f, 1).rgba, (std::vector<uint8_t>{255, 0, 0, 255, 255, 0, 0, 255}));
    EXPECT_THROW(nif_embedded_texture(f, 2), NifError);
}

TEST(NifTexture, FindsTheClosestFile) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "lu_assets_texture_finder";
    fs::remove_all(root);
    for (const char* p : {"res/mesh/a/x.nif", "res/mesh/a/Near.DDS", "res/mesh/b/far.dds", "res/mesh/a/deep/far.dds", "res/textures/far.dds"}) {
        fs::create_directories((root / p).parent_path());
        std::ofstream(root / p) << "x";
    }
    NifTextureFinder finder;
    const fs::path model = root / "res/mesh/a/x.nif";
    auto name = [&](const char* n) { const auto p = finder.find(model, n); return p ? p->lexically_relative(root).generic_string() : "none"; };
    EXPECT_EQ(name("..\\art\\near.tga"), "res/mesh/a/Near.DDS");
    EXPECT_EQ(name("far.dds"), "res/mesh/a/deep/far.dds");
    EXPECT_EQ(name("gone.dds"), "none");
    fs::remove_all(root);
}
