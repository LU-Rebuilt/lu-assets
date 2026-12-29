#include "fmod/fsb/fsb_swap.h"

#include "fmod/fsb/fsb_reader.h"

#include <algorithm>
#include <cstring>

namespace lu::assets {

namespace {

// Sample header mode bits (FSOUND_MODE of older FMODs).
constexpr uint32_t k8Bit = 0x8, k16Bit = 0x10, kMono = 0x20, kStereo = 0x40, kUnsigned = 0x80, kSigned = 0x100,
                   kMpeg = 0x200, kLayer2 = 0x40000, kAdpcm = 0x400000, kMultichannel = 0x04000000, kLayer3 = 0x10000000;

bool tag_at(std::span<const uint8_t> d, size_t at, const char* tag) {
    const size_t n = std::strlen(tag);
    return at + n <= d.size() && std::memcmp(d.data() + at, tag, n) == 0;
}

// Past any ID3v2 tags.
size_t audio_start(std::span<const uint8_t> d) {
    size_t at = 0;
    while (tag_at(d, at, "ID3") && at + 10 <= d.size()) {
        const size_t size = size_t(d[at + 6] & 0x7f) << 21 | size_t(d[at + 7] & 0x7f) << 14 | size_t(d[at + 8] & 0x7f) << 7 | (d[at + 9] & 0x7f);
        at += 10 + size + ((d[at + 5] & 0x10) ? 10 : 0);
    }
    return std::min(at, d.size());
}

} // namespace

FsbSound fsb_sound_from_mpeg(std::span<const uint8_t> d) {
    size_t at = audio_start(d);
    // Some files have zeros between the tag and the first frame.
    while (at < d.size() && d[at] == 0) ++at;
    if (!fsb_mpeg_frame_size(d, at)) throw FsbError("it does not start with an MPEG audio frame");

    const uint8_t version = (d[at + 1] >> 3) & 3, layer = uint8_t(4 - ((d[at + 1] >> 1) & 3));
    const uint8_t rate_index = (d[at + 2] >> 2) & 3;
    const bool mono = d[at + 3] >> 6 == 3;
    if (layer != 2 && layer != 3) throw FsbError("it is MPEG Layer I");
    if (version == 0) throw FsbError("it is MPEG 2.5");

    FsbSound s;
    s.mpeg_layer = layer;
    s.channels = mono ? 1 : 2;
    static const uint32_t rates[2][3] = {{44100, 48000, 32000}, {22050, 24000, 16000}};
    s.rate = rates[version == 3 ? 0 : 1][rate_index];
    const uint32_t in_frame = layer == 3 && version != 3 ? 576 : 1152;

    if (layer == 3) {
        const size_t size = fsb_mpeg_frame_size(d, at);
        const size_t side = version == 3 ? (mono ? 17 : 32) : (mono ? 9 : 17);
        if (tag_at(d, at + 4 + side, "Xing") || tag_at(d, at + 4 + side, "Info") || tag_at(d, at + 36, "VBRI")) at += size;
    }
    const uint8_t bitrate = at + 4 <= d.size() ? d[at + 2] >> 4 : 0;
    while (at < d.size()) {
        const size_t size = fsb_mpeg_frame_size(d, at);
        if (!size) {
            const bool rest = tag_at(d, at, "TAG") || tag_at(d, at, "APETAGEX") || tag_at(d, at, "LYRICS") || tag_at(d, at, "ID3") ||
                              std::all_of(d.begin() + std::ptrdiff_t(at), d.end(), [](uint8_t b) { return b == 0; });
            if (!rest) throw FsbError("it is damaged");
            break;
        }
        const uint8_t* h = &d[at];
        if (((h[1] >> 3) & 3) != version || 4 - ((h[1] >> 1) & 3) != layer || ((h[2] >> 2) & 3) != rate_index || (h[3] >> 6 == 3) != mono)
            throw FsbError("its sample rate or number of channels changes");
        if (h[2] >> 4 != bitrate) throw FsbError("its bitrate changes (VBR); only a constant one can be kept");
        if (!(h[1] & 1)) throw FsbError("its frames have checksums");
        if (at + size > d.size()) break;  // the last frame is cut off
        s.audio.insert(s.audio.end(), h, h + size);
        if (layer == 3) s.audio.resize((s.audio.size() + 3) & ~size_t(3), 0);
        if (s.audio.size() > UINT32_MAX - 64 || s.frames > UINT32_MAX - in_frame) throw FsbError("it is too long");
        s.frames += in_frame;
        at += size;
    }
    if (!s.frames) throw FsbError("it has no whole frame");
    s.loop_end = s.frames - 1;
    return s;
}

FsbSound fsb_sound_from_pcm16(std::span<const int16_t> samples, uint16_t channels, uint32_t rate) {
    if (channels != 1 && channels != 2) throw FsbError("a sound needs 1 or 2 channels, not " + std::to_string(channels));
    if (samples.empty() || samples.size() % channels || !rate) throw FsbError("there is no sound in it");
    if (samples.size() > (UINT32_MAX - 64) / 2) throw FsbError("it is too long");
    FsbSound s;
    s.audio.reserve(samples.size() * 2);
    for (const int16_t v : samples) {
        s.audio.push_back(static_cast<uint8_t>(v));
        s.audio.push_back(static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8));
    }
    s.frames = static_cast<uint32_t>(samples.size() / channels);
    s.channels = channels;
    s.rate = rate;
    s.loop_end = s.frames - 1;
    return s;
}

FsbSampleHeader fsb_header_for(const FsbSampleHeader& old, const FsbSound& sound) {
    FsbSampleHeader h = old;
    h.length_samples = sound.frames;
    h.compressed_size = static_cast<uint32_t>(sound.audio.size());
    h.loop_start = sound.loop_start;
    h.loop_end = sound.loop_end;
    h.default_freq = sound.rate;
    h.num_channels = sound.channels;
    h.mode &= ~(k8Bit | k16Bit | kUnsigned | kSigned | kMpeg | kLayer2 | kAdpcm | kMultichannel | kLayer3);
    h.mode |= sound.mpeg_layer == 2 ? kMpeg | kLayer2 : sound.mpeg_layer == 3 ? kMpeg | kLayer3 : k16Bit;
    // Only the banks of older Designers say this here too.
    if (h.mode & (kMono | kStereo)) h.mode = (h.mode & ~(kMono | kStereo)) | (sound.channels == 1 ? kMono : kStereo);
    return h;
}

bool fsb_mix_plays(std::span<const FsbSampleHeader> samples) {
    const auto mpeg = std::count_if(samples.begin(), samples.end(), [](const FsbSampleHeader& s) { return (s.mode & kMpeg) != 0; });
    return mpeg == 0 || size_t(mpeg) == samples.size();
}

FsbSampleHeader fsb_new_sample(std::string_view source_file, const FsbSound& sound) {
    FsbSampleHeader h;
    h.name = fsb_sample_name(source_file).substr(0, 29);
    h.default_pri = 128;
    h.min_distance = 1;
    h.max_distance = 10000;
    h.var_freq = 80;
    return fsb_header_for(h, sound);
}

FsbFile fsb_new_bank() {
    FsbFile f;
    f.magic = FSB4_MAGIC;
    f.version = 0x00040000;
    f.mode = 0x44;  // 96 of the client's 98 banks
    f.encrypted = true;
    return f;
}

std::vector<uint8_t> fsb_build(const FsbFile& like, std::span<const FsbSampleReplacement> samples, std::array<uint32_t, 2> checksum) {
    FsbFile f = like;
    f.samples.clear();
    std::vector<std::vector<uint8_t>> audio;
    uint64_t headers = 0, data = 0;
    for (const auto& s : samples) {
        f.samples.push_back(s.header);
        audio.push_back(s.audio);
        headers += 80 + s.header.extra_header_data.size();
        data += (s.audio.size() + 31) & ~uint64_t(31);
    }
    if (data > UINT32_MAX) throw FsbError("FSB build: the audio exceeds 4 GiB");
    f.num_samples = static_cast<uint32_t>(samples.size());
    f.sample_header_padding.assign(fsb_header_padding(headers), 0);
    f.sample_header_size = static_cast<uint32_t>(headers + f.sample_header_padding.size());
    f.data_offset = 48 + f.sample_header_size;
    f.data_size = static_cast<uint32_t>(data);
    f.data_missing_bytes = 0;
    f.bank_checksums = checksum;
    f.header_reserved = fsb_header_md5(f);
    return fsb_write_samples(f, audio);
}

} // namespace lu::assets
