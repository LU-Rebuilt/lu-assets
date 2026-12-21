#include "microsoft/tga/tga_reader.h"

#include <stb_image.h>

#include <cstring>
#include <string>

namespace lu::assets {

TgaImage tga_load(std::span<const uint8_t> data) {
    if (data.empty()) {
        throw TgaError("TGA: empty data");
    }

    TgaImage image;

    // Request 4 channels (RGBA) for consistent output
    int desired_channels = 4;

    stbi_uc* pixels = stbi_load_from_memory(
        data.data(),
        static_cast<int>(data.size()),
        &image.width,
        &image.height,
        &image.channels,
        desired_channels
    );

    if (!pixels) {
        throw TgaError("TGA: stb_image decode failed: " + std::string(stbi_failure_reason()));
    }

    // channels reports the original channel count; actual data has desired_channels
    image.channels = desired_channels;
    size_t pixel_count = static_cast<size_t>(image.width) * image.height * desired_channels;
    image.pixel_data.assign(pixels, pixels + pixel_count);

    stbi_image_free(pixels);

    return image;
}

namespace {

constexpr char kFooterSig[] = "TRUEVISION-XFILE.";  // + '\0', 18 bytes
constexpr size_t kFooterSize = 26;

} // namespace

// Bytes of stored pixel data starting at data[pos] for a TGA with these header
// fields; throws TgaError when the data ends first.
size_t tga_image_data_size(const TgaFile& h, std::span<const uint8_t> data, size_t pos) {
    const size_t n = static_cast<size_t>(h.width) * h.height;
    const size_t px = (h.bits_per_pixel + 7) / 8;
    const uint8_t type = h.image_type;
    if (type == 0) return 0;
    if (type != 1 && type != 2 && type != 3 && type != 9 && type != 10 && type != 11) {
        throw TgaError("TGA: unknown image type " + std::to_string(type));
    }
    if (px == 0 && n != 0) throw TgaError("TGA: bits_per_pixel is 0");
    if (type < 8) {
        if (pos + n * px > data.size()) {
            throw TgaError("TGA: file ends " + std::to_string(pos + n * px - data.size()) +
                           " bytes before the end of the pixel data");
        }
        return n * px;
    }
    size_t o = pos, got = 0;
    while (got < n) {
        if (o >= data.size()) {
            throw TgaError("TGA: RLE data ends after " + std::to_string(got) + " of " +
                           std::to_string(n) + " pixels");
        }
        uint8_t c = data[o++];
        size_t count = (c & 0x7F) + 1;
        size_t bytes = (c & 0x80) ? px : count * px;
        if (o + bytes > data.size()) {
            throw TgaError("TGA: RLE packet runs past the end of the file");
        }
        o += bytes;
        got += count;
    }
    if (got != n) {
        throw TgaError("TGA: RLE packets decode to " + std::to_string(got) +
                       " pixels, the header says " + std::to_string(n));
    }
    return o - pos;
}

TgaFile tga_parse(std::span<const uint8_t> data) {
    if (data.size() < 18) {
        throw TgaError("TGA: file too small for 18-byte header");
    }

    auto u16 = [&](size_t off) -> uint16_t {
        return static_cast<uint16_t>(data[off] | (data[off + 1] << 8));
    };
    auto u32 = [&](size_t off) -> uint32_t {
        return static_cast<uint32_t>(data[off] | (data[off + 1] << 8) |
                                     (data[off + 2] << 16) |
                                     (static_cast<uint32_t>(data[off + 3]) << 24));
    };

    TgaFile tga;
    tga.id_length = data[0];
    tga.color_map_type = data[1];
    tga.image_type = data[2];
    tga.color_map_first = u16(3);
    tga.color_map_length = u16(5);
    tga.color_map_depth = data[7];
    tga.x_origin = u16(8);
    tga.y_origin = u16(10);
    tga.width = u16(12);
    tga.height = u16(14);
    tga.bits_per_pixel = data[16];
    tga.descriptor = data[17];

    size_t pos = 18;
    if (pos + tga.id_length > data.size()) throw TgaError("TGA: file ends inside the image ID");
    tga.image_id.assign(data.begin() + pos, data.begin() + pos + tga.id_length);
    pos += tga.id_length;

    if (tga.color_map_type > 1) {
        throw TgaError("TGA: unknown color map type " + std::to_string(tga.color_map_type));
    }
    if (tga.color_map_type == 1) {
        size_t cm = static_cast<size_t>(tga.color_map_length) * ((tga.color_map_depth + 7) / 8);
        if (pos + cm > data.size()) throw TgaError("TGA: file ends inside the color map");
        tga.color_map.assign(data.begin() + pos, data.begin() + pos + cm);
        pos += cm;
    }

    size_t img = tga_image_data_size(tga, data, pos);
    tga.image_data.assign(data.begin() + pos, data.begin() + pos + img);
    pos += img;

    size_t end = data.size();
    if (end - pos >= kFooterSize &&
        std::memcmp(data.data() + end - 18, kFooterSig, 18) == 0) {
        tga.has_footer = true;
        tga.extension_offset = u32(end - kFooterSize);
        tga.developer_offset = u32(end - kFooterSize + 4);
        end -= kFooterSize;
    }
    tga.extra.assign(data.begin() + pos, data.begin() + end);
    return tga;
}

} // namespace lu::assets
