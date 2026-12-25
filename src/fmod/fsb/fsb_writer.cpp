#include "fmod/fsb/fsb_writer.h"
#include "fmod/fsb/fsb_reader.h"

#include <cctype>
#include "common/binary_writer/binary_writer.h"
#include "common/md5/md5.h"

#include <cstring>
#include <string>

namespace lu::assets {

namespace {

// The 48-byte header (its checksum fields zeroed when `zero_checksums`) and the
// sample headers, without the padding after them.
void write_headers(BinaryWriter& w, const FsbFile& fsb, bool zero_checksums) {
    // --- 48-byte FSB4 header ---
    w.write_u32(fsb.magic);
    w.write_u32(fsb.num_samples);
    w.write_u32(fsb.sample_header_size);
    w.write_u32(fsb.data_size);
    w.write_u32(fsb.version);
    w.write_u32(fsb.mode);
    if (zero_checksums) {
        const uint8_t zeros[24] = {};
        w.write_bytes(zeros, sizeof(zeros));
    } else {
        w.write_u32(fsb.bank_checksums[0]);
        w.write_u32(fsb.bank_checksums[1]);
        w.write_bytes(fsb.header_reserved.data(), fsb.header_reserved.size());
    }

    // --- Sample headers ---
    for (const FsbSampleHeader& s : fsb.samples) {
        // A name of exactly 30 bytes is valid — it fills the fixed 30-byte field with
        // no NUL terminator (real files do this, e.g. "GF_Gorilla_Breathing_Mad_1.wav").
        // write_fixed_str copies min(size, 30) bytes then zero-pads the remainder.
        if (s.name.size() > 30) {
            throw FsbError("FSB write: sample name '" + s.name +
                           "' exceeds the 30-byte name field");
        }
        uint16_t header_size = static_cast<uint16_t>(80 + s.extra_header_data.size());
        w.write_u16(header_size);
        w.write_fixed_str(s.name, 30);
        w.write_u32(s.length_samples);
        w.write_u32(s.compressed_size);
        w.write_u32(s.loop_start);
        w.write_u32(s.loop_end);
        w.write_u32(s.mode);
        w.write_u32(s.default_freq);
        // Reverse the parser's normalization: float 0.0-1.0 -> raw 0-255,
        // signed -128..127 -> raw 0-255 with 128=center.
        w.write_u16(static_cast<uint16_t>(s.default_vol * 255.0f + 0.5f));
        w.write_u16(static_cast<uint16_t>(s.default_pan + 128));
        w.write_u16(s.default_pri);
        w.write_u16(s.num_channels);
        w.write_f32(s.min_distance);
        w.write_f32(s.max_distance);
        w.write_u32(s.var_freq);
        w.write_u16(s.var_vol);
        w.write_u16(s.var_pan);
        if (!s.extra_header_data.empty()) {
            w.write_bytes(s.extra_header_data.data(), s.extra_header_data.size());
        }
    }

}

} // namespace

std::vector<uint8_t> fsb_write(const FsbFile& fsb, std::span<const uint8_t> original_decrypted_data) {
    if (fsb.magic != FSB4_MAGIC) {
        throw FsbError("FSB write: only FSB4 is supported");
    }
    if (fsb.samples.size() != fsb.num_samples) {
        throw FsbError("FSB write: samples.size() does not match num_samples");
    }

    BinaryWriter w;
    write_headers(w, fsb, false);

    // A real, occasionally-present trailing zero-padding gap between the last
    // sample header and the audio data — see FsbFile::sample_header_padding.
    if (!fsb.sample_header_padding.empty()) {
        w.write_bytes(fsb.sample_header_padding.data(), fsb.sample_header_padding.size());
    }

    // --- Audio sample data ---
    // The audio region is copied verbatim from the original. (Its layout is known:
    // each sample's compressed_size bytes, zero-padded to a multiple of 32 — true of
    // 1,959 of the 1,962 LU FSBs, the other three being community files whose header
    // overstates data_size by 16; see fsb_sample_data.)
    // A file whose header claims more audio than it holds (FsbFile::data_missing_bytes)
    // is written back exactly as it was: header unchanged, the bytes that exist.
    size_t available = original_decrypted_data.size() > fsb.data_offset
                           ? original_decrypted_data.size() - fsb.data_offset : 0;
    if (fsb.data_size - fsb.data_missing_bytes > available) {
        throw FsbError("FSB write: audio data region (data_offset " +
                       std::to_string(fsb.data_offset) + " + data_size " +
                       std::to_string(fsb.data_size) +
                       ") extends past the end of original_decrypted_data");
    }
    w.write_bytes(original_decrypted_data.data() + fsb.data_offset, fsb.data_size - fsb.data_missing_bytes);

    return std::move(w.data());
}

std::vector<uint8_t> fsb_encrypt(std::span<const uint8_t> decrypted_data, std::string_view key) {
    if (key.empty()) {
        throw FsbError("FSB encrypt: key must not be empty");
    }
    std::vector<uint8_t> out(decrypted_data.begin(), decrypted_data.end());
    const size_t key_len = key.size();
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = fsb_bit_reverse(out[i] ^ static_cast<uint8_t>(key[i % key_len]));
    }
    return out;
}

std::vector<uint8_t> fsb_write_samples(const FsbFile& fsb, const std::vector<std::vector<uint8_t>>& samples) {
    if (samples.size() != fsb.samples.size()) throw FsbError("FSB write: one audio buffer per sample is needed");
    std::vector<uint8_t> audio;
    for (size_t i = 0; i < samples.size(); ++i) {
        if (samples[i].size() != fsb.samples[i].compressed_size)
            throw FsbError("FSB write: sample " + std::to_string(i) + " audio is not compressed_size bytes");
        audio.insert(audio.end(), samples[i].begin(), samples[i].end());
        audio.resize((audio.size() + 31) & ~size_t(31), 0);
    }
    if (audio.size() != fsb.data_size) throw FsbError("FSB write: the samples do not add up to data_size");
    FsbFile copy = fsb;
    copy.data_missing_bytes = 0;
    std::vector<uint8_t> whole(fsb.data_offset, 0);
    whole.insert(whole.end(), audio.begin(), audio.end());
    return fsb_write(copy, whole);
}

std::vector<uint8_t> fsb_replace_samples(const FsbFile& built, std::span<const uint8_t> built_decrypted,
                                         const std::vector<std::optional<FsbSampleReplacement>>& replace) {
    if (replace.size() != built.samples.size())
        throw FsbError("FSB replace: one entry per sample of the built bank is needed");
    FsbFile out = built;
    std::vector<std::vector<uint8_t>> audio(built.samples.size());
    uint64_t data_size = 0;
    for (size_t i = 0; i < built.samples.size(); ++i) {
        auto& h = out.samples[i];
        if (const auto& r = replace[i]) {
            const auto& o = r->header;
            if (r->audio.size() != o.compressed_size)
                throw FsbError("FSB replace: sample " + std::to_string(i) + " audio is not compressed_size bytes");
            if (o.extra_header_data.size() != h.extra_header_data.size())
                throw FsbError("FSB replace: sample " + std::to_string(i) + " has a different header size");
            if ((o.mode & 0x7u) != (h.mode & 0x7u))
                throw FsbError("FSB replace: sample " + std::to_string(i) + " ('" + h.name +
                               "') has a different loop mode");
            h.length_samples = o.length_samples;
            h.compressed_size = o.compressed_size;
            h.loop_start = o.loop_start;
            h.loop_end = o.loop_end;
            h.mode = o.mode;
            h.default_freq = o.default_freq;
            h.num_channels = o.num_channels;
            audio[i] = r->audio;
        } else {
            auto d = fsb_sample_data(built, built_decrypted, i);
            audio[i].assign(d.begin(), d.end());
        }
        data_size += (audio[i].size() + 31) & ~uint64_t(31);
    }
    if (data_size > UINT32_MAX) throw FsbError("FSB replace: the audio exceeds 4 GiB");
    out.data_size = static_cast<uint32_t>(data_size);
    if (built.header_reserved == fsb_header_md5(built)) out.header_reserved = fsb_header_md5(out);
    return fsb_write_samples(out, audio);
}

std::string fsb_sample_name(std::string_view source_file) {
    size_t start = source_file.find_last_of("/\\");
    start = start == std::string_view::npos ? 0 : start + 1;
    std::string_view base = source_file.substr(start);
    size_t dot = base.find_last_of('.');
    if (dot != std::string_view::npos && dot > 0) base = base.substr(0, dot);
    return std::string(base);
}

bool fsb_sample_built_from(const FsbSampleHeader& sample, std::string_view source_file) {
    auto lower = [](std::string_view v) {
        std::string o(v);
        for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return o;
    };
    const std::string name = lower(sample.name);
    if (lower(fsb_sample_name(source_file).substr(0, 29)) == name) return true;
    size_t start = source_file.find_last_of("/\\");
    std::string base = lower(source_file.substr(start == std::string_view::npos ? 0 : start + 1));
    return base.substr(0, 30) == name || base.substr(0, 29) == name;
}

std::array<uint32_t, 2> fsb_bank_checksum(std::span<const std::string> source_files) {
    Md5 md5;
    for (const auto& f : source_files) md5.update(fsb_sample_name(f));
    auto d = md5.finish();
    return {static_cast<uint32_t>(d[0] | d[1] << 8 | d[2] << 16 | uint32_t(d[3]) << 24),
            static_cast<uint32_t>(d[4] | d[5] << 8 | d[6] << 16 | uint32_t(d[7]) << 24)};
}

std::array<uint32_t, 2> fsb_bank_checksum_428(std::span<const FsbNamedMode> samples) {
    Md5 md5;
    for (const auto& s : samples) {
        const size_t slash = s.source_file.find_last_of("/\\");
        md5.update(slash == std::string::npos ? s.source_file : s.source_file.substr(slash + 1));
        const uint32_t mode = s.mode & 0x102800;
        const std::array<uint8_t, 4> bytes{static_cast<uint8_t>(mode), static_cast<uint8_t>(mode >> 8), static_cast<uint8_t>(mode >> 16), static_cast<uint8_t>(mode >> 24)};
        md5.update(std::span<const uint8_t>(bytes));
    }
    auto d = md5.finish();
    return {static_cast<uint32_t>(d[0] | d[1] << 8 | d[2] << 16 | uint32_t(d[3]) << 24),
            static_cast<uint32_t>(d[4] | d[5] << 8 | d[6] << 16 | uint32_t(d[7]) << 24)};
}

std::array<uint8_t, 16> fsb_header_md5(const FsbFile& fsb) {
    BinaryWriter header;
    write_headers(header, fsb, true);
    const auto& bytes = header.data();
    Md5 md5;
    md5.update(std::span<const uint8_t>(bytes).subspan(48));
    md5.update(std::span<const uint8_t>(bytes).first(48));
    return md5.finish();
}

} // namespace lu::assets
