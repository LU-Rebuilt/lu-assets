#include "forkparticle/psb/psb_reader.h"
#include "forkparticle/psb/psb_writer.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace lu::assets;

namespace {

std::vector<uint8_t> read_file(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

PsbAsset texture(const std::string& path) {
    PsbAsset a;
    a.type = static_cast<int32_t>(PsbAssetType::Texture);
    a.set_key(path);
    a.uv = {0.0f, 0.0f, 0.5f, 0.5f};
    return a;
}

// A file with every kind of pointed-at data, laid out by psb_relayout.
PsbFile make_full() {
    PsbFile p;
    p.particle_id = 7;
    p.life_min = 1.0f;
    p.life_var = 2.0f;
    p.num_burst = 90;
    p.blend_mode = static_cast<int32_t>(PsbBlendMode::Mode6);
    p.assets.push_back(texture("forkp/textures/dds/fire.dds"));
    p.assets.push_back(texture("forkp/textures/dds/smoke.dds"));
    p.emission_assets.push_back(PsbAsset{});
    PsbForce f;
    f.position = {1, 2, 3};
    f.strength = 5.0f;
    f.radius = 10.0f;
    f.type = 1.0f;
    p.forces.push_back(f);
    PsbChunk c;
    c.type = 3;
    c.version = PsbChunk::kCustomDataVersion;
    c.data.resize(PsbChunk::kCustomDataSize);
    int32_t id = 4;
    std::memcpy(c.data.data(), &id, 4);
    std::memcpy(c.data.data() + 8, "Custom Data", 11);
    float one = 1.0f;
    std::memcpy(c.data.data() + 0x130, &one, 4);
    p.custom_data.push_back(c);

    PsbAnimTrack tr;
    std::memcpy(tr.name.data(), "trk", 3);
    tr.flags = 0x800;
    for (uint32_t k = 0; k < 2; ++k) {
        PsbAnimKey key;
        key.frame = k * 10;
        key.info.emit_rate = 10.0f * (k + 1);
        key.info.assets.push_back(texture("forkp/textures/dds/fire.dds"));
        tr.keys.push_back(key);
    }
    p.anim_track.push_back(tr);

    PsbAsset ref;
    ref.set_key("child_emitter");
    p.ref_assets.push_back(ref);
    p.shader_assets.push_back(PsbAsset{});

    PsbPathCurve curve;
    curve.length = 4.0f;
    curve.points = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
    curve.segments = {{1, 0, 0}, {1, 0, 0}, {0, 0, 0}};
    p.path_curve = curve;
    p.path_flags = 2;

    psb_relayout(p);
    return p;
}

} // namespace

TEST(PsbParse, RejectsTooSmall) {
    std::vector<uint8_t> tiny(16, 0);
    EXPECT_THROW(psb_parse(tiny), PsbError);
}

TEST(PsbParse, RejectsTrailingBytes) {
    auto d = psb_write(make_full());
    d.push_back(0);
    EXPECT_THROW(psb_parse(d), PsbError);
}

TEST(PsbParse, RejectsOffsetPastEnd) {
    auto d = psb_write(make_full());
    uint32_t bad = uint32_t(d.size());
    std::memcpy(d.data() + 0x12c, &bad, 4);  // assets offset
    EXPECT_THROW(psb_parse(d), PsbError);
}

TEST(PsbParse, RejectsBadChunkSize) {
    auto d = psb_write(make_full());
    int32_t huge = 0x7fff0000;
    std::memcpy(d.data() + 0x1a4 + 0x24, &huge, 4);  // first chunk's size
    EXPECT_THROW(psb_parse(d), PsbError);
}

TEST(PsbParse, RejectsNonPsb) {
    // A DDS header where a .psb is expected (seen in a pack under a .psb's CRC).
    std::vector<uint8_t> d(0x400, 0);
    std::memcpy(d.data(), "DDS |\0\0\0", 8);
    EXPECT_THROW(psb_parse(d), PsbError);
}

TEST(PsbRoundTrip, FullModel) {
    PsbFile p = make_full();
    auto d = psb_write(p);
    PsbFile q = psb_parse(d);
    EXPECT_EQ(psb_write(q), d);

    EXPECT_EQ(q.custom_data_offset, 0x1a4u);
    EXPECT_EQ(q.path_curve_offset, 0x1a4u + 0x2cu + 0x170u);
    EXPECT_EQ(q.num_burst, 90);
    ASSERT_EQ(q.textures.size(), 2u);
    EXPECT_EQ(q.textures[1], "forkp/textures/dds/smoke.dds");
    EXPECT_EQ(q.emitter_name, "child_emitter");
    ASSERT_EQ(q.forces.size(), 1u);
    EXPECT_FLOAT_EQ(q.forces[0].strength, 5.0f);
    ASSERT_EQ(q.custom_data.size(), 1u);
    auto cd = q.custom_data[0].as_custom_data();
    ASSERT_TRUE(cd.has_value());
    EXPECT_EQ(cd->instance_id, 4);
    EXPECT_FLOAT_EQ(cd->matrix[0], 1.0f);
    ASSERT_EQ(q.anim_track.size(), 1u);
    ASSERT_EQ(q.anim_track[0].keys.size(), 2u);
    EXPECT_EQ(q.anim_track[0].keys[1].frame, 10u);
    EXPECT_FLOAT_EQ(q.anim_track[0].keys[1].info.emit_rate, 20.0f);
    EXPECT_EQ(q.anim_track[0].keys[1].info.custom_data_offset, 0u);
    EXPECT_EQ(q.anim_track[0].keys[1].info.assets_offset, 0x1a8u);
    ASSERT_TRUE(q.path_curve.has_value());
    EXPECT_EQ(q.path_curve->points.size(), 3u);

    // Relayout of a parsed file changes nothing.
    PsbFile r = q;
    psb_relayout(r);
    EXPECT_EQ(psb_write(r), d);
}

TEST(PsbWrite, RejectsCountMismatch) {
    PsbFile p = make_full();
    p.assets.pop_back();
    EXPECT_THROW(psb_write(p), PsbError);
}

TEST(PsbTextureViews, UnchangedKeepsBytes) {
    auto d = psb_write(make_full());
    PsbFile p = psb_parse(d);
    EXPECT_FALSE(psb_apply_texture_views(p));
    EXPECT_EQ(psb_write(p), d);
}

TEST(PsbTextureViews, AddEditAndRelayout) {
    PsbFile p = psb_parse(psb_write(make_full()));
    p.textures[0] = "forkp/textures/dds/spark.dds";
    p.texture_uv_rects[1] = {0.5f, 0.5f, 1.0f, 1.0f};
    p.textures.push_back("forkp/textures/dds/glow.dds");
    p.texture_uv_rects.push_back({0.0f, 0.0f, 0.25f, 0.25f});
    EXPECT_TRUE(psb_apply_texture_views(p));
    psb_relayout(p);
    PsbFile r = psb_parse(psb_write(p));
    ASSERT_EQ(r.num_assets, 3);
    EXPECT_EQ(r.assets[0].key_string(), "forkp/textures/dds/spark.dds");
    EXPECT_EQ(r.assets[1].uv[0], 0.5f);
    EXPECT_EQ(r.assets[2].type, static_cast<int32_t>(PsbAssetType::Texture));
    EXPECT_EQ(r.assets[2].uv[2], 0.25f);
    EXPECT_EQ(r.anim_track.at(0).keys.size(), 2u);  // the rest survives the relayout
    EXPECT_EQ(r.ref_assets.at(0).key_string(), "child_emitter");
}

TEST(PsbTextureViews, RejectsMismatchedLists) {
    PsbFile p = psb_parse(psb_write(make_full()));
    p.textures.push_back("x.dds");
    EXPECT_THROW(psb_apply_texture_views(p), PsbError);
}

TEST(PsbAsset, KeyTooLong) {
    PsbAsset a;
    EXPECT_THROW(a.set_key(std::string(40, 'x')), PsbError);
    EXPECT_NO_THROW(a.set_key(std::string(39, 'x')));
}

// ── golden: character/sorcerer/maelstrom_imagination3.psb ──

class PsbGolden : public ::testing::Test {
protected:
    void SetUp() override {
        // Client assets are not checked in: set LU_CLIENT_DIR to a 1.10.64 client.
        data = read_file(TEST_DATA_DIR "/maelstrom_imagination3.psb");
        if (data.empty()) {
            if (const char* c = std::getenv("LU_CLIENT_DIR"))
                data = read_file((std::string(c) + "/res/forkp/effects/character/sorcerer/maelstrom_imagination3.psb").c_str());
        }
        if (data.empty()) GTEST_SKIP() << "golden PSB not found (set LU_CLIENT_DIR)";
        psb = psb_parse(data);
    }
    std::vector<uint8_t> data;
    PsbFile psb;
};

TEST_F(PsbGolden, Header) {
    EXPECT_EQ(data.size(), 2136u);
    EXPECT_EQ(psb.header_size, 80u);
    EXPECT_EQ(psb.data_size, 420u);
    EXPECT_EQ(psb.particle_id, 169u);
    EXPECT_EQ(psb.section_offset, kPsbFormatVersion);
}

TEST_F(PsbGolden, Fields) {
    EXPECT_FLOAT_EQ(psb.life_var, 0.4f);
    EXPECT_EQ(psb.flags, 0x00000001u);
    EXPECT_FLOAT_EQ(psb.initial_scale, 0.2f);
    EXPECT_FLOAT_EQ(psb.emit_rate, 40.0f);
    EXPECT_EQ(psb.blend_mode, 6);
    EXPECT_FLOAT_EQ(psb.time_delta_mult, 1.3f);
    EXPECT_FLOAT_EQ(psb.path_speed, 10.0f);
}

TEST_F(PsbGolden, Layout) {
    // custom data (one CustomDataDLL chunk) right after the info, then the track,
    // then the two texture assets.
    EXPECT_EQ(psb.custom_data_size, 412);
    EXPECT_EQ(psb.custom_data_offset, 0x1a4u);
    ASSERT_EQ(psb.custom_data.size(), 1u);
    EXPECT_EQ(psb.custom_data[0].type, 3);
    EXPECT_TRUE(psb.custom_data[0].as_custom_data().has_value());
    EXPECT_EQ(psb.anim_track_offset, 832u);
    EXPECT_EQ(psb.anim_track_size, 1176);
    EXPECT_EQ(psb.assets_offset, 2008u);
    ASSERT_EQ(psb.anim_track.size(), 1u);
    EXPECT_FALSE(psb.anim_track[0].keys.empty());
}

TEST_F(PsbGolden, Textures) {
    ASSERT_EQ(psb.textures.size(), 2u);
    EXPECT_EQ(psb.textures[0], "casts_texture_page.tga");
    EXPECT_EQ(psb.textures[1], "casts_texture_page.tga");
    EXPECT_TRUE(psb.emitter_name.empty());
}

TEST_F(PsbGolden, RoundTripAndRelayout) {
    EXPECT_EQ(psb_write(psb), data);
    PsbFile r = psb;
    psb_relayout(r);
    EXPECT_EQ(psb_write(r), data);
    PsbFile v = psb;
    EXPECT_FALSE(psb_apply_texture_views(v));
    EXPECT_EQ(psb_write(v), data);
}
