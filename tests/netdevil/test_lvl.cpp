#include <gtest/gtest.h>
#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/zone/lvl/lvl_writer.h"
#include "netdevil/zone/lvl/lvl_json.h"
#include "netdevil/common/ldf/ldf_reader.h"

#include <cstring>
#include <string>
#include <vector>

using namespace lu::assets;

namespace {

struct Bytes {
    std::vector<uint8_t> data;
    void u8(uint8_t v) { data.push_back(v); }
    void u16(uint16_t v) { put(&v, 2); }
    void u32(uint32_t v) { put(&v, 4); }
    void u64(uint64_t v) { put(&v, 8); }
    void f32(float v) { put(&v, 4); }
    void floats(int n, float v = 0.0f) { for (int i = 0; i < n; ++i) f32(v); }
    void wstr32(const std::u16string& s) {
        u32(static_cast<uint32_t>(s.size()));
        for (char16_t c : s) u16(static_cast<uint16_t>(c));
    }
    void put(const void* p, size_t n) {
        auto b = static_cast<const uint8_t*>(p);
        data.insert(data.end(), b, b + n);
    }
    void patch_u32(size_t at, uint32_t v) { std::memcpy(data.data() + at, &v, 4); }
};

// Opens a CHNK chunk (header + 12 bytes of 0xCD before the data, as the editor writes
// them); returns the position of the size field.
size_t begin_chunk(Bytes& b, uint32_t id) {
    b.u32(LVL_CHUNK_MAGIC);
    b.u32(id);
    b.u16(1);
    b.u16(1);
    size_t size_pos = b.data.size();
    b.u32(0);
    b.u32(0);
    for (int i = 0; i < 12; ++i) b.u8(0xCD);
    b.patch_u32(size_pos + 4, static_cast<uint32_t>(b.data.size()));
    return size_pos;
}

// Pads with 0xCD (at least one byte) to a 16-byte boundary and fills in the size.
void end_chunk(Bytes& b, size_t size_pos) {
    size_t chunk_pos = size_pos - 12;
    do { b.u8(0xCD); } while ((b.data.size() - chunk_pos) % 16 != 0);
    b.patch_u32(size_pos, static_cast<uint32_t>(b.data.size() - chunk_pos));
}

void write_v40_object(Bytes& b, const std::u16string& config) {
    b.u64(12345);      // object_id
    b.u32(1000);       // lot
    b.u32(0);          // node type (version >= 38)
    b.u32(0);          // glom id (version >= 32)
    b.f32(1.0f); b.f32(2.0f); b.f32(3.0f);              // position
    b.f32(1.0f); b.f32(0.0f); b.f32(0.0f); b.f32(0.0f); // rotation (WXYZ)
    b.f32(1.5f);       // scale
    b.wstr32(config);
    b.u32(0);          // render technique count (version >= 7)
}

// A chunked version-40 file: FIB + one object chunk (no environment, no particles).
std::vector<uint8_t> build_test_lvl(const std::u16string& config = u"",
                                    bool extra_byte_in_chunk = false) {
    Bytes b;
    size_t fib = begin_chunk(b, 1000);
    b.u32(40);   // version
    b.u32(7);    // revision
    b.u32(0);    // environment chunk offset
    size_t ofs_obj = b.data.size();
    b.u32(0);    // object chunk offset
    b.u32(0);    // particle chunk offset
    end_chunk(b, fib);

    b.patch_u32(ofs_obj, static_cast<uint32_t>(b.data.size()));
    size_t obj = begin_chunk(b, 2001);
    b.u32(1);
    write_v40_object(b, config);
    if (extra_byte_in_chunk) b.u8(0x42);
    end_chunk(b, obj);
    return b.data;
}

// Old (unchunked) header + lighting + skydome for `version`.
void write_old_head(Bytes& b, uint16_t version, uint8_t no_editor_settings = 0) {
    b.u16(version);
    b.u16(version);
    if (version >= 32) b.u8(no_editor_settings);
    if (version >= 37) b.u32(99);                   // revision
    if (version >= 45) b.f32(0.0f);                 // blend time
    b.floats(9, 0.5f);                              // ambient, specular, upper hemi
    b.f32(10.0f); b.f32(20.0f); b.f32(30.0f);       // light position (a vec3 in every version)
    if (version >= 31) {
        if (version < 39) b.floats(2);              // fog near/far
        else b.floats(12);                          // min/max draw distances
        if (version >= 40) b.u32(0);                // cull settings
        b.floats(3);                                // fog colour
    }
    if (version >= 36) b.floats(3);                 // directional
    if (version < 42) {
        b.floats(3);                                // spawn position
        if (version >= 33) b.floats(4);             // spawn rotation
    }
    b.u32(4); b.put("a.nf", 4);                     // skydome
    if (version >= 34) for (int i = 0; i < 5; ++i) b.u32(0);
    if (version >= 37 && no_editor_settings == 0) { b.u32(4); b.u32(0); }  // editor: no colours
}

} // anonymous namespace

TEST(LVL, ParseSingleObject) {
    auto data = build_test_lvl();
    auto lvl = lvl_parse(data);

    EXPECT_EQ(lvl.version, 40u);
    EXPECT_EQ(lvl.revision, 7u);
    ASSERT_EQ(lvl.objects.size(), 1u);

    const auto& obj = lvl.objects[0];
    EXPECT_EQ(obj.object_id, 12345u);
    EXPECT_EQ(obj.lot, 1000u);
    EXPECT_FLOAT_EQ(obj.position.x, 1.0f);
    EXPECT_FLOAT_EQ(obj.position.y, 2.0f);
    EXPECT_FLOAT_EQ(obj.position.z, 3.0f);
    EXPECT_FLOAT_EQ(obj.rotation.w, 1.0f);
    EXPECT_FLOAT_EQ(obj.rotation.x, 0.0f);
    EXPECT_FLOAT_EQ(obj.scale, 1.5f);
    EXPECT_EQ(lvl_write(lvl), data);
}

TEST(LVL, EmptyDataThrows) {
    std::vector<uint8_t> empty;
    EXPECT_THROW(lvl_parse(empty), LvlError);
}

TEST(LVL, NonPaddingByteInChunkThrows) {
    EXPECT_THROW(lvl_parse(build_test_lvl(u"", true)), LvlError);
}

TEST(LVL, ConfigIsLosslessUtf16AndSplitLikeTheClient) {
    // ',' separates entries like '\n'; '\r' stays in the value; non-ASCII survives.
    auto data = build_test_lvl(u"a=0:x\r\nb=1:5,name=0:café\U0001F600,c=o:gf,d");
    auto lvl = lvl_parse(data);
    const auto& obj = lvl.objects[0];
    ASSERT_EQ(obj.config.size(), 4u);
    EXPECT_EQ(obj.config[0].raw_value, "x\r");
    EXPECT_EQ(obj.config[1].key, "b");
    EXPECT_EQ(obj.config[2].raw_value, "caf\xC3\xA9\xF0\x9F\x98\x80");
    EXPECT_EQ(obj.config[3].key, "c");       // _wtoi("o") is 0: a wide string "gf"
    EXPECT_EQ(obj.config[3].type, LdfType::WString);
    EXPECT_EQ(obj.config[3].raw_value, "gf");
    EXPECT_EQ(lvl_write(lvl), data);          // the text itself is written back verbatim
}

TEST(LVL, EditedConfigIsRebuilt) {
    auto lvl = lvl_parse(build_test_lvl(u"a=1:5"));
    auto& e = lvl.objects[0].config[0];
    e.raw_value = "6";
    e.value = ldf_parse_value(e.type, e.raw_value);
    auto again = lvl_parse(lvl_write(lvl));
    EXPECT_EQ(again.objects[0].config_text, "a=1:6");
    EXPECT_EQ(std::get<int32_t>(again.objects[0].config[0].value), 6);
}

TEST(LVL, ConfigEditToOnlyOneOfValueAndTextThrows) {
    // Editing the typed value but not its text (or the reverse) used to be dropped
    // silently (the writer used the text); now the writer refuses.
    auto lvl = lvl_parse(build_test_lvl(u"a=1:5"));
    lvl.objects[0].config[0].value = int32_t(6);
    EXPECT_THROW(lvl_write(lvl), std::invalid_argument);
    lvl = lvl_parse(build_test_lvl(u"a=1:5"));
    lvl.objects[0].config[0].raw_value = "6";
    EXPECT_THROW(lvl_write(lvl), std::invalid_argument);
}

TEST(LVL, JsonConfigHasOnePlaceToEdit) {
    auto data = build_test_lvl(u"a=1:5\nb=0:x");
    nlohmann::json j = lvl_parse(data);
    auto& obj = j["objects"][0];
    EXPECT_FALSE(obj.contains("config_text"));
    EXPECT_EQ(lvl_write(j.get<LvlFile>()), data);

    obj["config"][0]["raw_value"] = "6";
    EXPECT_EQ(j.get<LvlFile>().objects[0].config_text, "a=1:6\nb=0:x");

    // Both, and different: refused, not silently decided.
    obj["config_text"] = "a=1:7\nb=0:x";
    EXPECT_THROW(j.get<LvlFile>(), LvlError);

    // The text alone.
    obj.erase("config");
    auto lvl = j.get<LvlFile>();
    ASSERT_EQ(lvl.objects[0].config.size(), 2u);
    EXPECT_EQ(lvl_parse(lvl_write(lvl)).objects[0].config_text, "a=1:7\nb=0:x");
}

TEST(LVL, JsonKeepsConfigTextItsEntriesCannotGiveBack) {
    auto data = build_test_lvl(u"a=1:5,b=0:x\n");
    nlohmann::json j = lvl_parse(data);
    EXPECT_EQ(j["objects"][0]["config_text"], "a=1:5,b=0:x\n");
    EXPECT_EQ(lvl_write(j.get<LvlFile>()), data);
}

TEST(LVL, OldV36HasNoRevisionAndALightPosition) {
    Bytes b;
    write_old_head(b, 36);
    b.u32(0);  // objects
    b.u32(0);  // sounds
    b.u32(0);  // particles
    auto lvl = lvl_parse(b.data);
    EXPECT_TRUE(lvl.old_format);
    EXPECT_EQ(lvl.revision, 0u);
    EXPECT_FALSE(lvl.environment.has_editor);
    EXPECT_FLOAT_EQ(lvl.environment.lighting.position.y, 20.0f);
    EXPECT_EQ(lvl_write(lvl), b.data);
}

TEST(LVL, OldV37NoEditorSettingsFlagSkipsTheEditorBlock) {
    Bytes b;
    write_old_head(b, 37, 1);  // no editor settings follow
    b.u32(0); b.u32(0); b.u32(0);
    auto lvl = lvl_parse(b.data);
    EXPECT_EQ(lvl.revision, 99u);
    EXPECT_EQ(lvl.no_editor_settings, 1);
    EXPECT_FALSE(lvl.environment.has_editor);
    EXPECT_EQ(lvl_write(lvl), b.data);
}

TEST(LVL, OldV35SoundsHaveAConfigString) {
    Bytes b;
    write_old_head(b, 35);
    b.u32(0);                                     // objects
    b.u32(1);                                     // one sound
    b.f32(1.0f); b.f32(2.0f); b.f32(3.0f);
    b.wstr32(u"soundName=0:amb");
    b.u32(0);                                     // particles
    auto lvl = lvl_parse(b.data);
    ASSERT_EQ(lvl.old_env_blocks.size(), 1u);
    EXPECT_EQ(lvl.old_env_blocks[0].config_text, "soundName=0:amb");
    EXPECT_EQ(lvl_write(lvl), b.data);
}

TEST(LVL, OldV34SoundsHaveAFixedName) {
    Bytes b;
    write_old_head(b, 34);
    b.u32(0);                                     // objects
    b.u32(1);                                     // one sound
    b.floats(3);
    std::vector<uint8_t> name(520, 0);
    name[0] = 'a'; name[2] = 'b'; name[100] = 0x77;  // junk after the terminator survives
    b.put(name.data(), name.size());
    auto lvl = lvl_parse(b.data);  // file ends before the particles: allowed before 44
    ASSERT_EQ(lvl.old_env_blocks.size(), 1u);
    EXPECT_EQ(lvl.old_env_blocks[0].old_name, "ab");
    EXPECT_FALSE(lvl.has_particles);
    EXPECT_EQ(lvl_write(lvl), b.data);
}

TEST(LVL, OldFileEndingInsideAnObjectKeepsTheObjectsBefore) {
    Bytes b;
    write_old_head(b, 43);
    b.u32(5);                                     // claims five objects
    write_v40_object(b, u"x=0:1");
    b.u64(777); b.u32(5);                         // and ends inside the second
    auto lvl = lvl_parse(b.data);
    EXPECT_TRUE(lvl.objects_truncated);
    EXPECT_EQ(lvl.objects_declared_count, 5u);
    EXPECT_EQ(lvl.objects.size(), 1u);
    EXPECT_EQ(lvl_write(lvl), b.data);
}

TEST(LVL, ParticlesStopAtTheFirstWithNoEffectNames) {
    Bytes b;
    write_old_head(b, 43);
    b.u32(0); b.u32(0);                           // objects, sounds
    b.u32(3);                                     // three particles declared
    auto particle = [&](const std::u16string& names) {
        b.u16(0xFFFF);                            // priority -1 (signed)
        b.floats(7);
        b.wstr32(names);
        b.u16(0);
    };
    particle(u"fx.psb");
    particle(u"");
    particle(u"never_read.psb");
    auto lvl = lvl_parse(b.data);
    ASSERT_EQ(lvl.particles.size(), 2u);
    EXPECT_EQ(lvl.particles[0].priority, -1);
    EXPECT_EQ(lvl.particles_declared_count, 3u);
    EXPECT_FALSE(lvl.particles_unread_tail.empty());
    EXPECT_EQ(lvl_write(lvl), b.data);
}

TEST(LVL, NodeTypeIsKeptRaw) {
    Bytes b;
    write_old_head(b, 43);
    b.u32(1);
    b.u64(1); b.u32(2);
    b.u32(42);                                    // node type out of the client's 0..10
    b.u32(0); b.floats(8); b.wstr32(u""); b.u32(0);
    b.u32(0); b.u32(0);
    auto lvl = lvl_parse(b.data);
    EXPECT_EQ(static_cast<uint32_t>(lvl.objects[0].node_type), 42u);
    EXPECT_EQ(lvl_client_node_type(lvl.objects[0].node_type), LvlNodeType::Building);
    EXPECT_EQ(lvl_write(lvl), b.data);
}

// ── Re-verification (corpus-driven) ──────────────────────────────────────────

TEST(LVL, JsonRoundTripKeepsOldLayoutFiles) {
    // The JSON form used to drop every old-layout field (old_format, the header's second
    // u16, the sounds, truncation and unread tails), so zone2json/json2zone turned an old
    // file into a different, chunked one.
    Bytes b;
    write_old_head(b, 43);
    b.u32(1);                                     // one object
    write_v40_object(b, u"x=0:1");
    b.u32(1);                                     // one sound
    b.f32(1.0f); b.f32(2.0f); b.f32(3.0f);
    b.wstr32(u"soundName=0:amb");
    b.u32(0);                                     // particles
    auto lvl = lvl_parse(b.data);
    nlohmann::json j = lvl;
    auto back = j.get<LvlFile>();
    EXPECT_TRUE(back.old_format);
    ASSERT_EQ(back.old_env_blocks.size(), 1u);
    EXPECT_EQ(lvl_write(back), b.data);
}

TEST(LVL, JsonRoundTripKeepsTruncationAndFixedNames) {
    Bytes b;
    write_old_head(b, 34);
    b.u32(0);                                     // objects
    b.u32(1);                                     // one sound with a fixed name
    b.floats(3);
    std::vector<uint8_t> name(520, 0);
    name[0] = 'a'; name[100] = 0x77;
    b.put(name.data(), name.size());
    auto data = b.data;
    nlohmann::json j = lvl_parse(data);
    EXPECT_EQ(lvl_write(j.get<LvlFile>()), data);

    Bytes t;
    write_old_head(t, 43);
    t.u32(5);
    write_v40_object(t, u"x=0:1");
    t.u64(777); t.u32(5);
    nlohmann::json jt = lvl_parse(t.data);
    EXPECT_EQ(lvl_write(jt.get<LvlFile>()), t.data);
}

TEST(LVL, ChunkHeaderVersionsAreKept) {
    auto data = build_test_lvl(u"a=1:5");
    data[8] = 3;   // FIB header_version
    data[10] = 4;  // FIB data_version
    auto lvl = lvl_parse(data);
    EXPECT_EQ(lvl.fib_chunk.header_version, 3);
    EXPECT_EQ(lvl.fib_chunk.data_version, 4);
    EXPECT_EQ(lvl_write(lvl), data);
}

TEST(LVL, BytesNoChunkCoversThrow) {
    auto data = build_test_lvl();
    data[25] = 0x00;  // inside the 12 filler bytes after the FIB header
    EXPECT_THROW(lvl_parse(data), LvlError);

    // A gap between the FIB and the object chunk.
    auto gap = build_test_lvl();
    uint32_t ofs_obj;
    std::memcpy(&ofs_obj, gap.data() + 32 + 12, 4);
    gap.insert(gap.begin() + ofs_obj, 16, 0xCD);
    ofs_obj += 16;
    std::memcpy(gap.data() + 32 + 12, &ofs_obj, 4);
    uint32_t data_ofs;
    std::memcpy(&data_ofs, gap.data() + ofs_obj + 16, 4);
    data_ofs += 16;
    std::memcpy(gap.data() + ofs_obj + 16, &data_ofs, 4);
    EXPECT_THROW(lvl_parse(gap), LvlError);
}

TEST(LVL, EditsReachTheFile) {
    auto data = build_test_lvl(u"a=1:5");
    auto lvl = lvl_parse(data);
    lvl.objects[0].lot = 4242;
    lvl.objects[0].position.y = -7.0f;
    lvl.revision = 8;
    auto out = lvl_write(lvl);
    EXPECT_NE(out, data);
    auto back = lvl_parse(out);
    EXPECT_EQ(back.objects[0].lot, 4242u);
    EXPECT_FLOAT_EQ(back.objects[0].position.y, -7.0f);
    EXPECT_EQ(back.revision, 8u);
}

TEST(LVL, WriterRefusesSectionsTheLayoutLacks) {
    LvlFile chunked = lvl_parse(build_test_lvl());
    chunked.old_env_blocks.resize(1);  // sounds exist only in the old layout
    EXPECT_THROW(lvl_write(chunked), LvlError);

    Bytes b;
    write_old_head(b, 4);
    b.u32(0);  // objects; version 4 has no sound/particle sections
    LvlFile v4 = lvl_parse(b.data);
    v4.particles.resize(1);
    EXPECT_THROW(lvl_write(v4), LvlError);
}
