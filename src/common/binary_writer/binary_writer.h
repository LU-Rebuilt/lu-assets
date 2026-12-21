#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <stdexcept>

#include "common/utf16/utf16.h"

namespace lu::assets {

class BinaryWriter {
public:
    void write_u8(uint8_t v)   { buf_.push_back(v); }
    void write_u16(uint16_t v) { append(&v, 2); }
    void write_s16(int16_t v)  { append(&v, 2); }
    void write_u32(uint32_t v) { append(&v, 4); }
    void write_s32(int32_t v)  { append(&v, 4); }
    void write_u64(uint64_t v) { append(&v, 8); }
    void write_f32(float v)    { append(&v, 4); }
    void write_bool(bool v)    { write_u8(v ? 1 : 0); }

    void write_string8(std::string_view s) {
        if (s.size() > 0xFF) throw std::length_error("write_string8: string longer than 255 bytes");
        write_u8(static_cast<uint8_t>(s.size()));
        buf_.insert(buf_.end(), s.begin(), s.end());
    }

    void write_string32(std::string_view s) {
        write_u32(static_cast<uint32_t>(s.size()));
        buf_.insert(buf_.end(), s.begin(), s.end());
    }

    void write_wstr8(std::string_view s) {
        if (s.size() > 0xFF) throw std::length_error("write_wstr8: string longer than 255 characters");
        write_u8(static_cast<uint8_t>(s.size()));
        for (char c : s) write_u16(static_cast<uint16_t>(static_cast<uint8_t>(c)));
    }

    void write_wstr32(std::string_view s) {
        write_u32(static_cast<uint32_t>(s.size()));
        for (char c : s) write_u16(static_cast<uint16_t>(static_cast<uint8_t>(c)));
    }

    // Lossless wide strings: UTF-8/WTF-8 in, UTF-16LE out (inverse of
    // BinaryReader::read_wstr8_utf8 / read_wstr32_utf8). The count is in code units.
    void write_wstr8_utf8(std::string_view s) {
        auto units = utf8_to_utf16(s);
        if (units.size() > 0xFF) throw std::length_error("write_wstr8_utf8: string longer than 255 code units");
        write_u8(static_cast<uint8_t>(units.size()));
        for (uint16_t u : units) write_u16(u);
    }
    void write_wstr32_utf8(std::string_view s) {
        auto units = utf8_to_utf16(s);
        write_u32(static_cast<uint32_t>(units.size()));
        for (uint16_t u : units) write_u16(u);
    }

    void write_u4_str(std::string_view s) {
        write_u32(static_cast<uint32_t>(s.size()));
        buf_.insert(buf_.end(), s.begin(), s.end());
    }

    void write_fixed_str(std::string_view s, size_t field_size) {
        size_t copy = (s.size() < field_size) ? s.size() : field_size;
        buf_.insert(buf_.end(), s.begin(), s.begin() + copy);
        for (size_t i = copy; i < field_size; ++i) buf_.push_back(0);
    }

    void write_bytes(const uint8_t* data, size_t n) {
        buf_.insert(buf_.end(), data, data + n);
    }

    void write_zeros(size_t n) {
        buf_.insert(buf_.end(), n, 0);
    }

    size_t pos() const { return buf_.size(); }

    void patch_u32(size_t offset, uint32_t v) {
        std::memcpy(buf_.data() + offset, &v, 4);
    }

    const std::vector<uint8_t>& data() const { return buf_; }
    std::vector<uint8_t>&       data()       { return buf_; }

private:
    void append(const void* v, size_t n) {
        const auto* p = static_cast<const uint8_t*>(v);
        buf_.insert(buf_.end(), p, p + n);
    }

    std::vector<uint8_t> buf_;
};

} // namespace lu::assets
