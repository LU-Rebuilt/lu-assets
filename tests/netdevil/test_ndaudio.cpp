#include <gtest/gtest.h>
#include "netdevil/audio/ndaudio/ndaudio_reader.h"
#include "netdevil/audio/ndaudio/ndaudio_writer.h"

#include <cstring>

using namespace lu::assets;

namespace {

void put_u32(std::vector<uint8_t>& b, uint32_t v) {
    uint8_t x[4];
    std::memcpy(x, &v, 4);
    b.insert(b.end(), x, x + 4);
}
void put_f32(std::vector<uint8_t>& b, float v) {
    uint8_t x[4];
    std::memcpy(x, &v, 4);
    b.insert(b.end(), x, x + 4);
}
void put_name(std::vector<uint8_t>& b, const std::string& s, size_t width, uint8_t junk = 0) {
    std::vector<uint8_t> f(width, junk);
    std::memcpy(f.data(), s.data(), s.size());
    f[s.size()] = 0;
    b.insert(b.end(), f.begin(), f.end());
}

// A mixer file shaped like the shipped ones: one category with a volume and a
// low-pass effect, one category with an SFX reverb, and two programs. The first name
// carries garbage after its terminator, as many shipped names do.
std::vector<uint8_t> sample_mixer() {
    std::vector<uint8_t> b;
    put_u32(b, 1);
    put_u32(b, 2);
    put_name(b, "master/Dialog", 128, 0xCD);
    put_u32(b, 2);
    put_u32(b, 0);  // VOLUME
    put_u32(b, 2);
    put_u32(b, 3); put_f32(b, -5.0f);
    put_u32(b, 20); put_f32(b, -80.0f);
    put_u32(b, 2);  // LOWPASS_SIMPLE
    put_u32(b, 1);
    put_u32(b, 20); put_f32(b, 591.75f);
    put_name(b, "master/Reverb", 128);
    put_u32(b, 1);
    put_u32(b, 4);  // SFX_REVERB
    put_u32(b, 1);
    put_u32(b, 39);
    for (int i = 0; i < 14; ++i) put_f32(b, static_cast<float>(i) * 0.5f);
    put_u32(b, 2);
    put_name(b, "Death", 128);
    put_u32(b, 20); put_u32(b, 34); put_f32(b, 2.0f); put_f32(b, 2.5f); put_f32(b, -1.0f);
    put_name(b, "Reverb_Cave", 128);
    put_u32(b, 39); put_u32(b, 34); put_f32(b, 1.0f); put_f32(b, 1.0f); put_f32(b, -1.0f);
    return b;
}

std::vector<uint8_t> sample_metaevents() {
    std::vector<uint8_t> b;
    put_u32(b, 1);
    put_u32(b, 2);
    put_name(b, "Footstep", 128);
    put_name(b, "Pet_Approval", 128, 0x11);
    put_u32(b, 1);
    put_name(b, "Footstep_Grass", 128);
    put_u32(b, 2);
    put_name(b, "Footstep", 128);
    put_name(b, "{3b37b5fb-524e-4eef-85f8-90618b15085b}", 39);
    put_name(b, "Pet_Approval", 128);
    put_name(b, "{00000000-0000-0000-0000-000000000000}", 39);
    return b;
}

} // namespace

TEST(NDAudio, MixerParse) {
    auto data = sample_mixer();
    auto f = ndmixer_parse(data);
    EXPECT_EQ(f.version, 1u);
    ASSERT_EQ(f.categories.size(), 2u);
    EXPECT_EQ(f.categories[0].name.value, "master/Dialog");
    ASSERT_EQ(f.categories[0].effects.size(), 2u);
    EXPECT_EQ(f.categories[0].effects[0].type, NdMixerEffectType::VOLUME);
    ASSERT_EQ(f.categories[0].effects[0].keyframes.size(), 2u);
    EXPECT_EQ(f.categories[0].effects[0].keyframes[1].program_id, 20u);
    EXPECT_FLOAT_EQ(f.categories[0].effects[0].keyframes[1].values[0], -80.0f);
    EXPECT_EQ(f.categories[0].effects[1].type, NdMixerEffectType::LOWPASS_SIMPLE);
    EXPECT_FLOAT_EQ(f.categories[0].effects[1].keyframes[0].values[0], 591.75f);
    const auto& rev = f.categories[1].effects.at(0);
    EXPECT_EQ(rev.type, NdMixerEffectType::SFX_REVERB);
    ASSERT_EQ(rev.keyframes.at(0).values.size(), 14u);
    EXPECT_FLOAT_EQ(rev.keyframes[0].values[static_cast<size_t>(NdSfxReverbParam::LF_REFERENCE)], 6.5f);
    ASSERT_EQ(f.programs.size(), 2u);
    EXPECT_EQ(f.programs[0].name.value, "Death");
    EXPECT_EQ(f.programs[0].id, 20u);
    EXPECT_EQ(f.programs[0].priority, 34u);
    EXPECT_FLOAT_EQ(f.programs[0].fade_in, 2.0f);
    EXPECT_FLOAT_EQ(f.programs[0].fade_out, 2.5f);
    EXPECT_FLOAT_EQ(f.programs[0].duration, -1.0f);
}

TEST(NDAudio, MixerRoundTripKeepsNameGarbage) {
    auto data = sample_mixer();
    EXPECT_EQ(ndmixer_write(ndmixer_parse(data)), data);
}

TEST(NDAudio, MixerEditedNameIsZeroPadded) {
    auto f = ndmixer_parse(sample_mixer());
    f.categories[0].name.value = "master/Dialog2";
    auto g = ndmixer_parse(ndmixer_write(f));
    EXPECT_EQ(g.categories[0].name.value, "master/Dialog2");
    for (size_t i = 14; i < kNdAudioNameSize; ++i) EXPECT_EQ(g.categories[0].name.raw[i], 0);
}

TEST(NDAudio, MixerBuiltInCode) {
    NdMixerFile f;
    NdMixerCategory c;
    c.name = NdFixedString("master/music");
    c.effects.push_back({NdMixerEffectType::HIGHPASS, {{7, {120.0f, 1.0f}}}});
    f.categories.push_back(c);
    NdMixerProgram p;
    p.name = NdFixedString("Avant_Gardens");
    p.id = 7;
    f.programs.push_back(p);
    auto g = ndmixer_parse(ndmixer_write(f));
    EXPECT_EQ(g.categories.at(0).effects.at(0).keyframes.at(0).values.at(1), 1.0f);
    EXPECT_EQ(g.programs.at(0).name.value, "Avant_Gardens");
}

TEST(NDAudio, MixerRejectsBadInput) {
    auto data = sample_mixer();
    data.push_back(0);
    EXPECT_THROW(ndmixer_parse(data), NdAudioError);  // trailing byte
    data.resize(data.size() - 10);
    EXPECT_THROW(ndmixer_parse(data), NdAudioError);  // truncated

    auto bad = sample_mixer();
    uint32_t t = 9;  // unknown effect type, in place of VOLUME
    std::memcpy(bad.data() + 8 + 128 + 4, &t, 4);
    EXPECT_THROW(ndmixer_parse(bad), NdAudioError);

    NdMixerFile f = ndmixer_parse(sample_mixer());
    f.categories[0].effects[0].keyframes[0].values.push_back(1.0f);
    EXPECT_THROW(ndmixer_write(f), NdAudioError);  // wrong value count
    f = ndmixer_parse(sample_mixer());
    f.programs[0].name.value = std::string(128, 'x');
    EXPECT_THROW(ndmixer_write(f), NdAudioError);  // no room for the terminator
    f = ndmixer_parse(sample_mixer());
    f.programs[0].name.raw.resize(64);
    EXPECT_THROW(ndmixer_write(f), NdAudioError);  // raw bytes of the wrong width
}

TEST(NDAudio, MetaEventsParseAndRoundTrip) {
    auto data = sample_metaevents();
    auto f = ndmetaevents_parse(data);
    ASSERT_EQ(f.meta_events.size(), 2u);
    EXPECT_EQ(f.meta_events[1].value, "Pet_Approval");
    ASSERT_EQ(f.sets.size(), 1u);
    EXPECT_EQ(f.sets[0].name.value, "Footstep_Grass");
    ASSERT_EQ(f.sets[0].entries.size(), 2u);
    EXPECT_EQ(f.sets[0].entries[0].event_guid.value, "{3b37b5fb-524e-4eef-85f8-90618b15085b}");
    EXPECT_EQ(ndmetaevents_write(f), data);

    data.push_back(0);
    EXPECT_THROW(ndmetaevents_parse(data), NdAudioError);
}

TEST(NDAudio, MetaEventsHugeCountRejected) {
    std::vector<uint8_t> b;
    put_u32(b, 1);
    put_u32(b, 0x7fffffff);
    EXPECT_THROW(ndmetaevents_parse(b), NdAudioError);
}
