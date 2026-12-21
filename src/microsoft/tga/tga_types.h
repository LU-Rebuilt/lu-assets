#pragma once

#include <cstdint>
#include <span>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// TGA (Truevision TGA) image loader using stb_image.
// LU uses TGA files for UI textures and other images.
// This loader decodes TGA data into raw RGBA pixel data.

struct TgaError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct TgaImage {
    int width = 0;
    int height = 0;
    int channels = 0;               // Number of channels in the decoded data
    std::vector<uint8_t> pixel_data; // Raw pixel data (width * height * channels bytes)
};
// Structural view of a TGA file (Truevision TGA 2.0): the 18-byte header field by
// field, then each area of the file as stored. This is the round-trip path:
// tga_write rebuilds the file from these fields. tga_load above is the decode path
// (pixels out); editing pixels means re-encoding them into image_data.
struct TgaFile {
    // Header (18 bytes, little-endian)
    uint8_t id_length = 0;        // length of image_id (must match it)
    uint8_t color_map_type = 0;   // 0 = none, 1 = palette present
    uint8_t image_type = 0;       // 0 none, 1 mapped, 2 truecolor, 3 grey; +8 = RLE
    uint16_t color_map_first = 0; // first palette entry index
    uint16_t color_map_length = 0;
    uint8_t color_map_depth = 0;  // bits per palette entry
    uint16_t x_origin = 0;
    uint16_t y_origin = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t bits_per_pixel = 0;
    uint8_t descriptor = 0;       // bits 0-3 alpha depth, bit 4 right-to-left, bit 5 top-down

    std::vector<uint8_t> image_id;   // id_length bytes
    std::vector<uint8_t> color_map;  // color_map_length entries of ceil(depth/8) bytes
                                     // (only when color_map_type is 1)
    // Pixel data as stored: width*height pixels of ceil(bits_per_pixel/8) bytes, or
    // for RLE types the run/raw packets that decode to exactly width*height pixels.
    std::vector<uint8_t> image_data;

    // Bytes after the image data and before the footer (the TGA 2.0 extension and
    // developer areas, when present).
    std::vector<uint8_t> extra;

    // TGA 2.0 footer: u32 extension_offset, u32 developer_offset,
    // "TRUEVISION-XFILE.\0". The offsets are absolute file offsets (0 = none);
    // tga_write writes them as given.
    bool has_footer = false;
    uint32_t extension_offset = 0;
    uint32_t developer_offset = 0;
};
} // namespace lu::assets

