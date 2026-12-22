#include <gtest/gtest.h>

#include <cmath>
#include "gamebryo/nif/nif_geometry.h"
#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_writer.h"

#include <cstring>
#include <vector>

using namespace lu::assets;

namespace {

struct NifBuilder {
    std::vector<uint8_t> data;
    void u8(uint8_t v) { data.push_back(v); }
    void u16(uint16_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 2);
    }
    void s32(int32_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    void u32(uint32_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    void f32(float v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    void str(const std::string& s) {
        data.insert(data.end(), s.begin(), s.end());
    }
    // Write a u32-length-prefixed string
    void str32(const std::string& s) {
        u32(static_cast<uint32_t>(s.size()));
        str(s);
    }
    // Identity 3x3 rotation matrix (9 floats)
    void identity_matrix() {
        f32(1); f32(0); f32(0);
        f32(0); f32(1); f32(0);
        f32(0); f32(0); f32(1);
    }
};

// Build the NIF header (everything before the blocks).
// string_table: strings to include in the string table.
// block_type_names: unique block type names.
// block_type_indices: per-block type index into block_type_names.
// block_sizes: per-block size in bytes.
void write_header(NifBuilder& b,
                  const std::vector<std::string>& string_table,
                  const std::vector<std::string>& block_type_names,
                  const std::vector<uint16_t>& block_type_indices,
                  const std::vector<uint32_t>& block_sizes) {
    // Text header line
    b.str("Gamebryo File Format, Version 20.3.0.9\n");

    // Binary header
    b.u32(0x14030009); // version
    b.u8(1);           // endian flag
    b.u32(0);          // user_version (0 in every LU file)
    b.u32(static_cast<uint32_t>(block_type_indices.size())); // num_blocks

    // Block type names
    b.u16(static_cast<uint16_t>(block_type_names.size()));
    for (const auto& name : block_type_names) {
        b.str32(name);
    }

    // Block type indices
    for (uint16_t idx : block_type_indices) {
        b.u16(idx);
    }

    // Block sizes (version >= 20.2.0.7)
    for (uint32_t sz : block_sizes) {
        b.u32(sz);
    }

    // String table
    b.u32(static_cast<uint32_t>(string_table.size()));
    uint32_t max_len = 0;
    for (const auto& s : string_table) {
        if (s.size() > max_len) max_len = static_cast<uint32_t>(s.size());
    }
    b.u32(max_len);
    for (const auto& s : string_table) {
        b.str32(s);
    }

    // Groups: 0
    b.u32(0);
}

// Build a minimal valid NIF (version 20.3.0.9) with 0 blocks.
std::vector<uint8_t> build_minimal_nif() {
    NifBuilder b;
    write_header(b, {}, {}, {}, {});
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return b.data;
}

// Write NiObjectNET fields for version 20.3.0.9 (string table indices).
// name_idx: index into the string table (-1 = none).
// controller_ref: block index of controller (-1 = none).
void write_ni_object_net(NifBuilder& b, int32_t name_idx, int32_t controller_ref) {
    b.s32(name_idx);    // name string table index
    b.u32(0);           // num_extra_data = 0
    b.s32(controller_ref); // controller ref
}

// Write NiAVObject fields: flags(u16), transform, properties, collision.
void write_ni_av_object(NifBuilder& b, int32_t name_idx, uint16_t flags) {
    write_ni_object_net(b, name_idx, -1);
    b.u16(flags);           // flags: ALWAYS u16
    b.f32(1.0f); b.f32(2.0f); b.f32(3.0f); // translation
    b.identity_matrix();    // rotation (identity)
    b.f32(1.0f);            // scale
    b.u32(0);               // num_properties = 0
    b.s32(-1);              // collision_ref = -1
}

// Build a NIF with a single NiNode block.
// Returns the data and the expected block size.
std::pair<std::vector<uint8_t>, uint32_t> build_ninode_nif() {
    // The NiNode block data (we build it separately to measure its size)
    NifBuilder block;
    // NiAVObject fields
    write_ni_av_object(block, 0, 0x000E); // name_idx=0, flags=0x000E
    // NiNode fields
    block.u32(0); // num_children = 0
    block.u32(0); // num_effects = 0

    uint32_t block_size = static_cast<uint32_t>(block.data.size());

    NifBuilder b;
    write_header(b,
        {"TestNode"},            // string table
        {"NiNode"},              // block types
        {0},                     // block type indices
        {block_size});           // block sizes

    // Append block data
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());

    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return {b.data, block_size};
}

std::vector<uint8_t> build_rotated_ninode_nif() {
    NifBuilder block;
    write_ni_object_net(block, 0, -1);
    block.u16(0x000E);
    block.f32(0.0f); block.f32(0.0f); block.f32(0.0f);
    // Positive 90-degree active rotation around Z. This is the same rotation
    // represented by a KF quaternion (w=+sqrt(1/2), z=+sqrt(1/2)).
    block.f32(0.0f); block.f32(-1.0f); block.f32(0.0f);
    block.f32(1.0f); block.f32( 0.0f); block.f32(0.0f);
    block.f32(0.0f); block.f32( 0.0f); block.f32(1.0f);
    block.f32(1.0f);
    block.u32(0);
    block.s32(-1);
    block.u32(0);
    block.u32(0);

    NifBuilder b;
    write_header(b, {"RotatedNode"}, {"NiNode"}, {0},
                 {static_cast<uint32_t>(block.data.size())});
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0);
    return b.data;
}

// Build a NIF with a NiNode that has children, to test the u16 flags fix.
// If flags were read as u32, the parser would consume 2 extra bytes from translation,
// causing all subsequent fields to be misaligned and the children count to be garbage.
std::pair<std::vector<uint8_t>, uint32_t> build_ninode_with_children_nif() {
    NifBuilder block;
    // NiAVObject: name_idx=0, flags=0x000E (u16!)
    write_ni_av_object(block, 0, 0x000E);
    // NiNode: 2 children
    block.u32(2);
    block.s32(1);  // child 0 -> block 1
    block.s32(2);  // child 1 -> block 2
    // Effects: 0
    block.u32(0);

    uint32_t block_size = static_cast<uint32_t>(block.data.size());

    NifBuilder b;
    write_header(b,
        {"ParentNode"},
        {"NiNode"},
        {0},
        {block_size});

    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return {b.data, block_size};
}

// Build a NIF with an NiMaterialProperty block.
// NiProperty::Flags are NOT present in version 20.3.0.9 (only <= 10.0.0.0).
std::pair<std::vector<uint8_t>, uint32_t> build_material_nif() {
    NifBuilder block;
    // NiObjectNET: name_idx=0, controller=-1
    write_ni_object_net(block, 0, -1);
    // NO flags field for version 20.3.0.9
    // ambient
    block.f32(0.5f); block.f32(0.5f); block.f32(0.5f);
    // diffuse
    block.f32(0.8f); block.f32(0.8f); block.f32(0.8f);
    // specular
    block.f32(1.0f); block.f32(1.0f); block.f32(1.0f);
    // emissive
    block.f32(0.0f); block.f32(0.0f); block.f32(0.0f);
    // glossiness
    block.f32(25.0f);
    // alpha
    block.f32(0.9f);

    uint32_t block_size = static_cast<uint32_t>(block.data.size());

    NifBuilder b;
    write_header(b,
        {"TestMaterial"},
        {"NiMaterialProperty"},
        {0},
        {block_size});

    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return {b.data, block_size};
}

} // anonymous namespace

TEST(NIF, ParseEmptyDataThrows) {
    std::vector<uint8_t> empty;
    EXPECT_THROW(nif_parse(empty), NifError);
}

TEST(NIF, ParseNoHeaderNewlineThrows) {
    std::vector<uint8_t> no_newline(256, 'A');
    EXPECT_THROW(nif_parse(no_newline), NifError);
}

// A non-NIF file that merely has an early newline (e.g. the LXFML XML brick
// models stored under a .nif extension in res/BrickModels/) must be rejected up
// front by the "File Format" banner check, not misparsed into a confusing
// deep-in-the-header error like "block type name too long".
TEST(NIF, ParseNonNifXmlThrows) {
    const char* xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>\r\n"
        "<LXFML versionMajor=\"4\" versionMinor=\"0\">\r\n</LXFML>\r\n";
    std::vector<uint8_t> data(xml, xml + std::strlen(xml));
    EXPECT_THROW(nif_parse(data), NifError);
}

TEST(NIF, ParseMinimalNifZeroBlocks) {
    auto data = build_minimal_nif();
    auto nif = nif_parse(data);

    EXPECT_EQ(nif.version, 0x14030009u);
    EXPECT_EQ(nif.user_version, 0u);
    EXPECT_EQ(nif.num_blocks, 0u);
    EXPECT_TRUE(nif.meshes.empty());
    EXPECT_TRUE(nif.nodes.empty());
    EXPECT_TRUE(nif.materials.empty());
    EXPECT_TRUE(nif.block_types.empty());
    EXPECT_TRUE(nif.block_type_indices.empty());
    EXPECT_TRUE(nif.string_table.empty());
}

TEST(NIF, StringTablePopulated) {
    NifBuilder b;
    write_header(b, {"hello", "world", "test"}, {}, {}, {});
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    auto nif = nif_parse(b.data);

    ASSERT_EQ(nif.string_table.size(), 3u);
    EXPECT_EQ(nif.string_table[0], "hello");
    EXPECT_EQ(nif.string_table[1], "world");
    EXPECT_EQ(nif.string_table[2], "test");
}

TEST(NIF, ParseNiNodeBasic) {
    auto [data, block_size] = build_ninode_nif();
    auto nif = nif_parse(data);

    ASSERT_EQ(nif.nodes.size(), 1u);
    const auto& node = nif.nodes[0];
    EXPECT_EQ(node.name, "TestNode");
    EXPECT_EQ(node.type_name, "NiNode");
    EXPECT_EQ(node.flags, 0x000Eu);
    EXPECT_FLOAT_EQ(node.translation.x, 1.0f);
    EXPECT_FLOAT_EQ(node.translation.y, 2.0f);
    EXPECT_FLOAT_EQ(node.translation.z, 3.0f);
    EXPECT_FLOAT_EQ(node.scale, 1.0f);
    EXPECT_TRUE(node.children.empty());
    EXPECT_EQ(node.collision_ref, -1);
}

// This is the critical test for the u16 flags bug fix.
// If flags were read as u32, the 2 extra bytes consumed would shift
// the translation read, causing num_children to read garbage and hang.
TEST(NIF, NiNodeFlagsAreU16NotU32) {
    auto [data, block_size] = build_ninode_with_children_nif();
    auto nif = nif_parse(data);

    ASSERT_EQ(nif.nodes.size(), 1u);
    const auto& node = nif.nodes[0];
    EXPECT_EQ(node.name, "ParentNode");
    EXPECT_EQ(node.flags, 0x000Eu);
    // If flags were u32, translation.x would be wrong and children would be garbage
    EXPECT_FLOAT_EQ(node.translation.x, 1.0f);
    EXPECT_FLOAT_EQ(node.translation.y, 2.0f);
    EXPECT_FLOAT_EQ(node.translation.z, 3.0f);
    ASSERT_EQ(node.children.size(), 2u);
    EXPECT_EQ(node.children[0], 1);
    EXPECT_EQ(node.children[1], 2);
}

TEST(NIF, ParseNiMaterialProperty) {
    auto [data, block_size] = build_material_nif();
    auto nif = nif_parse(data);

    ASSERT_EQ(nif.materials.size(), 1u);
    const auto& mat = nif.materials[0];
    EXPECT_EQ(mat.name, "TestMaterial");
    EXPECT_EQ(mat.block_index, 0u);
    EXPECT_EQ(mat.flags, 0u);  // No flags in version 20.3.0.9
    EXPECT_FLOAT_EQ(mat.ambient.x, 0.5f);
    EXPECT_FLOAT_EQ(mat.diffuse.x, 0.8f);
    EXPECT_FLOAT_EQ(mat.specular.x, 1.0f);
    EXPECT_FLOAT_EQ(mat.emissive.x, 0.0f);
    EXPECT_FLOAT_EQ(mat.glossiness, 25.0f);
    EXPECT_FLOAT_EQ(mat.alpha, 0.9f);
}

TEST(NIF, ParseNiAlphaProperty) {
    NifBuilder block;
    write_ni_object_net(block, -1, -1);
    block.u16(0x00ED);
    block.u8(128);

    NifBuilder b;
    write_header(b, {}, {"NiAlphaProperty"}, {0},
                 {static_cast<uint32_t>(block.data.size())});
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0

    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.alpha_properties.size(), 1u);
    EXPECT_EQ(nif.alpha_properties[0].flags, 0x00EDu);
    EXPECT_EQ(nif.alpha_properties[0].threshold, 128u);
    EXPECT_EQ(nif.alpha_properties[0].block_index, 0u);
}

TEST(NIF, NodeRotationMatrixMatchesKfQuaternionConvention) {
    const auto nif = nif_parse(build_rotated_ninode_nif());
    ASSERT_EQ(nif.nodes.size(), 1u);
    constexpr float kSqrtHalf = 0.70710678f;
    EXPECT_NEAR(nif.nodes[0].rotation.x, 0.0f, 1.0e-5f);
    EXPECT_NEAR(nif.nodes[0].rotation.y, 0.0f, 1.0e-5f);
    EXPECT_NEAR(nif.nodes[0].rotation.z, kSqrtHalf, 1.0e-5f);
    EXPECT_NEAR(nif.nodes[0].rotation.w, kSqrtHalf, 1.0e-5f);
}

TEST(NIF, ParsePackedRenderProperties) {
    NifBuilder vertex_color;
    write_ni_object_net(vertex_color, -1, -1);
    vertex_color.u16(0x0028); // ambient/diffuse vertex source + full lighting

    NifBuilder z_buffer;
    write_ni_object_net(z_buffer, -1, -1);
    z_buffer.u16(0x000F); // test/write + less-equal

    NifBuilder specular;
    write_ni_object_net(specular, -1, -1);
    specular.u16(1);

    NifBuilder shade;
    write_ni_object_net(shade, -1, -1);
    shade.u16(1);

    NifBuilder stencil;
    write_ni_object_net(stencil, -1, -1);
    stencil.u16(0x4C01);
    stencil.u32(7);
    stencil.u32(0x00FF00FFu);

    NifBuilder b;
    write_header(b, {}, {
        "NiVertexColorProperty", "NiZBufferProperty", "NiSpecularProperty",
        "NiShadeProperty", "NiStencilProperty"
    }, {0, 1, 2, 3, 4}, {
        static_cast<uint32_t>(vertex_color.data.size()),
        static_cast<uint32_t>(z_buffer.data.size()),
        static_cast<uint32_t>(specular.data.size()),
        static_cast<uint32_t>(shade.data.size()),
        static_cast<uint32_t>(stencil.data.size())
    });
    b.data.insert(b.data.end(), vertex_color.data.begin(), vertex_color.data.end());
    b.data.insert(b.data.end(), z_buffer.data.begin(), z_buffer.data.end());
    b.data.insert(b.data.end(), specular.data.begin(), specular.data.end());
    b.data.insert(b.data.end(), shade.data.begin(), shade.data.end());
    b.data.insert(b.data.end(), stencil.data.begin(), stencil.data.end());
    b.u32(0);

    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.vertex_color_properties.size(), 1u);
    EXPECT_EQ(nif.vertex_color_properties[0].flags, 0x0028u);
    ASSERT_EQ(nif.z_buffer_properties.size(), 1u);
    EXPECT_EQ(nif.z_buffer_properties[0].flags, 0x000Fu);
    ASSERT_EQ(nif.specular_properties.size(), 1u);
    EXPECT_EQ(nif.specular_properties[0].flags, 1u);
    ASSERT_EQ(nif.shade_properties.size(), 1u);
    EXPECT_EQ(nif.shade_properties[0].flags, 1u);
    ASSERT_EQ(nif.stencil_properties.size(), 1u);
    EXPECT_EQ(nif.stencil_properties[0].flags, 0x4C01u);
    EXPECT_EQ(nif.stencil_properties[0].stencil_ref, 7u);
    EXPECT_EQ(nif.stencil_properties[0].stencil_mask, 0x00FF00FFu);
}

TEST(NIF, ParseNiSortAdjustNodeMode) {
    NifBuilder block;
    write_ni_av_object(block, -1, 0);
    block.u32(0); // children
    block.u32(0); // effects
    block.u32(1); // SORTING_OFF

    NifBuilder b;
    write_header(b, {}, {"NiSortAdjustNode"}, {0}, {
        static_cast<uint32_t>(block.data.size())
    });
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0);

    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.nodes.size(), 1u);
    EXPECT_EQ(nif.nodes[0].type_name, "NiSortAdjustNode");
    EXPECT_TRUE(nif.nodes[0].has_sorting_mode);
    EXPECT_EQ(nif.nodes[0].sorting_mode, 1u);
}

TEST(NIF, StructDefaultValues) {
    NifVertex v;
    EXPECT_FLOAT_EQ(v.u, 0.0f);
    EXPECT_FLOAT_EQ(v.v, 0.0f);
    EXPECT_FLOAT_EQ(v.r, 1.0f);
    EXPECT_FLOAT_EQ(v.g, 1.0f);
    EXPECT_FLOAT_EQ(v.b, 1.0f);
    EXPECT_FLOAT_EQ(v.a, 1.0f);

    NifMaterial m;
    EXPECT_FLOAT_EQ(m.glossiness, 10.0f);
    EXPECT_FLOAT_EQ(m.alpha, 1.0f);
    EXPECT_EQ(m.flags, 0u);

    NifNode n;
    EXPECT_FLOAT_EQ(n.scale, 1.0f);
    EXPECT_EQ(n.data_ref, -1);
    EXPECT_EQ(n.collision_ref, -1);
    EXPECT_EQ(n.skin_instance_ref, -1);
    EXPECT_EQ(n.controller_ref, -1);
    EXPECT_EQ(n.flags, 0u);

    NifMesh mesh;
    EXPECT_FLOAT_EQ(mesh.bound_radius, 0.0f);
    EXPECT_EQ(mesh.consistency_flags, 0u);
    EXPECT_EQ(mesh.additional_data_ref, -1);
    EXPECT_FALSE(mesh.has_tangents);
}

// ============================================================================
// Animation block tests
// ============================================================================

// Build a NIF with NiTextKeyExtraData block.
std::pair<std::vector<uint8_t>, uint32_t> build_text_key_extra_data_nif() {
    NifBuilder block;
    // NiExtraData base: name = string table index 0
    block.s32(0); // name string table index

    // 2 text keys
    block.u32(2);
    // Key 0: time=0.0, text=string table index 1
    block.f32(0.0f);
    block.s32(1);
    // Key 1: time=1.5, text=string table index 2
    block.f32(1.5f);
    block.s32(2);

    uint32_t block_size = static_cast<uint32_t>(block.data.size());

    NifBuilder b;
    write_header(b,
        {"TextKeys", "start", "end"},    // string table
        {"NiTextKeyExtraData"},           // block types
        {0},                              // block type indices
        {block_size});                    // block sizes

    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return {b.data, block_size};
}

TEST(NIF, ParseNiTextKeyExtraData) {
    auto [data, block_size] = build_text_key_extra_data_nif();
    auto nif = nif_parse(data);

    ASSERT_EQ(nif.text_key_data.size(), 1u);
    const auto& tkd = nif.text_key_data[0];
    EXPECT_EQ(tkd.name, "TextKeys");
    EXPECT_EQ(tkd.block_index, 0u);
    ASSERT_EQ(tkd.keys.size(), 2u);
    EXPECT_FLOAT_EQ(tkd.keys[0].time, 0.0f);
    EXPECT_EQ(tkd.keys[0].text, "start");
    EXPECT_FLOAT_EQ(tkd.keys[1].time, 1.5f);
    EXPECT_EQ(tkd.keys[1].text, "end");
}

// LU's .etk files store the same key array under the subclass block-type name
// "NiExtraTextKeyExtraData" (every shipped .etk uses that spelling). The reader
// must parse it identically to NiTextKeyExtraData, not drop it.
TEST(NIF, ParseNiExtraTextKeyExtraData) {
    NifBuilder block;
    block.s32(0);       // NiExtraData name = string table index 0
    block.u32(1);       // 1 text key
    block.f32(0.25f);   // key time
    block.s32(1);       // key text = string table index 1

    uint32_t block_size = static_cast<uint32_t>(block.data.size());

    NifBuilder b;
    write_header(b,
        {"etkEvents", "footstep"},          // string table
        {"NiExtraTextKeyExtraData"},        // LU .etk block-type spelling
        {0},
        {block_size});
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0

    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.text_key_data.size(), 1u);
    ASSERT_EQ(nif.text_key_data[0].keys.size(), 1u);
    EXPECT_FLOAT_EQ(nif.text_key_data[0].keys[0].time, 0.25f);
    EXPECT_EQ(nif.text_key_data[0].keys[0].text, "footstep");
}

// Build a NIF with NiTransformInterpolator block.
std::pair<std::vector<uint8_t>, uint32_t> build_transform_interpolator_nif() {
    NifBuilder block;
    // Default translation
    block.f32(1.0f); block.f32(2.0f); block.f32(3.0f);
    // Default rotation (w, x, y, z)
    block.f32(1.0f); block.f32(0.0f); block.f32(0.0f); block.f32(0.0f);
    // Default scale
    block.f32(1.0f);
    // Data ref (block index of NiTransformData, -1 = none)
    block.s32(1);

    uint32_t block_size = static_cast<uint32_t>(block.data.size());

    NifBuilder b;
    write_header(b,
        {},                              // string table (none needed)
        {"NiTransformInterpolator"},     // block types
        {0},                             // block type indices
        {block_size});                   // block sizes

    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return {b.data, block_size};
}

TEST(NIF, ParseNiTransformInterpolator) {
    auto [data, block_size] = build_transform_interpolator_nif();
    auto nif = nif_parse(data);

    ASSERT_EQ(nif.transform_interpolators.size(), 1u);
    const auto& interp = nif.transform_interpolators[0];
    EXPECT_FLOAT_EQ(interp.translation.x, 1.0f);
    EXPECT_FLOAT_EQ(interp.translation.y, 2.0f);
    EXPECT_FLOAT_EQ(interp.translation.z, 3.0f);
    EXPECT_FLOAT_EQ(interp.rotation.w, 1.0f);
    EXPECT_FLOAT_EQ(interp.rotation.x, 0.0f);
    EXPECT_FLOAT_EQ(interp.scale, 1.0f);
    EXPECT_EQ(interp.data_ref, 1);
    EXPECT_EQ(interp.block_index, 0u);
}

// Build a NIF with NiTransformData block (linear keys).
std::pair<std::vector<uint8_t>, uint32_t> build_transform_data_nif() {
    NifBuilder block;

    // Rotation keys: 2 LINEAR keys (type 1)
    block.u32(2); // num_rotation_keys
    block.u32(1); // key_type = LINEAR
    // Key 0: time=0.0, quat w=1 x=0 y=0 z=0
    block.f32(0.0f); block.f32(1.0f); block.f32(0.0f); block.f32(0.0f); block.f32(0.0f);
    // Key 1: time=1.0, quat w=0.707 x=0.707 y=0 z=0
    block.f32(1.0f); block.f32(0.707f); block.f32(0.707f); block.f32(0.0f); block.f32(0.0f);

    // Translation keys: 2 LINEAR keys (type 1)
    block.u32(2);
    block.u32(1); // LINEAR
    // Key 0: time=0.0, xyz=(0,0,0)
    block.f32(0.0f); block.f32(0.0f); block.f32(0.0f); block.f32(0.0f);
    // Key 1: time=1.0, xyz=(10,0,0)
    block.f32(1.0f); block.f32(10.0f); block.f32(0.0f); block.f32(0.0f);

    // Scale keys: 1 LINEAR key (type 1)
    block.u32(1);
    block.u32(1); // LINEAR
    // Key 0: time=0.0, value=1.0
    block.f32(0.0f); block.f32(1.0f);

    uint32_t block_size = static_cast<uint32_t>(block.data.size());

    NifBuilder b;
    write_header(b,
        {},                      // string table
        {"NiTransformData"},     // block types
        {0},                     // block type indices
        {block_size});           // block sizes

    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return {b.data, block_size};
}

TEST(NIF, ParseNiTransformData) {
    auto [data, block_size] = build_transform_data_nif();
    auto nif = nif_parse(data);

    ASSERT_EQ(nif.transform_data.size(), 1u);
    const auto& td = nif.transform_data[0];
    EXPECT_EQ(td.num_rotation_keys, 2u);
    EXPECT_EQ(td.rotation_key_type, 1u);
    ASSERT_EQ(td.rotation_keys.size(), 2u);
    EXPECT_FLOAT_EQ(td.rotation_keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(td.rotation_keys[0].value.w, 1.0f);
    EXPECT_FLOAT_EQ(td.rotation_keys[1].time, 1.0f);
    EXPECT_FLOAT_EQ(td.rotation_keys[1].value.x, 0.707f);

    EXPECT_EQ(td.num_translation_keys, 2u);
    EXPECT_EQ(td.translation_key_type, 1u);
    ASSERT_EQ(td.translation_keys.size(), 2u);
    EXPECT_FLOAT_EQ(td.translation_keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(td.translation_keys[0].value.x, 0.0f);
    EXPECT_FLOAT_EQ(td.translation_keys[1].time, 1.0f);
    EXPECT_FLOAT_EQ(td.translation_keys[1].value.x, 10.0f);

    EXPECT_EQ(td.num_scale_keys, 1u);
    EXPECT_EQ(td.scale_key_type, 1u);
    ASSERT_EQ(td.scale_keys.size(), 1u);
    EXPECT_FLOAT_EQ(td.scale_keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(td.scale_keys[0].value, 1.0f);
}

// Build a NIF with NiFloatInterpolator + NiFloatData blocks.
std::pair<std::vector<uint8_t>, std::vector<uint32_t>> build_float_anim_nif() {
    // Block 0: NiFloatInterpolator
    NifBuilder block0;
    block0.f32(0.5f);  // default value
    block0.s32(1);      // data_ref -> block 1
    uint32_t sz0 = static_cast<uint32_t>(block0.data.size());

    // Block 1: NiFloatData (2 LINEAR keys)
    NifBuilder block1;
    block1.u32(2); // num_keys
    block1.u32(1); // key_type = LINEAR
    block1.f32(0.0f); block1.f32(0.0f);   // time=0, value=0
    block1.f32(1.0f); block1.f32(1.0f);   // time=1, value=1
    uint32_t sz1 = static_cast<uint32_t>(block1.data.size());

    NifBuilder b;
    write_header(b,
        {},
        {"NiFloatInterpolator", "NiFloatData"},
        {0, 1},
        {sz0, sz1});

    b.data.insert(b.data.end(), block0.data.begin(), block0.data.end());
    b.data.insert(b.data.end(), block1.data.begin(), block1.data.end());
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return {b.data, {sz0, sz1}};
}

TEST(NIF, ParseNiFloatInterpolatorAndData) {
    auto [data, sizes] = build_float_anim_nif();
    auto nif = nif_parse(data);

    ASSERT_EQ(nif.float_interpolators.size(), 1u);
    const auto& interp = nif.float_interpolators[0];
    EXPECT_FLOAT_EQ(interp.default_value, 0.5f);
    EXPECT_EQ(interp.data_ref, 1);
    EXPECT_EQ(interp.block_index, 0u);

    ASSERT_EQ(nif.float_data.size(), 1u);
    const auto& fd = nif.float_data[0];
    EXPECT_EQ(fd.num_keys, 2u);
    EXPECT_EQ(fd.key_type, 1u);
    ASSERT_EQ(fd.keys.size(), 2u);
    EXPECT_FLOAT_EQ(fd.keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(fd.keys[0].value, 0.0f);
    EXPECT_FLOAT_EQ(fd.keys[1].time, 1.0f);
    EXPECT_FLOAT_EQ(fd.keys[1].value, 1.0f);
    EXPECT_EQ(fd.block_index, 1u);
}

// Build a NIF mimicking a .kf file: NiControllerSequence + NiTextKeyExtraData +
// NiTransformInterpolator + NiTransformData. Verifies that all animation block
// types parse together in a multi-block file.
std::vector<uint8_t> build_kf_like_nif() {
    // Block 0: NiControllerSequence
    NifBuilder b0;
    // NiControllerSequence derives from NiSequence: it starts with the sequence name.
    b0.s32(0);   // name_idx=0 ("idle")
    b0.u32(1);   // number of controlled blocks
    b0.u32(1);   // array grow-by
    // Controlled block: interpolator and controller refs, then five strings.
    b0.s32(2);   // interpolator -> block 2
    b0.s32(-1);  // controller
    b0.s32(1);   // node name (string table idx 1 = "Scene Root")
    b0.s32(-1);  // property type
    b0.s32(4);   // controller type = "NiTransformController"
    b0.s32(-1);  // controller ID
    b0.s32(-1);  // interpolator ID
    b0.f32(1.0f);  // weight
    b0.s32(1);     // text keys -> block 1
    b0.u32(0);     // cycle type
    b0.f32(1.0f);  // frequency
    b0.f32(0.0f);  // start time
    b0.f32(2.0f);  // stop time
    b0.s32(-1);    // manager
    b0.s32(1);     // accum root name (string table idx 1 = "Scene Root")
    b0.u32(64);    // accum flags (20.3.0.8 and later)
    uint32_t sz0 = static_cast<uint32_t>(b0.data.size());

    // Block 1: NiTextKeyExtraData
    NifBuilder b1;
    b1.s32(2); // name = string table index 2 ("TextKeys")
    b1.u32(1); // 1 key
    b1.f32(0.0f); b1.s32(3); // time=0, text="start"
    uint32_t sz1 = static_cast<uint32_t>(b1.data.size());

    // Block 2: NiTransformInterpolator
    NifBuilder b2;
    b2.f32(0); b2.f32(0); b2.f32(0);          // translation
    b2.f32(1); b2.f32(0); b2.f32(0); b2.f32(0); // rotation
    b2.f32(1);                                   // scale
    b2.s32(3);                                   // data_ref -> block 3
    uint32_t sz2 = static_cast<uint32_t>(b2.data.size());

    // Block 3: NiTransformData (0 keys in all channels)
    NifBuilder b3;
    b3.u32(0); // 0 rotation keys
    b3.u32(0); // 0 translation keys
    b3.u32(0); // 0 scale keys
    uint32_t sz3 = static_cast<uint32_t>(b3.data.size());

    NifBuilder b;
    write_header(b,
        {"idle", "Scene Root", "TextKeys", "start", "NiTransformController"},
        {"NiControllerSequence", "NiTextKeyExtraData",
         "NiTransformInterpolator", "NiTransformData"},
        {0, 1, 2, 3},
        {sz0, sz1, sz2, sz3});

    b.data.insert(b.data.end(), b0.data.begin(), b0.data.end());
    b.data.insert(b.data.end(), b1.data.begin(), b1.data.end());
    b.data.insert(b.data.end(), b2.data.begin(), b2.data.end());
    b.data.insert(b.data.end(), b3.data.begin(), b3.data.end());
    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    return b.data;
}

TEST(NIF, ParseKFLikeFile) {
    auto data = build_kf_like_nif();
    auto nif = nif_parse(data);

    // NiControllerSequence
    ASSERT_EQ(nif.sequences.size(), 1u);
    EXPECT_EQ(nif.sequences[0].name, "idle");
    EXPECT_EQ(nif.sequences[0].num_controlled_blocks, 1u);
    EXPECT_FLOAT_EQ(nif.sequences[0].weight, 1.0f);
    EXPECT_EQ(nif.sequences[0].cycle_type, 0u);
    EXPECT_FLOAT_EQ(nif.sequences[0].frequency, 1.0f);
    EXPECT_FLOAT_EQ(nif.sequences[0].start_time, 0.0f);
    EXPECT_FLOAT_EQ(nif.sequences[0].stop_time, 2.0f);
    EXPECT_EQ(nif.sequences[0].manager_ref, -1);
    EXPECT_EQ(nif.sequences[0].accum_root_name, "Scene Root");
    EXPECT_EQ(nif.sequences[0].accum_flags, 64u);
    ASSERT_EQ(nif.sequences[0].controlled_blocks.size(), 1u);
    EXPECT_EQ(nif.sequences[0].controlled_blocks[0].interpolator_ref, 2);
    EXPECT_EQ(nif.sequences[0].controlled_blocks[0].controller_ref, -1);
    EXPECT_EQ(nif.sequences[0].controlled_blocks[0].node_name, "Scene Root");
    EXPECT_EQ(nif.sequences[0].controlled_blocks[0].controller_type, "NiTransformController");
    EXPECT_EQ(nif.sequences[0].block_index, 0u);

    // NiTextKeyExtraData
    ASSERT_EQ(nif.text_key_data.size(), 1u);
    EXPECT_EQ(nif.text_key_data[0].name, "TextKeys");
    ASSERT_EQ(nif.text_key_data[0].keys.size(), 1u);
    EXPECT_EQ(nif.text_key_data[0].keys[0].text, "start");

    // NiTransformInterpolator
    ASSERT_EQ(nif.transform_interpolators.size(), 1u);
    EXPECT_EQ(nif.transform_interpolators[0].data_ref, 3);

    // NiTransformData (empty)
    ASSERT_EQ(nif.transform_data.size(), 1u);
    EXPECT_EQ(nif.transform_data[0].num_rotation_keys, 0u);
    EXPECT_EQ(nif.transform_data[0].num_translation_keys, 0u);
    EXPECT_EQ(nif.transform_data[0].num_scale_keys, 0u);
}

// Test that animation struct defaults are correct.
TEST(NIF, AnimStructDefaultValues) {
    NifControllerSequence seq;
    EXPECT_FLOAT_EQ(seq.weight, 1.0f);
    EXPECT_EQ(seq.cycle_type, 0u);
    EXPECT_FLOAT_EQ(seq.frequency, 1.0f);
    EXPECT_FLOAT_EQ(seq.start_time, 0.0f);
    EXPECT_FLOAT_EQ(seq.stop_time, 0.0f);
    EXPECT_EQ(seq.text_keys_ref, -1);
    EXPECT_EQ(seq.manager_ref, -1);

    NifTransformInterpolator interp;
    EXPECT_FLOAT_EQ(interp.scale, 1.0f);
    EXPECT_EQ(interp.data_ref, -1);

    NifFloatInterpolator fi;
    EXPECT_FLOAT_EQ(fi.default_value, 0.0f);
    EXPECT_EQ(fi.data_ref, -1);

    NifTransformData td;
    EXPECT_EQ(td.num_rotation_keys, 0u);
    EXPECT_EQ(td.num_translation_keys, 0u);
    EXPECT_EQ(td.num_scale_keys, 0u);

    NifFloatData fd;
    EXPECT_EQ(fd.num_keys, 0u);
}

TEST(NIF, RejectsBlockWithUnreadBytes) {
    // A NiNode block whose size table entry is 16 bytes larger than its fields:
    // the layout does not account for those bytes, so the file is rejected and the
    // error names the block.
    NifBuilder block;
    write_ni_av_object(block, 0, 0x000E);
    block.u32(0); // num_children
    block.u32(0); // num_effects
    uint32_t padded_size = static_cast<uint32_t>(block.data.size()) + 16;
    for (int i = 0; i < 16; ++i) block.u8(0xCC);

    NifBuilder b;
    write_header(b, {"SafetyNode"}, {"NiNode"}, {0}, {padded_size});
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());
    b.u32(0); // footer: Num Roots = 0
    try {
        nif_parse(b.data);
        FAIL() << "a block with unread bytes was accepted";
    } catch (const NifError& e) {
        EXPECT_NE(std::string(e.what()).find("block 0 (NiNode)"), std::string::npos) << e.what();
    }
}

// ============================================================================
// Tests for newly stored fields (previously consumed but discarded)
// ============================================================================

// A NiNode with extra_data_refs: verify the refs are stored in the output.
TEST(NIF, ExtraDataRefsStored) {
    NifBuilder block;
    // NiObjectNET: name_idx=0, extra_data: 2 refs, controller=-1
    block.s32(0);        // name index
    block.u32(2);        // num_extra_data
    block.s32(7);        // extra_data block ref 0
    block.s32(8);        // extra_data block ref 1
    block.s32(-1);       // controller_ref
    // NiAVObject
    block.u16(0x000E);   // flags
    block.f32(0); block.f32(0); block.f32(0); // translation
    block.identity_matrix(); // rotation
    block.f32(1.0f);     // scale
    block.u32(0);        // num_properties
    block.s32(-1);       // collision_ref
    // NiNode
    block.u32(0);        // num_children
    block.u32(0);        // num_effects

    NifBuilder b;
    write_header(b, {"Node0"}, {"NiNode"}, {0},
                 {static_cast<uint32_t>(block.data.size())});
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());

    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.nodes.size(), 1u);
    ASSERT_EQ(nif.nodes[0].extra_data_refs.size(), 2u);
    EXPECT_EQ(nif.nodes[0].extra_data_refs[0], 7);
    EXPECT_EQ(nif.nodes[0].extra_data_refs[1], 8);
}

// A NiNode with effect_refs: verify the refs are stored.
TEST(NIF, EffectRefsStored) {
    NifBuilder block;
    block.s32(0); block.u32(0); block.s32(-1); // NiObjectNET (no extra data)
    block.u16(0); block.f32(0); block.f32(0); block.f32(0); // flags + translation
    block.identity_matrix(); block.f32(1.0f); // rotation + scale
    block.u32(0); block.s32(-1); // properties + collision
    block.u32(0);  // num_children
    block.u32(3);  // num_effects
    block.s32(10); block.s32(11); block.s32(12); // effect block refs

    NifBuilder b;
    write_header(b, {"Node0"}, {"NiNode"}, {0},
                 {static_cast<uint32_t>(block.data.size())});
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());

    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.nodes.size(), 1u);
    ASSERT_EQ(nif.nodes[0].effect_refs.size(), 3u);
    EXPECT_EQ(nif.nodes[0].effect_refs[0], 10);
    EXPECT_EQ(nif.nodes[0].effect_refs[1], 11);
    EXPECT_EQ(nif.nodes[0].effect_refs[2], 12);
}

// A NiTriShape with material binding: verify material_name_indices and active_material.
TEST(NIF, MaterialRefsStored) {
    // String table: 0="Shape0", 1="Mat_Brick", 2="Mat_Stud"
    NifBuilder block;
    // NiObjectNET
    block.s32(0); block.u32(0); block.s32(-1);
    // NiAVObject
    block.u16(0); block.f32(0); block.f32(0); block.f32(0);
    block.identity_matrix(); block.f32(1.0f);
    block.u32(0); block.s32(-1);
    // NiTriShape-specific
    block.s32(-1); // data_ref
    block.s32(-1); // skin_instance_ref
    // Material binding (v >= 10.0.1.0, which 20.3.0.9 satisfies)
    block.u32(2);  // num_materials
    block.s32(1);  // material_name_indices[0] → "Mat_Brick"
    block.s32(2);  // material_name_indices[1] → "Mat_Stud"
    block.s32(-1); // material_extra_data_refs[0]
    block.s32(-1); // material_extra_data_refs[1]
    block.s32(1);  // active_material = 1 (second material is active)
    block.u8(0);   // material needs update (since 20.2.0.7)

    NifBuilder b;
    write_header(b, {"Shape0", "Mat_Brick", "Mat_Stud"}, {"NiTriShape"}, {0},
                 {static_cast<uint32_t>(block.data.size())});
    b.data.insert(b.data.end(), block.data.begin(), block.data.end());

    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.nodes.size(), 1u);
    ASSERT_EQ(nif.nodes[0].material_name_indices.size(), 2u);
    EXPECT_EQ(nif.nodes[0].material_name_indices[0], 1); // index into string table
    EXPECT_EQ(nif.nodes[0].material_name_indices[1], 2);
    EXPECT_EQ(nif.nodes[0].active_material, 1);
}

// LU's client (NiStream header reader 0x01170c20) reads the object count right
// after the user version: no user_version_2 and no export info. A file with a
// non-zero user version (another game's layout) is rejected rather than misread.
TEST(NIF, RejectsNonZeroUserVersion) {
    NifBuilder b;
    b.str("Gamebryo File Format, Version 20.3.0.9\n");
    b.u32(0x14030009); // version
    b.u8(1);           // endian
    b.u32(12);         // user_version
    b.u32(0);          // num_blocks
    b.u32(34);         // user_version_2 (other games)
    b.u8(0); b.u8(0); b.u8(0); // export info (other games)
    b.u16(0); b.u32(0); b.u32(0); b.u32(0); b.u32(0);
    try {
        nif_parse(b.data);
        FAIL() << "expected NifError";
    } catch (const NifError& e) {
        EXPECT_NE(std::string(e.what()).find("user version 12"), std::string::npos) << e.what();
    }
}

TEST(NIF, WriterRejectsNonZeroUserVersion) {
    auto nif = nif_parse(build_minimal_nif());
    nif.user_version = 12;
    EXPECT_THROW(nif_write(nif), NifError);
}

// QUADRATIC translation keys store forward/backward tangent vectors.
TEST(NIF, QuadraticTranslationTangentsStored) {
    NifBuilder b3;
    // NiTransformData: 2 QUADRATIC translation keys, no rotation/scale
    b3.u32(0); // num_rotation_keys = 0
    b3.u32(2); b3.u32(2); // num_translation_keys=2, key_type=QUADRATIC
    // Key 0: time=0, value=(1,2,3), fwd=(0.1,0.2,0.3), bwd=(-0.1,-0.2,-0.3)
    b3.f32(0.0f); b3.f32(1.0f); b3.f32(2.0f); b3.f32(3.0f);
    b3.f32(0.1f); b3.f32(0.2f); b3.f32(0.3f);   // forward
    b3.f32(-0.1f); b3.f32(-0.2f); b3.f32(-0.3f); // backward
    // Key 1: time=1, value=(4,5,6), fwd=(0,0,1), bwd=(0,0,-1)
    b3.f32(1.0f); b3.f32(4.0f); b3.f32(5.0f); b3.f32(6.0f);
    b3.f32(0.0f); b3.f32(0.0f); b3.f32(1.0f);
    b3.f32(0.0f); b3.f32(0.0f); b3.f32(-1.0f);
    b3.u32(0); // num_scale_keys=0

    NifBuilder b;
    write_header(b, {}, {"NiTransformData"}, {0},
                 {static_cast<uint32_t>(b3.data.size())});
    b.data.insert(b.data.end(), b3.data.begin(), b3.data.end());

    b.u32(0); // footer: Num Roots = 0 (required by the container spec)
    auto nif = nif_parse(b.data);
    ASSERT_EQ(nif.transform_data.size(), 1u);
    const auto& td = nif.transform_data[0];
    ASSERT_EQ(td.num_translation_keys, 2u);
    EXPECT_EQ(td.translation_key_type, 2u);
    ASSERT_EQ(td.translation_keys.size(), 2u);

    EXPECT_NEAR(td.translation_keys[0].value.x, 1.0f, 1e-5f);
    EXPECT_NEAR(td.translation_keys[0].in_tangent.x, 0.1f, 1e-5f);
    EXPECT_NEAR(td.translation_keys[0].out_tangent.x, -0.1f, 1e-5f);
    EXPECT_NEAR(td.translation_keys[1].value.z, 6.0f, 1e-5f);
    EXPECT_NEAR(td.translation_keys[1].in_tangent.z, 1.0f, 1e-5f);
    EXPECT_NEAR(td.translation_keys[1].out_tangent.z, -1.0f, 1e-5f);
}

// NifNode default values: new fields must be empty/default.
TEST(NIF, NifNodeNewFieldDefaults) {
    NifNode node;
    EXPECT_TRUE(node.extra_data_refs.empty());
    EXPECT_TRUE(node.effect_refs.empty());
    EXPECT_TRUE(node.material_name_indices.empty());
    EXPECT_TRUE(node.material_extra_data_refs.empty());
    EXPECT_EQ(node.active_material, -1);
    EXPECT_EQ(node.lod_data_ref, -1);
    EXPECT_EQ(node.switch_flags, 0u);
    EXPECT_EQ(node.switch_index, 0u);
}

TEST(NIF, RenderExtractionComposesParentTransforms) {
    NifFile nif;

    NifNode parent;
    parent.name = "Parent";
    parent.block_index = 0;
    parent.translation = {10.0f, 0.0f, 0.0f};
    parent.scale = 2.0f;
    parent.children = {1};

    NifNode child;
    child.name = "ChildMesh";
    child.type_name = "NiTriShape";
    child.block_index = 1;
    child.translation = {0.0f, 5.0f, 0.0f};
    child.scale = 1.0f;
    child.data_ref = 2;

    NifMesh mesh;
    mesh.block_index = 2;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {1.0f, 2.0f, 3.0f};
    mesh.vertices[0].normal = {0.0f, 1.0f, 0.0f};
    mesh.vertices[1].position = {2.0f, 2.0f, 3.0f};
    mesh.vertices[1].normal = {0.0f, 1.0f, 0.0f};
    mesh.vertices[2].position = {1.0f, 3.0f, 3.0f};
    mesh.vertices[2].normal = {0.0f, 1.0f, 0.0f};
    mesh.triangles.push_back({0, 1, 2});

    nif.nodes = {parent, child};
    nif.meshes = {mesh};

    auto extracted = extractNifRenderGeometry(nif);
    ASSERT_EQ(extracted.meshes.size(), 1u);
    ASSERT_EQ(extracted.meshes[0].vertices.size(), 3u);
    EXPECT_FLOAT_EQ(extracted.meshes[0].vertices[0].position[0], 12.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[0].vertices[0].position[1], 14.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[0].vertices[0].position[2], 6.0f);
    EXPECT_EQ(extracted.total_triangles, 1u);
}

TEST(NIF, RenderExtractionIgnoresOrphanMeshData) {
    NifFile nif;

    NifMesh mesh;
    mesh.block_index = 2;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {0.0f, 0.0f, 0.0f};
    mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
    mesh.triangles.push_back({0, 1, 2});
    nif.meshes = {mesh};

    auto extracted = extractNifRenderGeometry(nif);
    EXPECT_TRUE(extracted.meshes.empty());
    EXPECT_EQ(extracted.total_vertices, 0u);
    EXPECT_EQ(extracted.total_triangles, 0u);
}

TEST(NIF, RenderExtractionIncludesAlphaPropertyState) {
    NifFile nif;

    NifNode node;
    node.name = "AlphaPropertyMesh";
    node.block_index = 0;
    node.data_ref = 1;
    node.properties = {2, 3};

    NifMesh mesh;
    mesh.block_index = 1;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {0.0f, 0.0f, 0.0f};
    mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
    mesh.triangles.push_back({0, 1, 2});

    NifMaterial material;
    material.block_index = 2;
    material.alpha = 1.0f;

    NifAlphaProperty alpha;
    alpha.block_index = 3;
    alpha.flags = 0x0001;
    alpha.threshold = 0;

    nif.nodes = {node};
    nif.meshes = {mesh};
    nif.materials = {material};
    nif.alpha_properties = {alpha};

    auto extracted = extractNifRenderGeometry(nif);
    ASSERT_EQ(extracted.meshes.size(), 1u);
    EXPECT_TRUE(extracted.meshes[0].material.has_alpha_property);
    EXPECT_EQ(extracted.meshes[0].material.alpha_flags, 0x0001u);
    EXPECT_EQ(extracted.meshes[0].material.alpha_threshold, 0u);
}

TEST(NIF, RenderExtractionReportsInheritedPropertyCandidates) {
    NifFile nif;

    NifNode parent;
    parent.name = "RenderStateRoot";
    parent.type_name = "NiSortAdjustNode";
    parent.block_index = 0;
    parent.children = {1};
    parent.properties = {10, 11, 12};
    parent.has_sorting_mode = true;
    parent.sorting_mode = 1;

    NifNode child;
    child.name = "ChildMesh";
    child.type_name = "NiTriShape";
    child.block_index = 1;
    child.data_ref = 2;
    child.properties = {13, 14};

    NifMesh mesh;
    mesh.block_index = 2;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {0.0f, 0.0f, 0.0f};
    mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
    mesh.triangles.push_back({0, 1, 2});

    NifVertexColorProperty vertex_color;
    vertex_color.block_index = 10;
    vertex_color.flags = 0x0028;
    NifZBufferProperty z_buffer;
    z_buffer.block_index = 11;
    z_buffer.flags = 0x000F;
    NifAlphaProperty parent_alpha;
    parent_alpha.block_index = 12;
    parent_alpha.flags = 0x00ED;
    parent_alpha.threshold = 32;
    NifAlphaProperty child_alpha;
    child_alpha.block_index = 13;
    child_alpha.flags = 0x0201;
    child_alpha.threshold = 128;
    NifAlphaProperty duplicate_child_alpha;
    duplicate_child_alpha.block_index = 14;
    duplicate_child_alpha.flags = 0x0001;
    duplicate_child_alpha.threshold = 64;

    nif.nodes = {parent, child};
    nif.meshes = {mesh};
    nif.vertex_color_properties = {vertex_color};
    nif.z_buffer_properties = {z_buffer};
    nif.alpha_properties = {parent_alpha, child_alpha, duplicate_child_alpha};

    auto extracted = extractNifRenderGeometry(nif);
    ASSERT_EQ(extracted.meshes.size(), 1u);
    const auto& out = extracted.meshes[0];
    ASSERT_EQ(out.source_node_chain.size(), 2u);
    EXPECT_EQ(out.source_node_chain[0].block_index, 1u);
    EXPECT_EQ(out.source_node_chain[1].block_index, 0u);

    // Legacy active alpha remains direct and therefore behavior-neutral.
    EXPECT_TRUE(out.material.has_alpha_property);
    EXPECT_EQ(out.material.alpha_flags, 0x0201u);
    EXPECT_EQ(out.material.direct_property_sources.alpha.inheritance_depth, 0u);

    const auto& resolved = out.material.resolved_state;
    EXPECT_TRUE(resolved.has_alpha);
    EXPECT_EQ(resolved.alpha_flags, 0x0201u);
    EXPECT_EQ(resolved.sources.alpha.owner_node_block, 1u);
    EXPECT_EQ(resolved.sources.alpha.inheritance_depth, 0u);
    EXPECT_EQ(resolved.sources.alpha.duplicates_on_owner, 1u);
    EXPECT_TRUE(resolved.has_vertex_color);
    EXPECT_EQ(resolved.vertex_color_flags, 0x0028u);
    EXPECT_EQ(resolved.sources.vertex_color.owner_node_block, 0u);
    EXPECT_EQ(resolved.sources.vertex_color.inheritance_depth, 1u);
    EXPECT_TRUE(resolved.has_z_buffer);
    EXPECT_EQ(resolved.z_buffer_flags, 0x000Fu);
    EXPECT_TRUE(resolved.has_sort_adjust);
    EXPECT_EQ(resolved.sort_adjust_node_block, 0u);
    EXPECT_EQ(resolved.sort_adjust_inheritance_depth, 1u);
    EXPECT_EQ(resolved.sorting_mode, 1u);
}

TEST(NIF, RenderExtractionDiagnosesCyclesAndMultipleParents) {
    NifFile nif;

    NifNode root_a;
    root_a.name = "RootA";
    root_a.type_name = "NiNode";
    root_a.block_index = 0;
    root_a.children = {2};

    NifNode root_b;
    root_b.name = "RootB";
    root_b.type_name = "NiNode";
    root_b.block_index = 1;
    root_b.children = {2};

    NifNode mesh_node;
    mesh_node.name = "CycleMesh";
    mesh_node.type_name = "NiTriShape";
    mesh_node.block_index = 2;
    mesh_node.data_ref = 3;
    mesh_node.children = {0}; // malformed cycle back to RootA

    NifMesh mesh;
    mesh.block_index = 3;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {0.0f, 0.0f, 0.0f};
    mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
    mesh.triangles.push_back({0, 1, 2});

    nif.nodes = {root_a, root_b, mesh_node};
    nif.meshes = {mesh};

    auto extracted = extractNifRenderGeometry(nif);
    ASSERT_EQ(extracted.meshes.size(), 1u);
    EXPECT_TRUE(extracted.meshes[0].parent_cycle_detected);
    EXPECT_TRUE(extracted.meshes[0].multiple_parents_detected);
    ASSERT_EQ(extracted.meshes[0].source_node_chain.size(), 2u);
}

TEST(NIF, RenderExtractionAppliesRangeLODDataToRenderableChildren) {
    NifFile nif;

    NifNode lod;
    lod.name = "LOD";
    lod.type_name = "NiLODNode";
    lod.block_index = 0;
    lod.translation = {10.0f, 0.0f, 0.0f};
    lod.children = {1, 2};
    lod.lod_data_ref = 5;

    NifNode near_node;
    near_node.name = "Near";
    near_node.type_name = "NiTriShape";
    near_node.block_index = 1;
    near_node.data_ref = 3;

    NifNode far_node;
    far_node.name = "Far";
    far_node.type_name = "NiTriShape";
    far_node.block_index = 2;
    far_node.data_ref = 4;

    NifMesh near_mesh;
    near_mesh.block_index = 3;
    near_mesh.vertices.resize(3);
    near_mesh.vertices[0].position = {0.0f, 0.0f, 0.0f};
    near_mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
    near_mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
    near_mesh.triangles.push_back({0, 1, 2});

    NifMesh far_mesh = near_mesh;
    far_mesh.block_index = 4;

    NifRangeLODData ranges;
    ranges.block_index = 5;
    ranges.center = {1.0f, 2.0f, 3.0f};
    ranges.ranges = {{0.0f, 75.0f}, {75.0f, 150.0f}};

    nif.nodes = {lod, near_node, far_node};
    nif.meshes = {near_mesh, far_mesh};
    nif.range_lod_data = {ranges};

    auto extracted = extractNifRenderGeometry(nif);
    ASSERT_EQ(extracted.meshes.size(), 2u);

    EXPECT_TRUE(extracted.meshes[0].has_lod_range);
    EXPECT_EQ(extracted.meshes[0].lod_parent_block, 0u);
    EXPECT_EQ(extracted.meshes[0].lod_level, 0u);
    EXPECT_FLOAT_EQ(extracted.meshes[0].lod_near, 0.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[0].lod_far, 75.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[0].lod_center[0], 11.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[0].lod_center[1], 2.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[0].lod_center[2], 3.0f);

    EXPECT_TRUE(extracted.meshes[1].has_lod_range);
    EXPECT_EQ(extracted.meshes[1].lod_parent_block, 0u);
    EXPECT_EQ(extracted.meshes[1].lod_level, 1u);
    EXPECT_FLOAT_EQ(extracted.meshes[1].lod_near, 75.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[1].lod_far, 150.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[1].lod_center[0], 11.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[1].lod_center[1], 2.0f);
    EXPECT_FLOAT_EQ(extracted.meshes[1].lod_center[2], 3.0f);
}

// A parent moved to x=10 and turned 90 degrees about Z, over an LOD node with one range
// and two children.
NifFile moved_lod_model() {
    NifFile nif;
    NifNode parent;
    parent.type_name = "NiNode";
    parent.block_index = 0;
    parent.translation = {10.0f, 0.0f, 0.0f};
    parent.rotation = {0.0f, 0.0f, std::sqrt(0.5f), std::sqrt(0.5f)};
    parent.children = {1};
    NifNode lod;
    lod.type_name = "NiLODNode";
    lod.block_index = 1;
    lod.children = {2, 3};
    lod.lod_data_ref = 6;
    NifNode high, low;
    high.type_name = low.type_name = "NiTriShape";
    high.name = "High";
    low.name = "Low";
    high.block_index = 2;
    low.block_index = 3;
    high.data_ref = 4;
    low.data_ref = 5;
    NifMesh mesh;
    mesh.vertices.resize(3);
    mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
    for (auto& v : mesh.vertices) v.normal = {1.0f, 0.0f, 0.0f};
    mesh.triangles = {{0, 1, 2}, {0, 1, 9}};   // the second one points past the vertices
    mesh.block_index = 4;
    NifMesh mesh2 = mesh;
    mesh2.block_index = 5;
    NifRangeLODData ranges;
    ranges.block_index = 6;
    ranges.ranges = {{0.0f, 100.0f}};
    nif.nodes = {parent, lod, high, low};
    nif.meshes = {mesh, mesh2};
    nif.range_lod_data = {ranges};
    return nif;
}

TEST(NIF, SimpleExtractionAppliesNodeTransforms) {
    auto r = extractNifGeometry(moved_lod_model(), 0, 0, 5.0f, 2.0f);
    ASSERT_EQ(r.meshes.size(), 2u);
    const auto& m = r.meshes[0];
    EXPECT_EQ(m.name, "High");
    EXPECT_EQ(m.block_index, 4u);
    ASSERT_EQ(m.vertices.size(), 9u);
    // Vertex (1,0,0) turns to (0,1,0), moves to (10,1,0), then scale 2 and z + 5.
    EXPECT_NEAR(m.vertices[3], 20.0f, 1e-4f);
    EXPECT_NEAR(m.vertices[4], 2.0f, 1e-4f);
    EXPECT_NEAR(m.vertices[5], 5.0f, 1e-4f);
    EXPECT_NEAR(m.normals[0], 0.0f, 1e-5f);
    EXPECT_NEAR(m.normals[1], 1.0f, 1e-5f);
    EXPECT_EQ(m.indices.size(), 3u);
    EXPECT_EQ(r.total_triangles, 2u);   // one good triangle in each mesh
}

TEST(NIF, ExtractionMarksLodChildrenPastTheLastRange) {
    NifFile nif = moved_lod_model();
    auto r = extractNifRenderGeometry(nif);
    ASSERT_EQ(r.meshes.size(), 2u);
    EXPECT_TRUE(r.meshes[0].has_lod_range);
    EXPECT_FALSE(r.meshes[0].lod_never_drawn);
    EXPECT_FALSE(r.meshes[1].has_lod_range);
    EXPECT_TRUE(r.meshes[1].lod_never_drawn);
    EXPECT_EQ(r.meshes[1].lod_level, 1u);
    auto simple = extractNifGeometry(nif);
    EXPECT_FALSE(simple.meshes[0].lod_never_drawn);
    EXPECT_TRUE(simple.meshes[1].lod_never_drawn);
    EXPECT_EQ(simple.meshes[1].lod_level, 1u);
}

TEST(NIF, RenderExtractionCarriesSkinInfluences) {
    NifFile nif;

    NifNode root;
    root.name = "SkeletonRoot";
    root.type_name = "NiNode";
    root.block_index = 0;
    root.children = {1, 2, 3};

    NifNode bone_a;
    bone_a.name = "BoneA";
    bone_a.type_name = "NiNode";
    bone_a.block_index = 1;

    NifNode bone_b;
    bone_b.name = "BoneB";
    bone_b.type_name = "NiNode";
    bone_b.block_index = 2;

    NifNode mesh_node;
    mesh_node.name = "SkinnedMesh";
    mesh_node.type_name = "NiTriShape";
    mesh_node.block_index = 3;
    mesh_node.data_ref = 4;
    mesh_node.skin_instance_ref = 5;

    NifMesh mesh;
    mesh.block_index = 4;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {0.0f, 0.0f, 0.0f};
    mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
    mesh.triangles.push_back({0, 1, 2});

    NifSkinInstance skin_instance;
    skin_instance.block_index = 5;
    skin_instance.data_ref = 6;
    skin_instance.skeleton_root_ref = 0;
    skin_instance.bone_refs = {1, 2};

    NifSkinData skin_data;
    skin_data.block_index = 6;
    skin_data.bones.resize(2);
    skin_data.bones[0].weights = {{0, 1.0f}, {1, 0.25f}};
    skin_data.bones[1].weights = {{1, 0.75f}, {2, 1.0f}};

    nif.nodes = {root, bone_a, bone_b, mesh_node};
    nif.meshes = {mesh};
    nif.skin_instances = {skin_instance};
    nif.skin_data = {skin_data};

    auto extracted = extractNifRenderGeometry(nif);
    ASSERT_EQ(extracted.meshes.size(), 1u);
    const auto& out = extracted.meshes[0];
    EXPECT_TRUE(out.is_skinned);
    EXPECT_EQ(out.skin_instance_block, 5u);
    EXPECT_EQ(out.skeleton_root_block, 0);
    ASSERT_EQ(out.skin_bone_node_blocks.size(), 2u);
    EXPECT_EQ(out.skin_bone_node_blocks[0], 1);
    EXPECT_EQ(out.skin_bone_node_blocks[1], 2);
    ASSERT_EQ(out.skin_bone_names.size(), 2u);
    EXPECT_EQ(out.skin_bone_names[0], "BoneA");
    EXPECT_EQ(out.skin_bone_names[1], "BoneB");
    ASSERT_EQ(out.vertex_influences.size(), 3u);
    ASSERT_EQ(out.vertex_influences[0].size(), 1u);
    EXPECT_EQ(out.vertex_influences[0][0].bone_index, 0u);
    EXPECT_FLOAT_EQ(out.vertex_influences[0][0].weight, 1.0f);
    ASSERT_EQ(out.vertex_influences[1].size(), 2u);
    EXPECT_EQ(out.vertex_influences[1][0].bone_index, 1u);
    EXPECT_FLOAT_EQ(out.vertex_influences[1][0].weight, 0.75f);
    EXPECT_EQ(out.vertex_influences[1][1].bone_index, 0u);
    EXPECT_FLOAT_EQ(out.vertex_influences[1][1].weight, 0.25f);
    ASSERT_EQ(out.vertex_influences[2].size(), 1u);
    EXPECT_EQ(out.vertex_influences[2][0].bone_index, 1u);
    EXPECT_FLOAT_EQ(out.vertex_influences[2][0].weight, 1.0f);
}

TEST(NIF, RenderExtractionCarriesSkinPartitionInfluences) {
    NifFile nif;

    NifNode root;
    root.name = "SkeletonRoot";
    root.type_name = "NiNode";
    root.block_index = 0;
    root.children = {1, 2, 3};
    NifNode bone_a;
    bone_a.name = "BoneA";
    bone_a.type_name = "NiNode";
    bone_a.block_index = 1;
    NifNode bone_b;
    bone_b.name = "BoneB";
    bone_b.type_name = "NiNode";
    bone_b.block_index = 2;
    NifNode mesh_node;
    mesh_node.name = "PartitionedMesh";
    mesh_node.type_name = "NiTriShape";
    mesh_node.block_index = 3;
    mesh_node.data_ref = 4;
    mesh_node.skin_instance_ref = 5;

    NifMesh mesh;
    mesh.block_index = 4;
    mesh.vertices.resize(3);
    mesh.triangles.push_back({0, 1, 2});

    NifSkinInstance instance;
    instance.block_index = 5;
    instance.data_ref = 6;
    instance.skin_partition_ref = 7;
    instance.skeleton_root_ref = 0;
    instance.bone_refs = {1, 2};
    NifSkinData data;
    data.block_index = 6;
    data.has_vertex_weights = false;
    data.bones.resize(2);

    NifSkinPartition partition;
    partition.block_index = 7;
    NifSkinPartitionBlock block;
    block.num_vertices = 3;
    block.num_weights_per_vertex = 2;
    block.bones = {1, 0};
    block.has_vertex_map = true;
    block.vertex_map = {2, 0, 1};
    block.has_vertex_weights = true;
    block.vertex_weights = {
        1.0f, 0.0f,
        0.25f, 0.75f,
        0.0f, 1.0f
    };
    block.has_bone_indices = true;
    block.bone_indices = {
        0, 1,
        0, 1,
        0, 1
    };
    partition.partitions.push_back(block);

    nif.nodes = {root, bone_a, bone_b, mesh_node};
    nif.meshes = {mesh};
    nif.skin_instances = {instance};
    nif.skin_data = {data};
    nif.skin_partitions = {partition};

    auto extracted = extractNifRenderGeometry(nif);
    ASSERT_EQ(extracted.meshes.size(), 1u);
    const auto& influences = extracted.meshes[0].vertex_influences;
    ASSERT_EQ(influences.size(), 3u);
    ASSERT_EQ(influences[0].size(), 2u);
    EXPECT_EQ(influences[0][0].bone_index, 0u);
    EXPECT_FLOAT_EQ(influences[0][0].weight, 0.75f);
    EXPECT_EQ(influences[0][1].bone_index, 1u);
    EXPECT_FLOAT_EQ(influences[0][1].weight, 0.25f);
    ASSERT_EQ(influences[1].size(), 1u);
    EXPECT_EQ(influences[1][0].bone_index, 0u);
    EXPECT_FLOAT_EQ(influences[1][0].weight, 1.0f);
    ASSERT_EQ(influences[2].size(), 1u);
    EXPECT_EQ(influences[2][0].bone_index, 1u);
    EXPECT_FLOAT_EQ(influences[2][0].weight, 1.0f);
}

// ---- Round-trip (nif_write) ----

#include "gamebryo/nif/nif_writer.h"

TEST(NIF, RoundTripMinimalByteIdentical) {
    auto data = build_minimal_nif();
    auto nif = nif_parse(data);
    EXPECT_EQ(nif_write(nif), data);
}

TEST(NIF, RoundTripNiNodeByteIdentical) {
    auto [data, block_size] = build_ninode_nif();
    auto nif = nif_parse(data);
    ASSERT_EQ(nif.block_data.size(), 1u);
    EXPECT_EQ(nif.block_data[0].size(), block_size);
    EXPECT_EQ(nif_write(nif), data);
}

TEST(NIF, RoundTripPreservesContainerFields) {
    auto [data, block_size] = build_ninode_nif();
    (void)block_size;
    auto nif = nif_parse(data);
    EXPECT_EQ(nif.header_line, "Gamebryo File Format, Version 20.3.0.9\n");
    EXPECT_EQ(nif.endian, 1);
    EXPECT_TRUE(nif.roots.empty()); // test fixtures write Num Roots = 0
    // A parse of the writer's output must equal a parse of the original.
    auto reparsed = nif_parse(nif_write(nif));
    EXPECT_EQ(reparsed.block_types, nif.block_types);
    EXPECT_EQ(reparsed.string_table, nif.string_table);
    EXPECT_EQ(reparsed.block_data, nif.block_data);
}
