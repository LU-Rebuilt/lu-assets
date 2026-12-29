#include "fmod/fev/fev_sample_use.h"
#include "fmod/fsb/fsb_reader.h"
#include "fmod/fsb/fsb_swap.h"
#include "fmod/fsb/fsb_writer.h"

#include <gtest/gtest.h>

#include <algorithm>

using namespace lu::assets;

namespace {

// One frame: a header, then filler that is no frame header.
std::vector<uint8_t> frame(uint8_t b1, uint8_t b2, uint8_t b3) {
    std::vector<uint8_t> f{0xFF, b1, b2, b3};
    f.resize(fsb_mpeg_frame_size(f, 0), 0x55);
    return f;
}
// MPEG-1 Layer II mono 160 kbit/s 48000 Hz; Layer III joint stereo 128 kbit/s 44100 Hz, without and with padding.
std::vector<uint8_t> layer2() { return frame(0xFD, 0x94, 0xC0); }
std::vector<uint8_t> layer3(bool padding = false) { return frame(0xFB, padding ? 0x92 : 0x90, 0x40); }

std::vector<uint8_t> join(std::initializer_list<std::vector<uint8_t>> parts) {
    std::vector<uint8_t> all;
    for (const auto& p : parts) all.insert(all.end(), p.begin(), p.end());
    return all;
}

std::string reason(const std::vector<uint8_t>& file) {
    try {
        fsb_sound_from_mpeg(file);
    } catch (const FsbError& e) {
        return e.what();
    }
    return {};
}

FsbSampleHeader header(uint32_t mode, const char* name = "x") {
    FsbSampleHeader h;
    h.name = name;
    h.mode = mode;
    return h;
}

} // namespace

TEST(FsbSwap, Layer2FramesStayAsTheyAre) {
    const auto frames = join({layer2(), layer2(), layer2()});
    std::vector<uint8_t> tag{'I', 'D', '3', 3, 0, 0, 0, 0, 0, 5, 1, 2, 3, 4, 5};
    std::vector<uint8_t> end{'T', 'A', 'G'};
    end.resize(128);
    const auto s = fsb_sound_from_mpeg(join({tag, frames, end}));
    EXPECT_EQ(s.audio, frames);
    EXPECT_EQ(s.frames, 3u * 1152);
    EXPECT_EQ(s.loop_end, s.frames - 1);
    EXPECT_EQ(s.rate, 48000u);
    EXPECT_EQ(s.channels, 1);
    EXPECT_EQ(s.mpeg_layer, 2);
}

TEST(FsbSwap, Layer3FramesArePaddedToFourBytes) {
    auto info = layer3();
    std::copy_n("Info", 4, info.begin() + 4 + 32);
    ASSERT_EQ(layer3().size(), 417u);
    ASSERT_EQ(layer3(true).size(), 418u);
    const auto s = fsb_sound_from_mpeg(join({info, layer3(), layer3(true)}));
    EXPECT_EQ(s.mpeg_layer, 3);
    EXPECT_EQ(s.channels, 2);
    EXPECT_EQ(s.frames, 2u * 1152);  // without the frame of information
    ASSERT_EQ(s.audio.size(), 840u);
    EXPECT_EQ(s.audio[420], 0xFF);
    EXPECT_EQ(std::vector<uint8_t>(s.audio.begin() + 417, s.audio.begin() + 420), std::vector<uint8_t>(3, 0));
    // The frames can be found again.
    const auto streams = fsb_mpeg_streams(s.audio, 2);
    ASSERT_EQ(streams.size(), 1u);
    EXPECT_EQ(streams[0], join({layer3(), layer3(true)}));
}

TEST(FsbSwap, SaysWhyAnMpegFileCannotStay) {
    EXPECT_NE(reason({}), "");
    EXPECT_NE(reason({'R', 'I', 'F', 'F', 0, 0, 0, 0}), "");
    EXPECT_NE(reason(join({layer2(), frame(0xFD, 0x84, 0xC0)})).find("VBR"), std::string::npos);
    EXPECT_NE(reason(join({layer2(), frame(0xFD, 0x90, 0xC0)})).find("sample rate"), std::string::npos);
    EXPECT_NE(reason(join({layer2(), frame(0xFD, 0x94, 0x00)})).find("channels"), std::string::npos);
    EXPECT_NE(reason(join({layer2(), {1, 2, 3, 4, 5}})).find("damaged"), std::string::npos);
    EXPECT_NE(reason(frame(0xFC, 0x94, 0xC0)).find("checksums"), std::string::npos);
    EXPECT_NE(reason(frame(0xFF, 0x94, 0xC0)).find("Layer I"), std::string::npos);
    EXPECT_NE(reason(frame(0xE3, 0x94, 0xC0)).find("2.5"), std::string::npos);
    auto cut = join({layer2(), layer2()});
    cut.resize(cut.size() - 10);
    EXPECT_EQ(fsb_sound_from_mpeg(cut).frames, 1152u);
}

TEST(FsbSwap, PcmIsStoredAsItIs) {
    const std::vector<int16_t> pcm{1, -2, 300, -32768};
    const auto s = fsb_sound_from_pcm16(pcm, 2, 22050);
    EXPECT_EQ(s.audio, (std::vector<uint8_t>{1, 0, 0xFE, 0xFF, 0x2C, 1, 0, 0x80}));
    EXPECT_EQ(s.frames, 2u);
    EXPECT_EQ(s.loop_end, 1u);
    EXPECT_THROW(fsb_sound_from_pcm16(pcm, 4, 22050), FsbError);
    EXPECT_THROW(fsb_sound_from_pcm16({}, 1, 22050), FsbError);
}

TEST(FsbSwap, TheHeaderKeepsWhatIsNotAboutTheAudio) {
    FsbSampleHeader old = header(0x00140220, "Hit");
    old.default_vol = 0.5f;
    old.max_distance = 7;
    const std::vector<int16_t> pcm{1, 2, 3, 4};
    auto h = fsb_header_for(old, fsb_sound_from_pcm16(pcm, 2, 8000));
    EXPECT_EQ(h.mode, 0x00100050u);  // 3D stays, mono becomes stereo
    EXPECT_EQ(h.name, "Hit");
    EXPECT_EQ(h.default_vol, 0.5f);
    EXPECT_EQ(h.max_distance, 7);
    EXPECT_EQ(h.length_samples, 2u);
    EXPECT_EQ(h.compressed_size, 8u);
    EXPECT_EQ(h.default_freq, 8000u);
    EXPECT_EQ(h.num_channels, 2);
    EXPECT_EQ(fsb_header_for(header(0x40200), fsb_sound_from_pcm16(pcm, 1, 8000)).mode, 0x10u);
    EXPECT_EQ(fsb_header_for(header(0x10), fsb_sound_from_mpeg(layer2())).mode, 0x40200u);
    EXPECT_EQ(fsb_header_for(header(0x40200), fsb_sound_from_mpeg(layer3())).mode, 0x10000200u);
}

TEST(FsbSwap, PcmNextToMpeg) {
    const auto mpeg = header(0x40200), pcm = header(0x10);
    const auto plays = [](std::vector<FsbSampleHeader> samples) { return fsb_mix_plays(samples); };
    EXPECT_TRUE(plays({mpeg, header(0x10000200), mpeg}));
    EXPECT_TRUE(plays({pcm, pcm}));
    EXPECT_FALSE(plays({pcm, mpeg}));
    EXPECT_FALSE(plays({mpeg, mpeg, pcm}));
}

TEST(FsbSwap, LengthsInTheProject) {
    auto wave = [](const char* file, const char* bank, uint32_t index) {
        FevWaveform w;
        w.params = FevWavetableParams{file, bank, index, 100, -1};
        return w;
    };
    FevFile f;
    f.sound_definitions.push_back({"a", -1, 0, {wave("s/Hit.wav", "Bank", 1), wave("s/Hit.wav", "Bank", 2)}});
    f.sound_definitions.push_back({"b", -1, 0, {wave("s/Other.wav", "Bank", 1)}});  // has a place that is not its own
    f.sound_definitions.push_back({"c", -1, 0, {wave("s/Hit.wav", "bank", 1)}});
    auto chunk = [](const char* type, auto body) {
        FevMusicDataChunk c;
        c.type = type;
        c.body = body;
        return c;
    };
    auto item = [](FevMusicDataChunk c) { return FevMusicDataItem{0, {std::move(c)}}; };
    for (uint32_t id : {1u, 2u}) {
        FevMdSgmd g;
        g.segment_id = id;
        g.beats_per_minute = 120;
        g.length_seconds = 9;
        auto c = chunk("sgmd", g);
        c.sgmd_nested_items = {item(chunk("smps", std::vector<FevMusicDataItem>{item(chunk("smp ", FevMdSmp{"Bank", id}))}))};
        f.music_data.items.push_back(item(chunk("sgms", std::vector<FevMusicDataItem>{item(c)})));
    }
    const auto use = fev_sample_use(f, "BANK", 1, header(0, "Hit"));
    EXPECT_EQ(use.definitions, (std::vector<size_t>{0, 2}));
    EXPECT_EQ(use.segments, std::vector<uint32_t>{1});

    fev_set_sample_length(f, "BANK", 1, header(0, "Hit"), 100000, 44100, [](const std::string&, uint32_t) { return 100000 / 44100.0; });
    auto ms = [&](size_t d, size_t w) { return std::get<FevWavetableParams>(f.sound_definitions[d].waveforms[w].params).length_ms; };
    EXPECT_EQ(ms(0, 0), 2267u);
    EXPECT_EQ(ms(0, 1), 100u);
    EXPECT_EQ(ms(1, 0), 100u);
    EXPECT_EQ(ms(2, 0), 2267u);
    auto seconds = [&](size_t i) {
        const auto& items = std::get<std::vector<FevMusicDataItem>>(f.music_data.items[i].chunks[0].body);
        return std::get<FevMdSgmd>(items[0].chunks[0].body).length_seconds;
    };
    EXPECT_FLOAT_EQ(seconds(0), 2.5f);  // 4.5 beats round to 5
    EXPECT_FLOAT_EQ(seconds(1), 9);
}
