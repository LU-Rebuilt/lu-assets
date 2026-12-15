// FMOD audit: checks the contents of FEV and FSB files beyond a byte-identical round
// trip, which by itself cannot show that a field is understood (a writer can copy what
// it does not model). Every finding is printed; the summary counts them by kind.
//
//   fmod_audit <dir-or-file>...
//
// FSB: the sample headers fill sample_header_size exactly; each sample's audio sits at
// the running offset, padded with zeros to 32 bytes, and the samples fill data_size;
// MPEG samples are whole frames (then zero padding) whose count matches the sample
// length; PCM sizes match the length; loop points lie inside the sample; the header's
// first 8 bytes of checksum are the MD5 of the first sample's file name (see the FEV).
// FEV: it round-trips; nothing is kept as opaque bytes (unknown RIFF chunks, unparsed
// music data); every bank has its FSB next to it with the same checksum; every
// waveform's bank index exists, its FSB sample carries the file's name and its stored
// length matches the sample's.

#include "fmod/fev/fev_reader.h"
#include "fmod/fev/fev_writer.h"
#include "fmod/fsb/fsb_reader.h"
#include "fmod/fsb/fsb_writer.h"
#include "fmod/fdp/fdp_music.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace lu::assets;

namespace {

std::vector<uint8_t> read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

std::map<std::string, int> g_counts;
size_t g_files = 0;

void finding(const fs::path& file, const std::string& kind, const std::string& detail) {
    ++g_counts[kind];
    printf("%s\t%s\t%s\n", kind.c_str(), file.string().c_str(), detail.c_str());
}

// ---- MPEG audio frames ----
struct MpegFrame { size_t size = 0; int samples = 0; };
bool mpeg_frame(std::span<const uint8_t> d, size_t at, MpegFrame& f) {
    if (at + 4 > d.size() || d[at] != 0xFF || (d[at + 1] & 0xE0) != 0xE0) return false;
    int version = (d[at + 1] >> 3) & 3;   // 3 MPEG-1, 2 MPEG-2, 0 MPEG-2.5
    int layer = 4 - ((d[at + 1] >> 1) & 3);
    int bi = d[at + 2] >> 4, si = (d[at + 2] >> 2) & 3, pad = (d[at + 2] >> 1) & 1;
    if (version == 1 || layer == 4 || bi == 0 || bi == 15 || si == 3) return false;
    static const int rates[2][3][16] = {
        {{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0},
         {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
         {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}},
        {{0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}}};
    static const int srs[4][3] = {{11025, 12000, 8000}, {0, 0, 0}, {22050, 24000, 16000}, {44100, 48000, 32000}};
    int kbps = rates[version == 3 ? 0 : 1][layer - 1][bi];
    int sr = srs[version][si];
    if (layer == 1) {
        f.size = static_cast<size_t>((12 * kbps * 1000 / sr + pad) * 4);
        f.samples = 384;
    } else if (layer == 2 || version == 3) {
        f.size = static_cast<size_t>(144 * kbps * 1000 / sr + pad);
        f.samples = 1152;
    } else {
        f.size = static_cast<size_t>(72 * kbps * 1000 / sr + pad);
        f.samples = 576;
    }
    return f.size >= 4;
}

bool all_zero(std::span<const uint8_t> d) {
    return std::all_of(d.begin(), d.end(), [](uint8_t b) { return b == 0; });
}

struct FsbInfo {
    FsbFile fsb;
    std::vector<uint8_t> dec;
};

void audit_fsb(const fs::path& path, std::map<std::string, FsbInfo>& keep) {
    auto data = read_file(path);
    if (data.empty()) return;
    ++g_files;
    std::vector<uint8_t> dec = data;
    std::string key(fsb_decrypt_any(dec));
    FsbFile fsb;
    try {
        fsb = fsb_parse(dec);
        auto back = fsb_write(fsb, dec);
        if (!key.empty()) back = fsb_encrypt(back, key);
        if (back != data) finding(path, "fsb-roundtrip", "write differs");
    } catch (const std::exception& e) {
        finding(path, "fsb-parse", e.what());
        return;
    }
    if (fsb.magic != FSB4_MAGIC) { finding(path, "fsb-not-fsb4", ""); return; }
    if (fsb_header_md5(fsb) != fsb.header_reserved) finding(path, "fsb-header-md5", "");
    size_t hdr = 0;
    for (const auto& s : fsb.samples) hdr += 80 + s.extra_header_data.size();
    if (hdr + fsb.sample_header_padding.size() != fsb.sample_header_size)
        finding(path, "fsb-header-size", std::to_string(hdr) + " + padding != " + std::to_string(fsb.sample_header_size));
    if (!all_zero(fsb.sample_header_padding)) finding(path, "fsb-header-padding-nonzero", "");
    if (!fsb.sample_header_padding.empty())
        finding(path, "info-fsb-header-padding", std::to_string(fsb.sample_header_padding.size()) + " bytes");
    for (const auto& s : fsb.samples)
        if (!s.extra_header_data.empty()) finding(path, "fsb-extra-header", s.name);
    if (fsb.data_missing_bytes) finding(path, "fsb-truncated", std::to_string(fsb.data_missing_bytes) + " bytes missing");

    size_t off = fsb.data_offset;
    const size_t end = std::min(dec.size(), static_cast<size_t>(fsb.data_offset) + fsb.data_size);
    for (size_t i = 0; i < fsb.samples.size(); ++i) {
        const auto& s = fsb.samples[i];
        const std::string who = "#" + std::to_string(i) + " " + s.name;
        if (off + s.compressed_size > end) { finding(path, "fsb-sample-past-end", who); break; }
        std::span<const uint8_t> audio(dec.data() + off, s.compressed_size);
        size_t padded = (s.compressed_size + 31) & ~size_t(31);
        if (off + padded <= end && !all_zero(std::span<const uint8_t>(dec.data() + off + s.compressed_size, padded - s.compressed_size)))
            finding(path, "fsb-pad-nonzero", who);
        const uint16_t ch = s.num_channels ? s.num_channels : 1;
        if (s.mode & 0x200) {   // MPEG
            size_t at = 0, frames = 0;
            int spf = 0;
            MpegFrame f;
            size_t padded_frames = 0;
            while (at < audio.size() && mpeg_frame(audio, at, f)) {
                at += f.size;
                ++frames;
                spf = f.samples;
                // Some banks pad every frame with zeros to a multiple of 16 bytes
                // (multichannel MPEG, whose channel pairs' frames alternate).
                size_t aligned = (at + 15) & ~size_t(15);
                if (aligned != at && aligned <= audio.size() && !mpeg_frame(audio, at, f) &&
                    all_zero(audio.subspan(at, aligned - at)) && mpeg_frame(audio, aligned, f)) {
                    at = aligned;
                    ++padded_frames;
                }
            }
            if (padded_frames) finding(path, "info-fsb-mpeg-frames-padded-16", who);
            if (at > audio.size()) finding(path, "fsb-mpeg-frame-past-end", who);
            else if (!all_zero(audio.subspan(at))) finding(path, "fsb-mpeg-trailing-data", who + " " + std::to_string(audio.size() - at) + " bytes after " + std::to_string(frames) + " frames");
            // Frames per channel pair: FMOD interleaves stereo pairs' frames for >2 channels.
            size_t streams = (ch + 1) / 2;
            size_t per = frames / std::max<size_t>(streams, 1);
            if (spf && (per * spf < s.length_samples || per * spf >= s.length_samples + 2 * spf))
                finding(path, "fsb-mpeg-length", who + " " + std::to_string(per) + " frames x " + std::to_string(spf) + " vs length " + std::to_string(s.length_samples));
        } else if (s.mode & 0x400000) {   // IMA ADPCM
            size_t blocks = (s.length_samples + 63) / 64;
            if (s.compressed_size != blocks * 36 * ch)
                finding(path, "fsb-adpcm-size", who + " " + std::to_string(s.compressed_size) + " vs " + std::to_string(blocks * 36 * ch));
        } else if (s.mode & 0x10) {   // PCM16
            if (s.compressed_size != size_t(s.length_samples) * 2 * ch)
                finding(path, "fsb-pcm-size", who);
        } else {
            finding(path, "info-fsb-codec", who + " mode " + std::to_string(s.mode));
        }
        if (s.loop_end && s.loop_end >= s.length_samples) finding(path, "fsb-loop-end", who);
        if (s.loop_start > s.loop_end) finding(path, "fsb-loop-order", who);
        off += padded;
    }
    if (off != static_cast<size_t>(fsb.data_offset) + fsb.data_size && !fsb.data_missing_bytes)
        finding(path, "fsb-data-size", "samples end at " + std::to_string(off - fsb.data_offset) + " of " + std::to_string(fsb.data_size));
    keep[lower(path.stem().string())] = {std::move(fsb), std::move(dec)};
}


void audit_fev(const fs::path& path, const std::map<std::string, FsbInfo>& fsbs) {
    auto data = read_file(path);
    if (data.empty()) return;
    ++g_files;
    FevFile fev;
    try {
        fev = fev_parse(data);
        if (fev_write(fev) != data) finding(path, "fev-roundtrip", "write differs");
    } catch (const std::exception& e) {
        finding(path, "fev-parse", e.what());
        return;
    }
    if (!fev.music_data.unparsed.empty()) finding(path, "fev-opaque-music", fev.music_data.parse_error);
    for (const auto& c : fev.riff.extra_chunks) finding(path, "fev-opaque-chunk", c.id);

    for (const auto& b : fev.banks) {
        auto it = fsbs.find(lower(b.name));
        if (it == fsbs.end()) { finding(path, "info-fev-bank-no-fsb", b.name); continue; }
        const auto& fsb = it->second.fsb;
        if (fsb.bank_checksums[0] != b.fsb_checksum[0] || fsb.bank_checksums[1] != b.fsb_checksum[1])
            finding(path, "fev-bank-checksum", b.name);
    }
    // Sound definitions some event plays (Designer gives the others' waveforms no
    // sample of their own: their bank index is whatever it was left at).
    std::vector<bool> used(fev.sound_definitions.size());
    std::function<void(const std::vector<FevEventGroup>&)> walk = [&](const std::vector<FevEventGroup>& gs) {
        for (const auto& g : gs) {
            for (const auto& ev : g.events)
                for (const auto& l : ev.layers)
                    for (const auto& si : l.sound_instances)
                        if (si.sound_definition_index < used.size()) used[si.sound_definition_index] = true;
            walk(g.subgroups);
        }
    };
    walk(fev.event_groups);
    // Per bank: which file names its samples have.
    std::map<std::string, std::map<uint32_t, std::set<std::string>>> files;
    for (size_t sdi = 0; sdi < fev.sound_definitions.size(); ++sdi) {
        const auto& sd = fev.sound_definitions[sdi];
        for (const auto& wf : sd.waveforms) {
            const auto* wp = std::get_if<FevWavetableParams>(&wf.params);
            if (!wp) continue;
            files[wp->bank_name][wp->bank_sample_index].insert(wp->filename);
            auto it = fsbs.find(lower(wp->bank_name));
            if (it == fsbs.end()) continue;
            const auto& fsb = it->second.fsb;
            if (wp->bank_sample_index >= fsb.samples.size()) {
                finding(path, used[sdi] ? "fev-wave-index-range" : "info-unused-wave-index-range", wp->filename);
                continue;
            }
            const auto& s = fsb.samples[wp->bank_sample_index];
            std::string want = fsb_sample_name(wp->filename).substr(0, 29);
            bool name_ok = lower(s.name) == lower(want);
            if (!name_ok) {
                // Its sample is someone else's: an unused sound definition (Designer
                // gives its waveforms no sample) — not a finding unless the length matches.
                finding(path, "info-fev-wave-name", wp->filename + " -> sample " + std::to_string(wp->bank_sample_index) + " " + s.name);
                continue;
            }
            // The FEV keeps the source file's length; the encoder adds up to two
            // frames of padding to the FSB sample.
            if (s.default_freq) {
                double ms = double(s.length_samples) * 1000.0 / s.default_freq;
                double slack = 2 * 1152 * 1000.0 / s.default_freq + 1.0;
                if (wp->length_ms > ms + 1.0 || ms - wp->length_ms > slack)
                    finding(path, "fev-wave-length", wp->filename + " " + std::to_string(wp->length_ms) + " ms vs " + std::to_string(ms));
            }
        }
    }
    // Bank checksum: the MD5 of the bank's sample names in order (fsb_bank_checksum),
    // where the FEV names every sample: waveforms whose sample is their own, and
    // music files (named only in FEVs with smpf).
    std::vector<FdpMusicFile> music;
    try { music = fdp_music_files(fev); } catch (const std::exception&) {}
    for (const auto& mf : music) files[mf.bank_name][mf.bank_sample_index].insert(mf.filename);
    for (const auto& b : fev.banks) {
        auto it = fsbs.find(lower(b.name));
        if (it == fsbs.end()) continue;
        const auto& fsb = it->second.fsb;
        std::vector<std::string> names;
        for (uint32_t i = 0; i < fsb.samples.size(); ++i) {
            std::string pick;
            if (auto f = files[b.name].find(i); f != files[b.name].end())
                for (const auto& n : f->second)
                    if (lower(fsb_sample_name(n).substr(0, 29)) == lower(fsb.samples[i].name)) pick = n;
            if (pick.empty()) break;
            names.push_back(pick);
        }
        if (names.size() != fsb.samples.size()) { finding(path, "info-bank-checksum-unchecked", b.name); continue; }
        auto ck = fsb_bank_checksum(names);
        if (ck[0] != b.fsb_checksum[0] || ck[1] != b.fsb_checksum[1]) finding(path, "fev-bank-checksum-not-names-md5", b.name);
        else finding(path, "info-bank-checksum-ok", b.name);
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: fmod_audit <dir-or-file>...\n");
        return 2;
    }
    for (int i = 1; i < argc; ++i) {
        // Directories one at a time: a FEV is checked against the FSBs beside it.
        std::map<fs::path, std::vector<fs::path>> by_dir;
        fs::path root = argv[i];
        if (fs::is_regular_file(root)) by_dir[root.parent_path()].push_back(root);
        else
            for (const auto& e : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied))
                if (e.is_regular_file()) {
                    std::string x = lower(e.path().extension().string());
                    if (x == ".fsb" || x == ".fev") by_dir[e.path().parent_path()].push_back(e.path());
                }
        for (auto& [dir, list] : by_dir) {
            std::map<std::string, FsbInfo> fsbs;
            for (const auto& p : list)
                if (lower(p.extension().string()) == ".fsb") audit_fsb(p, fsbs);
            for (const auto& p : list)
                if (lower(p.extension().string()) == ".fev") audit_fev(p, fsbs);
        }
    }
    fprintf(stderr, "%zu files\n", g_files);
    for (const auto& [k, n] : g_counts) fprintf(stderr, "%8d  %s\n", n, k.c_str());
    return 0;
}
