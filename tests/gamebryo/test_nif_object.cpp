// Tests for nif_object: field-level decode/encode of NIF blocks, and the
// container-level rejections in nif_parse (non-NIF data, damaged files,
// the skippable block-type bit).
#include <gtest/gtest.h>
#include "gamebryo/nif/nif_object.h"
#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_types.h"
#include "gamebryo/nif/nif_writer.h"

#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace lu::assets;

namespace {

constexpr uint32_t V20_3_0_9 = 0x14030009;
constexpr uint32_t V20_2_0_8 = 0x14020008;

struct Bytes {
    std::vector<uint8_t> d;
    void u8(uint8_t v) { d.push_back(v); }
    void u16(uint16_t v) { u8(v & 0xff); u8(v >> 8); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8((v >> (8 * i)) & 0xff); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void f32(float v) { uint32_t x; std::memcpy(&x, &v, 4); u32(x); }
    void str(const std::string& s) { d.insert(d.end(), s.begin(), s.end()); }
    void str32(const std::string& s) { u32(static_cast<uint32_t>(s.size())); str(s); }
};

// NiPSysBoxEmitter as LU stores it. NiPSysEmitter::LoadBinary (0x01111db0) reads no
// floats after the life span variation (nif.xml has two there).
std::vector<uint8_t> box_emitter() {
    Bytes b;
    b.i32(0); b.u32(2); b.i32(-1); b.u8(1);          // NiPSysModifier: name, order, target, active
    for (int i = 0; i < 6; ++i) b.f32(0.5f * i);     // speed .. planar angle variation
    for (int i = 0; i < 4; ++i) b.f32(1.0f);         // initial color
    b.f32(0.25f); b.f32(0.1f);                       // initial radius, radius variation
    b.f32(3.0f); b.f32(0.5f);                        // life span, variation
    b.i32(7);                                        // emitter object
    b.f32(10); b.f32(20); b.f32(30);                 // width, height, depth
    return b.d;
}

// NiExtraTextKeyExtraData: LU's class, whose LoadBinary (0x01243fd0) jumps straight
// to NiTextKeyExtraData::LoadBinary (0x011aeaa0).
std::vector<uint8_t> text_keys() {
    Bytes b;
    b.i32(-1);       // name
    b.u32(2);        // num text keys
    b.f32(0.0f); b.i32(0);
    b.f32(1.5f); b.i32(1);
    return b.d;
}

void expect_error(const std::function<void()>& fn, const std::string& needle) {
    try {
        fn();
        FAIL() << "expected NifError containing \"" << needle << "\"";
    } catch (const NifError& e) {
        EXPECT_NE(std::string(e.what()).find(needle), std::string::npos) << e.what();
    }
}

} // namespace

TEST(NifObject, SupportedVersions) {
    EXPECT_TRUE(nif_object_version_supported(V20_3_0_9));
    EXPECT_TRUE(nif_object_version_supported(V20_2_0_8));
    EXPECT_FALSE(nif_object_version_supported(0x14000005));
    EXPECT_FALSE(nif_object_version_supported(0x14020007));
    EXPECT_TRUE(nif_object_type_supported("NiTriShapeData"));
    EXPECT_FALSE(nif_object_type_supported("bhkRigidBody"));
}

TEST(NifObject, BoxEmitterDecodesWithoutExtraFloats) {
    auto bytes = box_emitter();
    for (uint32_t v : {V20_2_0_8, V20_3_0_9}) {
        NifObject o = nif_decode_object("NiPSysBoxEmitter", bytes, v);
        EXPECT_EQ(o.type, "NiPSysBoxEmitter");
        ASSERT_NE(o.find("Order"), nullptr);
        EXPECT_EQ(o.find("Order")->as_int(), 2);
        EXPECT_FLOAT_EQ(o.find("Life Span")->as_float(), 3.0f);
        EXPECT_EQ(o.find("Emitter Object")->as_int(), 7);
        EXPECT_FLOAT_EQ(o.find("Depth")->as_float(), 30.0f);
        EXPECT_EQ(nif_encode_object(o, v), bytes);
    }
    // The nif.xml layout (two more floats) is not LU's: those bytes are left over.
    auto longer = bytes;
    longer.resize(longer.size() + 8, 0);
    EXPECT_THROW(nif_decode_object("NiPSysBoxEmitter", longer, V20_3_0_9), NifError);
}

TEST(NifObject, ExtraTextKeysUseTextKeyLayout) {
    auto bytes = text_keys();
    NifObject a = nif_decode_object("NiExtraTextKeyExtraData", bytes, V20_3_0_9);
    NifObject b = nif_decode_object("NiTextKeyExtraData", bytes, V20_3_0_9);
    ASSERT_NE(a.find("Text Keys"), nullptr);
    const auto& keys = a.find("Text Keys")->list();
    ASSERT_EQ(keys.size(), 2u);
    EXPECT_FLOAT_EQ(keys[1].fields()[0].value.as_float(), 1.5f);
    EXPECT_EQ(keys[1].fields()[1].value.as_int(), 1);
    EXPECT_EQ(nif_encode_object(a, V20_3_0_9), bytes);
    EXPECT_EQ(nif_encode_object(b, V20_3_0_9), bytes);
}

TEST(NifObject, EditedFieldIsWritten) {
    NifObject o = nif_decode_object("NiPSysBoxEmitter", box_emitter(), V20_3_0_9);
    for (auto& f : o.fields)
        if (f.name == "Width") f.value.v = 99.0f;
    NifObject back = nif_decode_object("NiPSysBoxEmitter", nif_encode_object(o, V20_3_0_9),
                                       V20_3_0_9);
    EXPECT_FLOAT_EQ(back.find("Width")->as_float(), 99.0f);
}

TEST(NifObject, Errors) {
    auto bytes = box_emitter();
    expect_error([&] { nif_decode_object("bhkRigidBody", bytes, V20_3_0_9); }, "bhkRigidBody");
    EXPECT_THROW(nif_decode_object("NiPSysBoxEmitter", bytes, 0x14000005), NifError);
    std::vector<uint8_t> short_bytes(bytes.begin(), bytes.end() - 1);
    EXPECT_THROW(nif_decode_object("NiPSysBoxEmitter", short_bytes, V20_3_0_9), NifError);

    // A count that disagrees with its array is refused on encode.
    NifObject o = nif_decode_object("NiExtraTextKeyExtraData", text_keys(), V20_3_0_9);
    for (auto& f : o.fields)
        if (f.name == "Num Text Keys") f.value.v = int64_t{3};
    EXPECT_THROW(nif_encode_object(o, V20_3_0_9), NifError);

    // A missing field is refused on encode.
    NifObject p = nif_decode_object("NiPSysBoxEmitter", bytes, V20_3_0_9);
    p.fields.pop_back();
    EXPECT_THROW(nif_encode_object(p, V20_3_0_9), NifError);
}

// ---- Container rejections ----

TEST(NifContainer, RejectsNonNifData) {
    expect_error([] { nif_parse(std::vector<uint8_t>{}); }, "empty");
    std::string xml = "<?xml version=\"1.0\"?><LXFML versionMajor=\"5\">";
    expect_error([&] { nif_parse(std::vector<uint8_t>(xml.begin(), xml.end())); }, "not a NIF");
    std::vector<uint8_t> dds = {'D', 'D', 'S', ' ', 0x7c, 0, 0, 0};
    expect_error([&] { nif_parse(dds); }, "DDS");
    std::vector<uint8_t> chnk = {'C', 'H', 'N', 'K', 0, 0, 0, 0};
    expect_error([&] { nif_parse(chnk); }, "CHNK");
}

TEST(NifContainer, RejectsUnsupportedVersion) {
    Bytes b;
    b.str("Gamebryo File Format, Version 20.0.0.5\n");
    b.u32(0x14000005);
    expect_error([&] { nif_parse(b.d); }, "20.0.0.5 is not supported");
}

namespace {

// One-block NIF around `block`, with the given raw type index (may carry 0x8000).
std::vector<uint8_t> one_block_nif(const std::string& type, uint16_t type_index,
                                   const std::vector<uint8_t>& block, uint32_t declared_size) {
    Bytes b;
    b.str("Gamebryo File Format, Version 20.3.0.9\n");
    b.u32(V20_3_0_9); b.u8(1); b.u32(0); b.u32(1);
    b.u16(1); b.str32(type);
    b.u16(type_index);
    b.u32(declared_size);
    b.u32(0); b.u32(0);          // strings
    b.u32(0);                    // groups
    b.d.insert(b.d.end(), block.begin(), block.end());
    b.u32(0);                    // roots
    return b.d;
}

} // namespace

TEST(NifContainer, SkippableTypeBitIsMasked) {
    auto block = text_keys();
    auto data = one_block_nif("NiExtraTextKeyExtraData", 0x8000, block,
                              static_cast<uint32_t>(block.size()));
    NifFile nif = nif_parse(data);
    ASSERT_EQ(nif.objects.size(), 1u);
    EXPECT_EQ(nif.block_type_indices[0], 0x8000);   // stored as written
    EXPECT_EQ(nif.block_type(0), "NiExtraTextKeyExtraData");
    EXPECT_EQ(nif.objects[0].type, "NiExtraTextKeyExtraData");
    EXPECT_EQ(nif_write(nif), data);
}

TEST(NifContainer, RejectsTruncatedBlock) {
    auto block = text_keys();
    auto data = one_block_nif("NiTextKeyExtraData", 0, block,
                              static_cast<uint32_t>(block.size()) + 200);
    expect_error([&] { nif_parse(data); }, "truncated or damaged");
}

TEST(NifContainer, RejectsTrailingBytes) {
    auto block = text_keys();
    auto data = one_block_nif("NiTextKeyExtraData", 0, block, static_cast<uint32_t>(block.size()));
    data.push_back(0);
    EXPECT_THROW(nif_parse(data), NifError);
}

TEST(NifContainer, ObjectsMatchBlocks) {
    auto block = box_emitter();
    auto data = one_block_nif("NiPSysBoxEmitter", 0, block, static_cast<uint32_t>(block.size()));
    NifFile nif = nif_parse(data);
    ASSERT_EQ(nif.objects.size(), 1u);
    EXPECT_EQ(nif_encode_object(nif.objects[0], nif.version), nif.block_data[0]);
}
