#include "lego/lxfml/lxf_archive.h"

#include <zlib.h>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

namespace lu::assets {
namespace {
using Bytes = std::span<const std::uint8_t>;
using Buffer = std::vector<std::uint8_t>;

Bytes slice(Bytes data, std::size_t off, std::size_t size) {
    if (off > data.size() || size > data.size() - off)
        throw std::runtime_error("truncated ZIP record");
    return data.subspan(off, size);
}
std::uint32_t u16(Bytes data, std::size_t pos) {
    const auto b = slice(data, pos, 2);
    return b[0] | (b[1] << 8);
}
std::uint32_t u32(Bytes data, std::size_t pos) {
    return u16(data, pos) | (u16(data, pos + 2) << 16);
}

bool matches(Bytes name, std::string_view expected) {
    return std::equal(name.begin(), name.end(), expected.begin(), expected.end(),
        [](unsigned char a, unsigned char b) {
            auto lower = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; };
            return lower(a) == lower(b);
        });
}

} // namespace

// Read only a named root entry. No archive-controlled path ever reaches the filesystem.
Buffer read_brick_archive_entry(Bytes data, std::string_view expected, std::size_t max_bytes) {
    if (data.size() < 22 || data.size() > max_bytes)
        throw std::runtime_error("invalid ZIP size");
    auto end = data.size() - 22;
    while (u32(data,end) != 0x06054b50 || end + 22 + u16(data,end+20) != data.size()) {
        if (!end || data.size() - end >= 65535 + 22)
            throw std::runtime_error("missing ZIP end record");
        --end;
    }
    const auto count = u16(data,end+10);
    const std::size_t dir = u32(data,end+16);
    if (u32(data,end+4) || count != u16(data,end+8) || dir > end || end-dir != u32(data,end+12))
        throw std::runtime_error("unsupported split, ZIP64 or malformed archive");
    const auto records = slice(data,dir,end-dir);
    Bytes entry, name;
    std::size_t pos = 0;
    for (std::uint32_t i=0; i<count; ++i) {
        const auto h = slice(records,pos,46);
        if (u32(h,0) != 0x02014b50) throw std::runtime_error("invalid ZIP directory");
        const auto n = slice(records,pos+46,u16(h,28));
        pos += 46 + n.size() + u16(h,30) + u16(h,32);
        if (!matches(n,expected)) continue;
        if (!entry.empty()) throw std::runtime_error("ambiguous ZIP entry " + std::string(expected));
        entry = h;
        name = n;
    }
    if (pos != records.size()) throw std::runtime_error("invalid ZIP directory length");
    if (entry.empty()) throw std::runtime_error("missing ZIP entry " + std::string(expected));

    const auto payload = data.first(dir);
    const std::size_t off = u32(entry,42);
    const auto h = slice(payload,off,30);
    const auto localName = slice(payload,off+30,u16(h,26));
    const auto method = u16(entry,10);
    const auto flags = u16(entry,8);
    if (u32(h,0) != 0x04034b50 || u16(entry,34) || (flags & ~0x080eU) ||
        u16(h,6) != flags || u16(h,8) != method ||
        !std::equal(localName.begin(), localName.end(), name.begin(), name.end()) ||
        (!(flags & 8) && (u32(h,14)!=u32(entry,16) || u32(h,18)!=u32(entry,20) || u32(h,22)!=u32(entry,24))))
        throw std::runtime_error("encrypted or inconsistent ZIP entry");
    const auto input = slice(payload,off+30+name.size()+u16(h,28),u32(entry,20));
    const auto size = u32(entry,24);
    if (!size || size > max_bytes || size > std::numeric_limits<uInt>::max() ||
        input.size() > std::numeric_limits<uInt>::max())
        throw std::runtime_error("invalid or excessive ZIP output size");
    Buffer output;
    if (method == 0 && size == input.size()) {
        output.assign(input.begin(),input.end());
    } else if (method == 8) {
        output.resize(size);
        z_stream stream{};
        stream.next_in = const_cast<Bytef*>(input.data());
        stream.avail_in = static_cast<uInt>(input.size());
        stream.next_out = output.data();
        stream.avail_out = size;
        if (inflateInit2(&stream,-MAX_WBITS) != Z_OK) throw std::runtime_error("deflate setup failed");
        const auto rc = inflate(&stream,Z_FINISH);
        inflateEnd(&stream);
        if (rc != Z_STREAM_END || stream.total_in != input.size() || stream.total_out != size)
            throw std::runtime_error("invalid ZIP deflate stream");
    } else throw std::runtime_error("unsupported ZIP compression or inconsistent size");
    if (crc32(0,output.data(),size) != u32(entry,16)) throw std::runtime_error("ZIP CRC mismatch");
    return output;
}
} // namespace lu::assets
