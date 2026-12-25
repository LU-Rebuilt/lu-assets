#include "netdevil/archive/sd0/sd0_reader.h"

#include <zlib.h>
#include <algorithm>
#include <cstring>
#include <string>

namespace lu::assets {

bool sd0_is_compressed(std::span<const uint8_t> data) {
    if (data.size() < SD0_HEADER_SIZE) return false;
    return std::memcmp(data.data(), SD0_MAGIC, SD0_HEADER_SIZE) == 0;
}

// As the client's Sd0Decompress (0x0101c750, the pack-file reader) and
// SaveDownloadedFile (0x010424fd, downloaded files): after the header, chunks
// of [u32 size][zlib stream] until the data ends. A chunk of size 0 is
// skipped. Each chunk inflates into a 0x40000-byte buffer, so a chunk that
// inflates to more fails, as a chunk that runs past the end does. Anything
// after the last chunk is part of a chunk, so there are no trailing bytes.
std::vector<uint8_t> sd0_decompress(std::span<const uint8_t> data) {
    if (data.size() < SD0_HEADER_SIZE) {
        throw Sd0Error("SD0: data too small for header");
    }
    if (!sd0_is_compressed(data)) {
        throw Sd0Error("SD0: invalid magic header");
    }

    std::vector<uint8_t> output;
    output.reserve(data.size() * 2);

    size_t pos = SD0_HEADER_SIZE;
    while (pos < data.size()) {
        if (data.size() - pos < 4) {
            throw Sd0Error("SD0: truncated chunk size at offset " + std::to_string(pos));
        }
        uint32_t chunk_size = 0;
        std::memcpy(&chunk_size, data.data() + pos, 4);
        pos += 4;
        if (chunk_size == 0) continue;  // skipped, as the client does
        if (chunk_size > data.size() - pos) {
            throw Sd0Error("SD0: chunk size " + std::to_string(chunk_size) +
                           " exceeds remaining data at offset " + std::to_string(pos));
        }

        uLongf dest_len = SD0_CHUNK_SIZE;
        const size_t output_offset = output.size();
        output.resize(output_offset + dest_len);
        const int ret = uncompress(output.data() + output_offset, &dest_len, data.data() + pos, chunk_size);
        if (ret == Z_BUF_ERROR) {
            throw Sd0Error("SD0: chunk at offset " + std::to_string(pos) + " inflates to more than " +
                           std::to_string(SD0_CHUNK_SIZE) + " bytes (the client's chunk buffer)");
        }
        if (ret != Z_OK) {
            throw Sd0Error("SD0: zlib decompression failed (error " + std::to_string(ret) +
                           ") at offset " + std::to_string(pos));
        }
        output.resize(output_offset + dest_len);
        pos += chunk_size;
    }
    return output;
}

size_t sd0_stream_size(std::span<const uint8_t> data) {
    static constexpr uint8_t separator[] = {0xff, 0x00, 0x00, 0xdd, 0x00};
    if (!sd0_is_compressed(data)) return data.size();
    size_t pos = SD0_HEADER_SIZE;
    while (data.size() - pos >= 4) {
        uint32_t chunk = 0;
        std::memcpy(&chunk, data.data() + pos, 4);
        if (chunk > data.size() - pos - 4) break;
        pos += 4 + static_cast<size_t>(chunk);
    }
    const size_t n = std::min(data.size() - pos, sizeof separator);
    return n > 0 && std::memcmp(data.data() + pos, separator, n) == 0 ? pos : data.size();
}

std::vector<uint8_t> sd0_unwrap(std::vector<uint8_t> data) {
    if (!sd0_is_compressed(data)) return data;
    return sd0_decompress(std::span<const uint8_t>(data).first(sd0_stream_size(data)));
}

} // namespace lu::assets
