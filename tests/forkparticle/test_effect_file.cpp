#include "forkparticle/effect/effect_reader.h"
#include "forkparticle/effect/effect_client.h"
#include "forkparticle/effect/effect_writer.h"
#include <gtest/gtest.h>

using namespace lu::assets;

TEST(EffectFile, ParseEmpty) {
    auto effect = effect_parse("");
    EXPECT_TRUE(effect.emitters.empty());
}

TEST(EffectFile, ParseSingleEmitter) {
    std::string text =
        "EMITTERNAME: fire\n"
        "TRANSFORM: 1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1\n";
    auto effect = effect_parse(text);
    ASSERT_EQ(effect.emitters.size(), 1u);
    EXPECT_EQ(effect.emitters[0].name, "fire");
}

TEST(EffectFile, ParseTransformMatrix) {
    std::string text =
        "EMITTERNAME: test\n"
        "TRANSFORM: 2 0 0 0 0 3 0 0 0 0 4 0 5 6 7 1\n";
    auto effect = effect_parse(text);
    ASSERT_EQ(effect.emitters.size(), 1u);
    EXPECT_FLOAT_EQ(effect.emitters[0].transform[0], 2.0f);
    EXPECT_FLOAT_EQ(effect.emitters[0].transform[5], 3.0f);
    EXPECT_FLOAT_EQ(effect.emitters[0].transform[10], 4.0f);
    EXPECT_FLOAT_EQ(effect.emitters[0].transform[12], 5.0f);
}

TEST(EffectFile, ParseTimeProperty) {
    std::string text =
        "EMITTERNAME: delayed\n"
        "TRANSFORM: 1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1\n"
        "TIME: 0.5\n";
    auto effect = effect_parse(text);
    ASSERT_EQ(effect.emitters.size(), 1u);
    EXPECT_FLOAT_EQ(effect.emitters[0].time, 0.5f);
}

TEST(EffectFile, ParseMultipleEmitters) {
    std::string text =
        "EMITTERNAME: a\n"
        "TRANSFORM: 1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1\n"
        "EMITTERNAME: b\n"
        "TRANSFORM: 1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1\n";
    auto effect = effect_parse(text);
    EXPECT_EQ(effect.emitters.size(), 2u);
}

TEST(EffectFile, RoundTrip) {
    std::string text =
        "EMITTERNAME: spark\n"
        "TRANSFORM: 1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1\n";
    auto effect = effect_parse(text);
    auto written = effect_write(effect);
    auto reparsed = effect_parse(written);
    ASSERT_EQ(reparsed.emitters.size(), 1u);
    EXPECT_EQ(reparsed.emitters[0].name, "spark");
}

TEST(EffectFile, ParseProperties) {
    std::string text =
        "EMITTERNAME: fx\n"
        "TRANSFORM: 1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1\n"
        "FACING: 1\n"
        "ROT: 2\n"
        "TRAIL: 3\n"
        "DS: 1\n"
        "SE: 0\n";
    auto effect = effect_parse(text);
    ASSERT_EQ(effect.emitters.size(), 1u);
    EXPECT_EQ(effect.emitters[0].facing, 1);
    EXPECT_EQ(effect.emitters[0].rot, 2);
    EXPECT_EQ(effect.emitters[0].trail, 3);
}

// --- The client's reading (sub_010c8610 / LoadEffectAssets 0x010509c0) ---

TEST(EffectClient, Defaults) {
    auto v = effect_client_records("EMITTERNAME: Fire\n");
    ASSERT_EQ(v.records.count("fire"), 1u);
    const auto& r = v.records.at("fire");
    for (int i = 0; i < 16; ++i) EXPECT_EQ(r.transform[i], i % 5 == 0 ? 1.0f : 0.0f);
    EXPECT_EQ(r.prio, 1);
    EXPECT_EQ(r.dist_sq, 62500.0f);
    EXPECT_EQ(r.dmin_sq, 0.0f);
    EXPECT_EQ(r.cr, 50.0f);
    EXPECT_EQ(r.flags, EffectClientRecord::ROT);

    auto ef = effect_parse("EMITTERNAME: Fire\n");
    ASSERT_EQ(ef.emitters.size(), 1u);
    EXPECT_EQ(ef.emitters[0].transform[0], 1.0f);
    EXPECT_EQ(ef.emitters[0].rot, 1);
    EXPECT_EQ(ef.emitters[0].dist, 250.0f);
    EXPECT_EQ(ef.emitters[0].prio, 1);
}

TEST(EffectClient, ValuesAndFlags) {
    auto v = effect_client_records(
        "EMITTERNAME: a\r\nTRANSFORM: 1 0 0 0 0 1 0 0 0 0 1 0 5 6 7 1\r\nDIST: 10\r\nDMIN: 2\r\n"
        "ROT: 0\r\nTRAIL: 1\r\nSE: 2\r\nMT: 1\r\nLOOP: 1\r\nRSX: 1\r\nDS: -1\r\nTIME: 0.5\r\nCR: 1000\r\nFACING: -1\r\n");
    const auto& r = v.records.at("a");
    EXPECT_EQ(r.transform[12], 5.0f);
    EXPECT_EQ(r.transform[15], 1.0f);
    EXPECT_EQ(r.dist_sq, 100.0f);
    EXPECT_EQ(r.dmin_sq, 4.0f);
    EXPECT_EQ(r.time, 0.5f);
    EXPECT_EQ(r.cr, 1000.0f);
    EXPECT_EQ(r.facing, -1);
    EXPECT_EQ(r.flags, EffectClientRecord::TRAIL | EffectClientRecord::SE | EffectClientRecord::MT |
                       EffectClientRecord::LOOP | EffectClientRecord::RSX);
}

TEST(EffectClient, PrioZones) {
    const char* t = "EMITTERNAME: a\nPRIO: 3,1100:0,1200:2,4\n";
    EXPECT_EQ(effect_client_records(t, 1100).records.at("a").prio, 0);  // match ends the list
    EXPECT_EQ(effect_client_records(t, 1200).records.at("a").prio, 2);
    EXPECT_EQ(effect_client_records(t, 1300).records.at("a").prio, 4);  // last plain value
    EXPECT_EQ(effect_client_records("EMITTERNAME: a\nPRIO: 99\n").records.at("a").prio, 10);
    EXPECT_EQ(effect_client_records("EMITTERNAME: a\nPRIO: -1\n").records.at("a").prio, 10);  // unsigned cap

    auto ef = effect_parse(t);
    EXPECT_EQ(ef.emitters[0].prio, 4);
    ASSERT_EQ(ef.emitters[0].prio_list.size(), 4u);
    EXPECT_TRUE(ef.emitters[0].prio_list[1].has_zone);
    EXPECT_EQ(ef.emitters[0].prio_list[1].zone, 1100);
}

TEST(EffectClient, KeyAnywhereValueFromLineStart) {
    // "lEMITTERNAME" still starts a record, keyed from character 12: ":x".
    // The loader only takes lines starting "EMITTERNAME: ", so no x.psb.
    auto v = effect_client_records("lEMITTERNAME: x\nEMITTERNAME: y\n");
    EXPECT_EQ(v.records.count(":x"), 1u);
    ASSERT_EQ(v.psb_names.size(), 1u);
    EXPECT_EQ(v.psb_names[0], "y");
    auto ef = effect_parse("lEMITTERNAME: x\nEMITTERNAME: y\n");
    ASSERT_EQ(ef.emitters.size(), 2u);
    EXPECT_FALSE(ef.emitters[0].loaded);
    EXPECT_EQ(ef.emitters[0].name, "x");
    EXPECT_TRUE(ef.emitters[1].loaded);

    // A missing newline: the CR line becomes an EMITTERNAME line.
    auto w = effect_client_records("EMITTERNAME: a\nCR: 1000EMITTERNAME: b\n");
    EXPECT_EQ(w.records.at("a").cr, 50.0f);
    EXPECT_EQ(w.records.size(), 2u);
}

TEST(EffectClient, NameKeyDropsAllWhitespace) {
    auto v = effect_client_records("EMITTERNAME: Floor Glow \n");
    EXPECT_EQ(v.records.count("floorglow"), 1u);
    // The .psb "floor glow" finds no record and runs on the defaults.
    EXPECT_EQ(effect_client_record_for(v, "Floor Glow.psb").transform[0], 1.0f);
    EXPECT_EQ(effect_client_record_for(v, "FloorGlow.psb").flags, EffectClientRecord::ROT);
}

TEST(EffectClient, DuplicateNamesMerge) {
    auto v = effect_client_records("EMITTERNAME: a\nLOOP: 1\nEMITTERNAME: A\nMT: 1\n");
    ASSERT_EQ(v.records.size(), 1u);
    EXPECT_EQ(v.records.at("a").flags,
              EffectClientRecord::ROT | EffectClientRecord::LOOP | EffectClientRecord::MT);
}

TEST(EffectClient, ShortTransformEndsParse) {
    auto v = effect_client_records("EMITTERNAME: a\nTRANSFORM: 1 2 3\nLOOP: 1\nEMITTERNAME: b\n");
    EXPECT_TRUE(v.stopped_at_short_transform);
    EXPECT_EQ(v.records.at("a").transform[2], 3.0f);
    EXPECT_FALSE(v.records.at("a").has(EffectClientRecord::LOOP));
    EXPECT_EQ(v.records.count("b"), 0u);
}

TEST(EffectClient, RegeneratedEmitterReadsBack) {
    auto ef = effect_parse("EMITTERNAME: a\nPRIO: 1100:0,2\nDIST: 0\n");
    ef.emitters[0].loop = 1;  // edit -> regenerate
    auto text = effect_write(ef);
    auto v = effect_client_records(text, 1100);
    EXPECT_EQ(v.records.at("a").prio, 0);
    EXPECT_EQ(v.records.at("a").dist_sq, 0.0f);
    EXPECT_TRUE(v.records.at("a").has(EffectClientRecord::LOOP));
}

TEST(EffectFile, EditingAnEmitterTheClientSkipsKeepsItsFirstLine) {
    auto f = effect_parse("lEMITTERNAME: smoke\nDIST: 10\n");
    ASSERT_EQ(f.emitters.size(), 1u);
    ASSERT_FALSE(f.emitters[0].loaded);
    f.emitters[0].dist = 20;
    const auto text = effect_write(f);
    EXPECT_TRUE(text.starts_with("lEMITTERNAME: smoke\n")) << text;
    EXPECT_NE(text.find("DIST: 20"), std::string::npos) << text;
}
