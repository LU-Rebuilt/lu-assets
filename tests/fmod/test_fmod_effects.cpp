#include "fmod/effects/fmod_effects.h"
#include "fmod/fev/fev_edit.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <vector>

using namespace lu::assets;

namespace {

struct Heard { size_t frame, side; float value; };
struct Case {
    const char* name;
    std::map<int, double> settings;
    std::vector<Heard> heard;
    double nearly = 3e-5;  // more where a sweep is a fraction of a frame off
};

// A single frame of 0.5 on the left, and what FMOD 4.32.06 made of it.
const std::vector<Case> kCases = {
    {"FMOD Lowpass", {{0, 2300}, {1, 2.5}},
     {{0, 0, 0.0003014753f}, {1, 0, 0.002260145f}, {2, 0, 0.008281206f}, {10, 0, 0.1213279f}, {30, 0, 0.07605126f}, {60, 0, -0.01753148f}}},
    {"FMOD Highpass", {{0, 2300}, {1, 2.5}},
     {{0, 0, 0.4572618f}, {1, 0, -0.1010309f}, {2, 0, -0.1244298f}, {10, 0, 0.03880934f}, {30, 0, 0.01369627f}, {60, 0, -0.002548983f}}},
    {"FMOD IT Lowpass", {{0, 2300}, {1, 40}},
     {{0, 0, 0.0392788f}, {1, 0, 0.06492794f}, {2, 0, 0.07859125f}, {10, 0, 0.008787259f}, {30, 0, 0.001371618f}}},
    {"FMOD Lowpass Simple", {{0, 2300}},
     {{0, 0, 0.03045874f}, {1, 0, 0.04588215f}, {2, 0, 0.05183665f}, {10, 0, 0.01968444f}, {30, 0, 0.0001914826f}}},
    {"FMOD ParamEQ", {{0, 3000}, {1, 2.5}, {2, 2.2}},
     {{0, 0, 0.8660099f}, {1, 0, 0.5391728f}, {2, 0, 0.2017861f}, {10, 0, -0.05491625f}, {30, 0, 0.0002688107f}}},
    {"FMOD Distortion", {{0, 0.7}}, {{0, 0, 0.8501383f}, {1, 0, 0}}, 2e-4},
    {"FMOD Echo", {{0, 20}, {1, 0.6}, {3, 0.8}, {4, 0.7}},
     {{0, 0, 0.4f}, {881, 0, 0}, {882, 0, 0.3499893f}, {1764, 0, 0.2099765f}, {2646, 0, 0.1259774f}, {7056, 0, 0.009762871f}}},
    {"FMOD IT Echo", {{0, 40}, {1, 60}, {2, 20}, {3, 30}}, {{0, 0, 0.3f}, {882, 0, 0.2f}, {1764, 0, 0.12f}, {7056, 0, 0.005598717f}}},
    {"FMOD Delay", {{0, 33}, {16, 50}}, {{0, 0, 0}, {1455, 0, 0.5f}}},
    {"FMOD Flange", {{0, 0.5}, {1, 0.6}, {2, 0.5}, {3, 0}}, {{0, 0, 0.25f}, {165, 0, 0.2218517f}, {166, 0, 0.07814828f}}, 4e-3},
    {"FMOD Chorus", {{0, 0.4}, {1, 0.3}, {2, 0.2}, {3, 0.6}, {4, 20}, {5, 0}, {6, 0.2}, {7, 0.3}},
     {{0, 0, 0.2000061f}, {529, 0, 0.08960293f}, {530, 0, 0.0223939f}, {705, 0, 0.1845651f}, {706, 0, 0.3194206f}, {1058, 0, 0.004297269f}, {1234, 0, 0.01770979f}}, 0.02},
    {"FMOD Reverb", {{0, 0.7}, {1, 0.3}, {2, 0.5}, {3, 0.4}, {4, 0.6}},
     {{0, 0, 0.4f}, {1116, 0, 0.009f}, {1116, 1, 0.00225f}, {1139, 0, 0.00225f}, {2004, 0, -0.00225f}, {2004, 1, -0.009f}, {3796, 1, -0.0002672153f}, {3797, 0, -0.0003760154f}}},
};

std::vector<float> run(FmodEffect& e, std::vector<float> sound, size_t piece = 64) {
    for (size_t at = 0; at < sound.size(); at += piece * 2) e.process(sound.data() + at, std::min(piece, (sound.size() - at) / 2));
    return sound;
}

std::vector<float> steady(double value, size_t frames) { return std::vector<float>(frames * 2, float(value)); }

} // namespace

TEST(FmodEffects, OneFrameComesOutAsFromFmod) {
    for (const auto& c : kCases)
        for (size_t piece : {64, 777}) {
            auto e = fmod_effect(c.name, 44100);
            ASSERT_TRUE(e) << c.name;
            for (const auto& [i, v] : c.settings) e->set(i, v);
            std::vector<float> sound(9000 * 2);
            sound[0] = 0.5f;
            sound = run(*e, sound, piece);
            for (const auto& h : c.heard) EXPECT_NEAR(sound[h.frame * 2 + h.side], h.value, c.nearly) << c.name << " " << h.frame;
        }
}

TEST(FmodEffects, NormalizeAndCompressorFollowTheLevel) {
    auto n = fmod_effect("FMOD Normalize", 44100);
    n->set(0, 1000);
    auto s = run(*n, steady(0.5, 30000));
    EXPECT_NEAR(s[2000 * 2], 0.52374, 1e-4);
    EXPECT_NEAR(s[7500 * 2], 0.60233, 2e-4);
    EXPECT_NEAR(s[29000 * 2], 1, 1e-4);
    s = run(*n, steady(0.01, 88200));  // too quiet to count, so only 10 times as loud
    EXPECT_NEAR(s.back(), 0.1, 1e-4);

    auto c = fmod_effect("FMOD Compressor", 44100);
    c->set(0, -20);
    c->set(1, 10);
    c->set(2, 200);
    s = run(*c, steady(0.5, 20000));
    EXPECT_NEAR(s[0], 0.5, 1e-6);
    EXPECT_NEAR(s[200 * 2], 0.5 * 0.1 / (0.5 * (1 - std::exp(-201.0 / 441))), 1e-4);
    EXPECT_NEAR(s.back(), 0.1, 1e-4);
    c->set(3, 6);
    s = run(*c, steady(0.5, 100));
    EXPECT_NEAR(s.back(), 0.19953, 1e-4);
}

TEST(FmodEffects, TremoloShapes) {
    // The volume at twentieths of a turn, as heard.
    const std::vector<std::pair<std::map<int, double>, std::vector<double>>> shapes = {
        {{}, {0, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1, 0.9}},
        {{{1, 0.5}}, {0.5, 0.55, 0.6, 0.65, 0.7, 0.75}},
        {{{2, 1}}, {0, 0.027, 0.097, 0.207, 0.346, 0.5, 0.654}},
        {{{3, 0.5}}, {0, 0.067, 0.133, 0.2, 0.267, 0.333}},
        {{{4, 0.2}}, {0, 0, 0, 0, 0, 0, 0, 0.25, 0.5, 0.75, 1, 0.75}},
        {{{4, 0.8}}, {0, 0.25, 0.5, 0.75, 1, 1}},
        {{{5, 0.5}}, {0, 0, 0, 0.1, 0.3, 0.5, 0.7, 0.9, 1}},
        {{{7, 1}}, {0.5, 0.6, 0.7, 0.8, 0.9, 1, 0.9}},
    };
    for (const auto& [settings, volume] : shapes) {
        auto e = fmod_effect("FMOD Tremolo", 44100);
        for (const auto& [i, v] : settings) e->set(i, v);
        const auto s = run(*e, steady(1, 8820));
        for (size_t i = 0; i < volume.size(); ++i) EXPECT_NEAR(s[i * 441 * 2], volume[i], 2e-3) << i;
    }
}

TEST(FmodEffects, PitchShifterMovesATone) {
    auto e = fmod_effect("FMOD Pitch Shifter", 44100);
    e->set(0, 1.5);
    std::vector<float> s;
    for (int i = 0; i < 44100; ++i) s.insert(s.end(), 2, float(0.4 * std::sin(2 * 3.14159265358979 * 1000 * i / 44100)));
    s = run(*e, s);
    int up = 0;
    for (size_t i = 22050; i < 44099; ++i) up += s[i * 2] < 0 && s[i * 2 + 2] >= 0;
    EXPECT_NEAR(up * 2, 1500, 4);
    EXPECT_EQ(s[0], 0);  // late by its window
}

TEST(FmodEffects, OscillatorShapes) {
    const std::vector<std::vector<double>> quarters = {{0, 1, 0, -1}, {1, 1, -1, -1}, {-1, -0.5, 0, 0.5}, {1, 0.5, 0, -0.5}};
    for (uint32_t shape = 0; shape < quarters.size(); ++shape) {
        FmodOscillator o(shape, 44100);
        for (int i = 0; i < 400; ++i) {
            const float x = o.next(shape == 1 ? 220.5 : 110.25);  // 400 frames a turn
            if (i % 100 == 0) EXPECT_NEAR(x, quarters[shape][size_t(i / 100)], 0.0101) << shape << " " << i;
        }
    }
    // The triangle goes in even steps and stays for one frame where it turns.
    FmodOscillator triangle(4, 44100);
    for (double y : {0.0, 0.3, 0.6, 0.9, 0.9, 0.6, 0.3, 0.0, -0.3, -0.6, -0.9, -0.9, -0.6}) EXPECT_NEAR(triangle.next(6615), y, 1e-6);
    FmodOscillator noise(5, 44100);
    double sum = 0, power = 0;
    for (int i = 0; i < 100000; ++i) {
        const double x = noise.next(110);
        sum += x;
        power += x * x;
    }
    EXPECT_NEAR(sum / 100000, 0, 0.01);
    EXPECT_NEAR(power / 100000, 1.0 / 3, 0.01);
}

// Every effect a project can have is there, or known not to be.
TEST(FmodEffects, ByTheNamesOfTheProjects) {
    int plugins = 0;
    for (const auto& t : fev_effect_types()) {
        const std::string name = t.name;
        const bool plugin = name.starts_with("FMOD ") || name == "SFX Reverb";
        EXPECT_EQ(bool(fmod_effect(name, 44100)), plugin && name != "SFX Reverb") << name;
        plugins += plugin;
        // Settings outside of the limits change nothing for the worse.
        if (auto e = fmod_effect(name, 48000))
            for (int far : {-1, 1}) {
                for (int i = -1; i < int(t.curves.size()) + 2; ++i) e->set(i, far * 1e9);
                for (float x : run(*e, steady(0.25, 3000))) ASSERT_TRUE(std::isfinite(x)) << name;
            }
    }
    EXPECT_EQ(plugins, 17);
    EXPECT_FALSE(fmod_effect("", 44100));
}
