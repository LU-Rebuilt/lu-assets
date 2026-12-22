#include "forkparticle/effect/effect_writer.h"
#include "forkparticle/peb/peb_reader.h"
#include "forkparticle/peb/peb_writer.h"
#include "forkparticle/psb/psb_reader.h"
#include "forkparticle/psb/psb_writer.h"

#include <gtest/gtest.h>

#include <cstring>

using namespace lu::assets;

namespace {

PebEmitter make_emitter(const char* name) {
    PebEmitter e;
    e.editor_settings.assign(0x1f9, 0);
    e.psb.header_size = 0x70425350;  // "PSBp"
    e.psb.section_offset = 0;
    e.psb.life_min = e.psb.life_var = 2.0f;
    std::strcpy(reinterpret_cast<char*>(e.name_raw.data()), name);
    std::strcpy(reinterpret_cast<char*>(e.parent_raw.data()), "NULL");
    e.transform = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1};
    PsbAsset a;
    a.type = 1;
    a.set_key("glow.tga");
    a.uv = {0, 0, 0.5f, 0.5f};
    e.psb.assets = {a};
    peb_relayout(e);
    return e;
}

PebFile make_project() {
    PebFile f;
    std::memcpy(f.header.data(), "PEB", 4);
    const uint32_t v[] = {110, 112, 0};
    std::memcpy(f.header.data() + 4, v, 12);
    f.emitters = {make_emitter("Smoke Trail"), make_emitter("rocket")};
    f.scene = {1, 2, 3, 4, 5};
    return f;
}

} // namespace

TEST(Peb, WriteThenParse) {
    auto f = make_project();
    auto& e = f.emitters[0];
    e.psb.path_flags = 1;
    e.path_points = {{0, 0, 0}, {0, 10, 0}};
    e.path_point_objects = {7, 8};
    e.psb.num_path_points = 2;
    e.psb.forces.resize(1);
    e.force_slots.assign(104 + 7 * 32, 0);
    for (int k = 0; k < 7; ++k) std::memcpy(e.force_slots.data() + 104 + 32 * k, ";;", 2);
    PsbAnimTrack t;
    t.keys.resize(2);
    t.keys[1].frame = 30;
    e.psb.anim_track = {t};
    peb_relayout(e);

    const auto bytes = peb_write(f);
    const auto back = peb_parse(bytes);
    ASSERT_EQ(back.emitters.size(), 2u);
    const auto& b = back.emitters[0];
    EXPECT_EQ(b.name(), "Smoke Trail");
    EXPECT_EQ(b.parent(), "");
    EXPECT_FALSE(b.hidden());
    EXPECT_EQ(b.path_points.size(), 2u);
    EXPECT_EQ(b.psb.forces.size(), 1u);
    ASSERT_EQ(b.psb.anim_track.size(), 1u);
    EXPECT_EQ(b.psb.anim_track[0].keys[1].frame, 30u);
    ASSERT_EQ(b.psb.textures.size(), 1u);
    EXPECT_EQ(b.psb.textures[0], "glow.tga");
    EXPECT_EQ(back.scene, f.scene);
    EXPECT_EQ(peb_write(back), bytes);
}

TEST(Peb, ExportsAReadablePsb) {
    auto e = make_emitter("a");
    e.psb.path_flags = 1;
    e.path_points = {{0, 0, 0}, {0, 10, 0}};
    e.path_point_objects = {7, 8};
    e.psb.num_path_points = 2;
    const auto psb = peb_to_psb(e);
    const auto bytes = psb_write(psb);
    const auto back = psb_parse(bytes);
    EXPECT_EQ(back.header_size, 80u);
    EXPECT_EQ(back.section_offset, 112u);
    EXPECT_EQ(back.life_var, 2.0f);
    EXPECT_EQ(back.anim_track_offset, back.assets_offset);
    ASSERT_TRUE(back.path_curve.has_value());
    EXPECT_EQ(back.path_curve->points.size(), 50u);  // 5 per unit
    EXPECT_FLOAT_EQ(back.path_curve->points[25][1], 5.0f);
    EXPECT_NEAR(back.path_curve->length, 9.8f, 1e-4f);
    EXPECT_EQ(psb_write(back), bytes);
}

TEST(Peb, ExportsTheEffect) {
    const auto fx = peb_to_effect(make_project());
    ASSERT_EQ(fx.emitters.size(), 2u);
    EXPECT_EQ(fx.emitters[0].name, "Smoke Trail");
    EXPECT_EQ(fx.emitters[0].key, "smoketrail");
    EXPECT_EQ(fx.emitters[1].transform[13], 4.0f);
    EXPECT_NE(effect_write(fx).find("EMITTERNAME: rocket\r\n"), std::string::npos);
}

TEST(Peb, BadFilesThrow) {
    auto f = make_project();
    auto bytes = peb_write(f);
    auto cut = bytes;
    cut.resize(0x74 + 4 + 0x300);
    EXPECT_ANY_THROW(peb_parse(cut));
    bytes[4] = 111;
    EXPECT_THROW(peb_parse(bytes), PebError);
    f.version = 114;
    EXPECT_THROW(peb_write(f), PebError);
    f = make_project();
    f.emitters[0].psb.forces.resize(1);  // no slots for it
    EXPECT_THROW(peb_write(f), PebError);
}
