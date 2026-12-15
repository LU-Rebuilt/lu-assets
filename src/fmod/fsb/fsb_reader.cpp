#include "fmod/fsb/fsb_reader.h"
#include "common/binary_reader/binary_reader.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace lu::assets {

bool fsb_decrypt(std::vector<uint8_t>& data, std::string_view key) {
    if (data.size() < 48) return false;
    if (key.empty()) return false;

    // FSB4 encryption (fmodex.dll FUN_10040d7e):
    //   plaintext[i] = bit_reverse(ciphertext[i]) XOR key[i % key_len]
    //
    // The cipher covers the ENTIRE file — headers AND audio sample data.
    // (Previously assumed only headers were encrypted, but testing confirmed
    // audio data also requires decryption to produce valid MP3 frames.)
    const size_t key_len = key.size();

    // Check the magic on a decrypted copy first, so a wrong key leaves `data` as it was.
    uint8_t magic_bytes[4];
    for (size_t i = 0; i < 4; ++i) {
        magic_bytes[i] = fsb_bit_reverse(data[i]) ^ static_cast<uint8_t>(key[i % key_len]);
    }
    uint32_t magic;
    std::memcpy(&magic, magic_bytes, 4);
    if (magic != FSB4_MAGIC && magic != FSB5_MAGIC) return false;

    for (size_t i = 0; i < data.size(); ++i) {
        data[i] = fsb_bit_reverse(data[i]) ^ static_cast<uint8_t>(key[i % key_len]);
    }
    return true;
}

std::span<const uint8_t> fsb_sample_data(const FsbFile& fsb, std::span<const uint8_t> decrypted,
                                         size_t index) {
    if (index >= fsb.samples.size()) throw FsbError("FSB: sample index out of range");
    size_t offset = fsb.data_offset;
    for (size_t i = 0; i < index; ++i) offset += (fsb.samples[i].compressed_size + 31) & ~size_t(31);
    size_t size = fsb.samples[index].compressed_size;
    if (offset > decrypted.size() || size > decrypted.size() - offset) {
        throw FsbError("FSB: sample " + std::to_string(index) + " runs past the end of the data");
    }
    return decrypted.subspan(offset, size);
}

size_t fsb_mpeg_frame_size(std::span<const uint8_t> d, size_t at) {
    if (at + 4 > d.size() || d[at] != 0xFF || (d[at + 1] & 0xE0) != 0xE0) return 0;
    const int version = (d[at + 1] >> 3) & 3;   // 3 MPEG-1, 2 MPEG-2, 0 MPEG-2.5
    const int layer = 4 - ((d[at + 1] >> 1) & 3);
    const int bi = d[at + 2] >> 4, si = (d[at + 2] >> 2) & 3, pad = (d[at + 2] >> 1) & 1;
    if (version == 1 || layer == 4 || bi == 0 || bi == 15 || si == 3) return 0;
    static const int rates[2][3][16] = {
        {{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0},
         {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
         {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}},
        {{0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}}};
    static const int srs[4][3] = {{11025, 12000, 8000}, {0, 0, 0}, {22050, 24000, 16000}, {44100, 48000, 32000}};
    const int kbps = rates[version == 3 ? 0 : 1][layer - 1][bi];
    const int sr = srs[version][si];
    if (layer == 1) return static_cast<size_t>((12 * kbps * 1000 / sr + pad) * 4);
    if (layer == 2 || version == 3) return static_cast<size_t>(144 * kbps * 1000 / sr + pad);
    return static_cast<size_t>(72 * kbps * 1000 / sr + pad);
}

std::vector<std::vector<uint8_t>> fsb_mpeg_streams(std::span<const uint8_t> d, uint16_t channels) {
    const size_t pairs = channels > 2 ? (channels + 1) / 2 : 1;
    std::vector<std::vector<uint8_t>> out(pairs);
    size_t at = 0, n = 0;
    while (at < d.size()) {
        size_t size = fsb_mpeg_frame_size(d, at);
        if (!size) {
            // Zero padding: to the next 16-byte boundary between frames, or the rest.
            size_t next = pairs > 1 ? (at + 15) & ~size_t(15) : d.size();
            if (next == at) next = d.size();
            bool zeros = std::all_of(d.begin() + at, d.begin() + std::min(next, d.size()), [](uint8_t b) { return b == 0; });
            if (!zeros) throw FsbError("FSB: MPEG sample has data that is not a frame at byte " + std::to_string(at));
            at = next;
            continue;
        }
        if (at + size > d.size()) throw FsbError("FSB: MPEG frame runs past the sample at byte " + std::to_string(at));
        auto& s = out[n++ % pairs];
        s.insert(s.end(), d.begin() + at, d.begin() + at + size);
        at += size;
    }
    return out;
}

FsbSource fsb_source(const FsbSampleHeader& s, uint32_t length_ms, bool looped) {
    const uint64_t L = s.length_samples;
    FsbSource out;
    if (L == 0) return out;
    // Frames the encoder may have padded: MPEG-1 layer II/III frames are 1152 samples,
    // MPEG-2 layer III 576; other codecs keep the length.
    uint64_t unit = 1;
    if (s.mode & 0x200) unit = L % 1152 == 0 ? 1152 : L % 576 == 0 ? 576 : 1;
    uint64_t lo = L - unit + 1, hi = L;
    if (length_ms && s.default_freq) {
        uint64_t f = s.default_freq;
        uint64_t mlo = (uint64_t(length_ms) * f + 999) / 1000;
        uint64_t mhi = ((uint64_t(length_ms) + 1) * f + 999) / 1000 - 1;
        if (std::max(lo, mlo) <= std::min(hi, mhi)) {
            lo = std::max(lo, mlo);
            hi = std::min(hi, mhi);
        }
    }
    const uint64_t ls = s.loop_start, le = s.loop_end;
    // A one-shot sample's loop end lies inside the source; one past it means the
    // points were scaled after all (a looping sound plays it too).
    if (le + 1 > hi) looped = true;
    uint64_t F;
    if (!looped) {
        if (le + 1 >= lo) {
            F = le + 1;
        } else {
            F = lo;
            out.has_loop = true;
        }
        if (ls != 0) out.has_loop = true;
        out.loop_start = static_cast<uint32_t>(ls);
        out.loop_end = static_cast<uint32_t>(le);
    } else {
        F = length_ms ? lo : hi;
        if (ls != 0 || le != L - 1) {
            out.has_loop = true;
            // The source points that scale to the bank's.
            auto scaled = [&](uint64_t p) { return static_cast<uint64_t>(std::llround(double(p) * double(L) / double(F))); };
            auto unscale = [&](uint64_t t) {
                uint64_t p0 = t * F / L;
                for (uint64_t p = p0 > 1 ? p0 - 1 : 0; p <= p0 + 2 && p < F; ++p)
                    if (scaled(p) == t) return p;
                return std::min(p0, F - 1);
            };
            out.loop_start = static_cast<uint32_t>(unscale(ls));
            out.loop_end = static_cast<uint32_t>(unscale(le));
        }
    }
    out.frames = static_cast<uint32_t>(F);
    return out;
}

bool fsb_mpeg_info(std::span<const uint8_t> d, FsbMpegInfo& out) {
    // kbit/s by [MPEG-1 ? 0 : 1][layer 1..3][index]
    static const int rates[2][3][16] = {
        {{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0},
         {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
         {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}},
        {{0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}},
    };
    for (size_t i = 0; i + 3 < d.size() && i < 4096; ++i) {
        if (d[i] != 0xFF || (d[i + 1] & 0xE0) != 0xE0) continue;
        int version = (d[i + 1] >> 3) & 3;  // 3 = MPEG-1, 2 = MPEG-2, 0 = MPEG-2.5
        int layer_bits = (d[i + 1] >> 1) & 3;
        int index = d[i + 2] >> 4;
        if (version == 1 || layer_bits == 0 || index == 0 || index == 15) continue;
        out.version = version == 3 ? 1 : version == 2 ? 2 : 25;
        out.layer = 4 - layer_bits;
        out.bitrate_kbps = rates[version == 3 ? 0 : 1][out.layer - 1][index];
        return true;
    }
    return false;
}

std::string_view fsb_decrypt_any(std::vector<uint8_t>& data) {
    for (std::string_view key : FSB_LU_KEYS) {
        if (fsb_decrypt(data, key)) return key;
    }
    return {};
}

std::array<uint32_t, 2> fsb_read_bank_checksums(std::span<const uint8_t> decrypted_header) {
    if (decrypted_header.size() < 32) return {0, 0};
    uint32_t magic;
    std::memcpy(&magic, decrypted_header.data(), 4);
    if (magic != FSB4_MAGIC) return {0, 0};
    // FSB4 header layout: magic(4) + num_samples(4) + shdrsize(4) + datasize(4) +
    //                     version(4) + mode(4) + bank_checksums[2×4]
    // → bank_checksums at offset 24
    uint32_t ck0, ck1;
    std::memcpy(&ck0, decrypted_header.data() + 24, 4);
    std::memcpy(&ck1, decrypted_header.data() + 28, 4);
    return {ck0, ck1};
}

std::array<uint32_t, 2> fsb_extract_bank_checksums(std::span<const uint8_t> data,
                                                    std::string_view key) {
    if (data.size() < 48) return {0, 0};

    // Check if already decrypted
    uint32_t magic;
    std::memcpy(&magic, data.data(), 4);
    if (magic == FSB4_MAGIC || magic == FSB5_MAGIC) {
        return fsb_read_bank_checksums(data.first(32));
    }

    // Decrypt the main 48-byte header into a temporary buffer.
    // Checksums are at offset 24-31, entirely within those 48 bytes,
    // so we don't need to decrypt the sample headers here.
    const size_t key_len = key.size();
    std::array<uint8_t, 48> header_buf;
    for (size_t i = 0; i < 48; ++i) {
        header_buf[i] = fsb_bit_reverse(data[i]) ^ static_cast<uint8_t>(key[i % key_len]);
    }
    return fsb_read_bank_checksums(std::span<const uint8_t>(header_buf));
}

FsbFile fsb_parse(std::span<const uint8_t> data) {
    if (data.size() < 48) {
        throw FsbError("FSB: file too small for header");
    }

    BinaryReader r(data);
    FsbFile fsb;

    fsb.magic = r.read_u32();
    if (fsb.magic != FSB4_MAGIC && fsb.magic != FSB5_MAGIC) {
        fsb.encrypted = true;
        throw FsbError("FSB: invalid magic — file may be encrypted (use fsb_decrypt first)");
    }

    if (fsb.magic == FSB4_MAGIC) {
        // FSB4 header (48 bytes total)
        fsb.num_samples        = r.read_u32();
        fsb.sample_header_size = r.read_u32();
        fsb.data_size          = r.read_u32();
        fsb.version            = r.read_u32();
        fsb.mode               = r.read_u32();
        // Bank checksum at offset 24 (fsb_bank_checksum), also in the FEV bank entry.
        fsb.bank_checksums[0] = r.read_u32();
        fsb.bank_checksums[1] = r.read_u32();

        // Bytes 32–47: the header MD5 (fsb_header_md5). FMOD Ex uses it as the bank's
        // identity in its sound bank cache (fmodex.dll FUN_10040d7e copies the 48-byte
        // header into a cache-lookup struct and compares these 16 bytes, FUN_1001842b).
        auto reserved = r.read_bytes(16);
        std::copy(reserved.begin(), reserved.end(), fsb.header_reserved.begin());

        // Parse sample headers
        fsb.samples.reserve(fsb.num_samples);
        for (uint32_t i = 0; i < fsb.num_samples; ++i) {
            if (r.remaining() < 80) break;

            FsbSampleHeader sample;
            uint16_t header_size = r.read_u16();

            // Name: a fixed 30-byte field, NUL-padded — but a name that is exactly
            // 30 characters fills the field with NO NUL terminator (e.g.
            // "GF_Gorilla_Breathing_Mad_1.wav"), so the string must be bounded to the
            // 30 bytes explicitly and only then trimmed at the first NUL. Constructing
            // from a bare const char* would overrun into the next field when no NUL is
            // present.
            auto name_bytes = r.read_bytes(30);
            sample.name = std::string(reinterpret_cast<const char*>(name_bytes.data()), 30);
            auto null_pos = sample.name.find('\0');
            if (null_pos != std::string::npos) sample.name.resize(null_pos);

            sample.length_samples  = r.read_u32();
            sample.compressed_size = r.read_u32();
            sample.loop_start      = r.read_u32();
            sample.loop_end        = r.read_u32();
            sample.mode            = r.read_u32();
            sample.default_freq    = r.read_u32();
            // Normalize at parse time: vol is raw 0–255, pan is 0–255 with 128=center
            sample.default_vol     = r.read_u16() / 255.0f;
            sample.default_pan     = static_cast<int16_t>(r.read_u16()) - 128;
            sample.default_pri     = r.read_u16();
            sample.num_channels    = r.read_u16();
            sample.min_distance    = r.read_f32();
            sample.max_distance    = r.read_f32();
            sample.var_freq        = r.read_u32();
            sample.var_vol         = r.read_u16();
            sample.var_pan         = r.read_u16();

            // Store any extra header data beyond the 80-byte base.
            // Contains codec-specific fields (Vorbis/AT3) when header_size > 80.
            // All 98 LU client FSBs use exactly 80-byte headers, so this is empty.
            if (header_size > 80) {
                auto extra = r.read_bytes(header_size - 80);
                sample.extra_header_data.assign(extra.begin(), extra.end());
            }

            fsb.samples.push_back(std::move(sample));
        }

        // The sample headers just parsed may not fully account for
        // sample_header_size — a real, occasionally-present trailing zero-padding
        // gap between the last sample header and the audio data (see
        // FsbFile::sample_header_padding). r's position right now is exactly the
        // true end of sample header content; sample_header_size may extend past it.
        fsb.data_offset = 48 + fsb.sample_header_size;
        if (fsb.data_offset > r.pos()) {
            size_t padding_size = fsb.data_offset - r.pos();
            auto padding = r.read_bytes(padding_size);
            fsb.sample_header_padding.assign(padding.begin(), padding.end());
        }
    }
    else if (fsb.magic == FSB5_MAGIC) {
        // FSB5 header (different layout — bank checksums not applicable)
        fsb.version            = r.read_u32();
        fsb.num_samples        = r.read_u32();
        fsb.sample_header_size = r.read_u32();
        fsb.data_size          = r.read_u32();
        fsb.mode               = r.read_u32(); // codec
        fsb.data_offset        = 60 + fsb.sample_header_size;
    }

    // A header whose audio region runs past the end of the file (seen only in a
    // community-built Music_Global_Patch_1_12.fsb, 16 bytes short): record how much
    // is missing rather than refusing the file.
    if (fsb.data_offset + fsb.data_size > data.size()) {
        fsb.data_missing_bytes = fsb.data_offset + fsb.data_size - std::max(data.size(), fsb.data_offset);
    }
    return fsb;
}

} // namespace lu::assets
