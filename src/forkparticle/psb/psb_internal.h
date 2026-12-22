#pragma once
// psb_internal.h — the parts of the .psb reader and writer that the .peb ones use too: a
// Particle Studio project holds the same records, stored one after the other instead of at
// offsets. Not part of the library's interface.

#include "forkparticle/psb/psb_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace lu::assets::psb_detail {

// The file plus a record of every byte range the reader has explained, so that bytes
// nothing accounts for are reported instead of silently skipped.
class Image {
public:
    explicit Image(std::span<const uint8_t> d, bool wide_records = false) : d_(d), wide(wide_records) {}

    // Emitter version 116 (Particle Studio projects only) has longer records with room for
    // full paths. The fields LU knows are at the same place in an info.
    size_t info_size() const { return wide ? 0x200 : kPsbInfoSize; }
    size_t asset_size() const { return wide ? 0x120 : kPsbAssetSize; }
    size_t asset_key_size() const { return wide ? 0x104 : 0x28; }

    size_t size() const { return d_.size(); }

    void take(uint64_t off, uint64_t len, const char* what) {
        if (off > d_.size() || len > d_.size() - off) {
            throw PsbError(std::string("PSB: ") + what + " at 0x" + hex(off) + " (+0x" + hex(len) +
                           ") runs past the end of the file (0x" + hex(d_.size()) + " bytes)");
        }
        if (len) used_.emplace_back(static_cast<size_t>(off), static_cast<size_t>(off + len));
    }

    uint32_t u32(size_t o) const { uint32_t v; std::memcpy(&v, d_.data() + o, 4); return v; }
    int32_t i32(size_t o) const { int32_t v; std::memcpy(&v, d_.data() + o, 4); return v; }
    float f32(size_t o) const { float v; std::memcpy(&v, d_.data() + o, 4); return v; }
    template <size_t N>
    void bytes(size_t o, std::array<uint8_t, N>& out) const { std::memcpy(out.data(), d_.data() + o, N); }
    template <size_t N>
    void floats(size_t o, std::array<float, N>& out) const { std::memcpy(out.data(), d_.data() + o, N * 4); }
    PsbColor color(size_t o) const { PsbColor c; std::memcpy(&c, d_.data() + o, 16); return c; }
    const uint8_t* at(size_t o) const { return d_.data() + o; }

    // Throws if any byte of the file is not part of a structure the reader parsed.
    void check_covered() {
        std::sort(used_.begin(), used_.end());
        size_t pos = 0;
        for (const auto& [a, b] : used_) {
            if (a > pos) gap(pos, a);
            pos = std::max(pos, b);
        }
        if (pos < d_.size()) gap(pos, d_.size());
    }

    static std::string hex(uint64_t v) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "%llx", static_cast<unsigned long long>(v));
        return buf;
    }

private:
    [[noreturn]] void gap(size_t a, size_t b) {
        throw PsbError("PSB: bytes 0x" + hex(a) + "-0x" + hex(b) +
                       " are not part of any structure the format defines");
    }

    std::span<const uint8_t> d_;
    std::vector<std::pair<size_t, size_t>> used_;

public:
    const bool wide;
};

std::vector<PsbAsset> read_assets(Image& img, int32_t n, uint64_t at, const char* what);
std::vector<PsbChunk> read_chunks(Image& img, int32_t size, uint64_t at);
std::vector<PsbForce> read_forces(Image& img, int32_t n, uint64_t at);
PsbAnimTrack read_track(Image& img, uint64_t t, int32_t size, int depth);
// The info's own fields, without the arrays its offsets point at.
void read_info_fields(const Image& img, size_t o, PsbEmitterInfo& e);
// Fill the convenience views (textures, texture_uv_rects, emitter_name).
void fill_views(PsbFile& psb);

class Out {
public:
    void ensure(size_t end) { if (buf.size() < end) buf.resize(end, 0); }
    void put(size_t o, const void* p, size_t n) { ensure(o + n); std::memcpy(buf.data() + o, p, n); }
    void u32(size_t o, uint32_t v) { put(o, &v, 4); }
    void i32(size_t o, int32_t v) { put(o, &v, 4); }
    void f32(size_t o, float v) { put(o, &v, 4); }
    void color(size_t o, const PsbColor& c) { put(o, &c, 16); }
    std::vector<uint8_t> buf;
};

void write_assets(Out& w, size_t at, const std::vector<PsbAsset>& v);
void write_chunks(Out& w, size_t at, const std::vector<PsbChunk>& v);
void write_forces(Out& w, size_t at, const std::vector<PsbForce>& v);
void write_track(Out& w, size_t t, const PsbAnimTrack& tr, int depth);
void write_info_fields(Out& w, size_t o, const PsbEmitterInfo& e);
void layout_track(PsbAnimTrack& tr);
size_t track_size(const PsbAnimTrack& tr);

} // namespace lu::assets::psb_detail
