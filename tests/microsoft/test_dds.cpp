#include <gtest/gtest.h>
#include "microsoft/dds/dds_reader.h"

#include <algorithm>
#include <cstring>
#include <vector>

using namespace lu::assets;

namespace {

struct DdsBuilder {
    std::vector<uint8_t> data;
    void u32(uint32_t v) {
        data.insert(data.end(), reinterpret_cast<uint8_t*>(&v),
                    reinterpret_cast<uint8_t*>(&v) + 4);
    }
    void pad(size_t n) {
        data.insert(data.end(), n, 0);
    }
};

// Build a synthetic DDS with given dimensions and pixel format flags.
// The DDS header is always 128 bytes: 4 (magic) + 124 (header struct).
std::vector<uint8_t> build_dds(uint32_t width, uint32_t height,
                                uint32_t mip_count, uint32_t pf_flags,
                                uint32_t four_cc, uint32_t rgb_bits = 32) {
    DdsBuilder b;

    // Magic "DDS "
    b.u32(DDS_MAGIC);

    // DDS_HEADER (124 bytes)
    b.u32(124);        // size
    b.u32(0x1007);     // flags (CAPS | HEIGHT | WIDTH | PIXELFORMAT)
    b.u32(height);     // height
    b.u32(width);      // width
    b.u32(0);          // pitchOrLinearSize
    b.u32(0);          // depth
    b.u32(mip_count);  // mipMapCount

    // reserved1[11]
    b.pad(44);

    // DDS_PIXELFORMAT (32 bytes)
    b.u32(32);         // size
    b.u32(pf_flags);   // flags
    b.u32(four_cc);    // fourCC
    b.u32(rgb_bits);   // rgbBitCount
    b.u32(0x00FF0000); // rBitMask
    b.u32(0x0000FF00); // gBitMask
    b.u32(0x000000FF); // bBitMask
    b.u32(0xFF000000); // aBitMask

    // caps
    b.u32(0x1000);     // DDSCAPS_TEXTURE
    b.u32(0);          // caps2
    b.u32(0);          // caps3
    b.u32(0);          // caps4
    b.u32(0);          // reserved2

    return b.data;
}

} // anonymous namespace

TEST(DDS, ParseUncompressedRGBA) {
    auto data = build_dds(256, 128, 5, DDPF_RGB | DDPF_ALPHAPIXELS, 0, 32);
    auto dds = dds_parse_header(data);

    EXPECT_EQ(dds.width, 256u);
    EXPECT_EQ(dds.height, 128u);
    EXPECT_EQ(dds.mip_count, 5u);
    EXPECT_FALSE(dds.is_compressed);
    EXPECT_EQ(dds.bits_per_pixel, 32u);
    EXPECT_EQ(dds.data_offset, 128u);
}

TEST(DDS, ParseDXT1Compressed) {
    auto data = build_dds(512, 512, 10, DDPF_FOURCC, FOURCC_DXT1);
    auto dds = dds_parse_header(data);

    EXPECT_EQ(dds.width, 512u);
    EXPECT_EQ(dds.height, 512u);
    EXPECT_EQ(dds.mip_count, 10u);
    EXPECT_TRUE(dds.is_compressed);
    EXPECT_EQ(dds.four_cc, FOURCC_DXT1);
    EXPECT_EQ(dds.data_offset, 128u);
}

TEST(DDS, ParseDXT5Compressed) {
    auto data = build_dds(64, 64, 1, DDPF_FOURCC, FOURCC_DXT5);
    auto dds = dds_parse_header(data);

    EXPECT_TRUE(dds.is_compressed);
    EXPECT_EQ(dds.four_cc, FOURCC_DXT5);
}

TEST(DDS, ParseDX10ExtendedOffset) {
    auto data = build_dds(128, 128, 1, DDPF_FOURCC, FOURCC_DX10);
    // Append 20 bytes of DX10 extended header so the file is big enough
    data.insert(data.end(), 20, 0);

    auto dds = dds_parse_header(data);

    EXPECT_TRUE(dds.is_compressed);
    EXPECT_EQ(dds.four_cc, FOURCC_DX10);
    // DX10 extended header pushes data_offset to 128 + 20 = 148
    EXPECT_EQ(dds.data_offset, 148u);
}

TEST(DDS, MipCountZeroDefaultsToOne) {
    auto data = build_dds(32, 32, 0, DDPF_RGB, 0, 24);
    auto dds = dds_parse_header(data);

    // mip_map_count = 0 should result in mip_count = 1
    EXPECT_EQ(dds.mip_count, 1u);
}

TEST(DDS, InvalidMagicThrows) {
    DdsBuilder b;
    b.u32(0xDEADBEEF); // wrong magic
    b.pad(124);         // fill the rest of header

    EXPECT_THROW(dds_parse_header(b.data), DdsError);
}

TEST(DDS, TooSmallThrows) {
    // Less than 128 bytes
    std::vector<uint8_t> tiny(64, 0);
    EXPECT_THROW(dds_parse_header(tiny), DdsError);
}

TEST(DDS, MagicConstantValues) {
    EXPECT_EQ(DDS_MAGIC, 0x20534444u);
    EXPECT_EQ(FOURCC_DXT1, 0x31545844u);
    EXPECT_EQ(FOURCC_DXT3, 0x33545844u);
    EXPECT_EQ(FOURCC_DXT5, 0x35545844u);
}

// ---- Round-trip (dds_write) ----

#include "microsoft/dds/dds_writer.h"

TEST(DDS, RoundTripByteIdentical) {
    auto data = build_dds(256, 128, 5, DDPF_RGB | DDPF_ALPHAPIXELS, 0, 32);
    // Give it a payload beyond the 128-byte preamble
    for (int i = 0; i < 64; ++i) data.push_back(static_cast<uint8_t>(i));

    auto dds = dds_parse_header(data);
    std::span<const uint8_t> payload(data.data() + 128, data.size() - 128);
    EXPECT_EQ(dds_write(dds, payload), data);
}

TEST(DDS, RoundTripPreservesReservedWords) {
    auto data = build_dds(64, 64, 1, DDPF_FOURCC, FOURCC_DXT5);
    data[32] = 0xAB; // inside reserved1[] — must survive verbatim
    auto dds = dds_parse_header(data);
    std::span<const uint8_t> payload(data.data() + 128, data.size() - 128);
    EXPECT_EQ(dds_write(dds, payload), data);
}

// ---- Surface size and truncation ----

TEST(DDS, SurfaceSizeDxt5WithMips) {
    // 256x128 DXT5, 9 levels down to 1x1: blocks clamp at 1x1 per level.
    auto data = build_dds(256, 128, 9, DDPF_FOURCC, FOURCC_DXT5);
    auto dds = dds_parse_header(data);
    uint64_t expect = 0;
    for (uint32_t w = 256, h = 128, m = 0; m < 9; ++m, w = std::max(1u, w / 2), h = std::max(1u, h / 2))
        expect += std::max(1u, (w + 3) / 4) * std::max(1u, (h + 3) / 4) * 16ull;
    EXPECT_EQ(dds.surface_size, expect);
    EXPECT_EQ(dds.file_data_size, 0u);
    EXPECT_TRUE(dds.truncated());
}

TEST(DDS, SurfaceSizeUncompressed) {
    auto data = build_dds(4, 2, 1, DDPF_RGB, 0, 24);
    data.insert(data.end(), 4 * 2 * 3, 0x11);
    auto dds = dds_parse_header(data);
    EXPECT_EQ(dds.surface_size, 24u);
    EXPECT_EQ(dds.file_data_size, 24u);
    EXPECT_FALSE(dds.truncated());
}

TEST(DDS, SurfaceSizeCubeMapAndVolume) {
    auto cube = build_dds(8, 8, 1, DDPF_FOURCC, FOURCC_DXT1);
    uint32_t caps2 = DDSCAPS2_CUBEMAP | DDSCAPS2_CUBEMAP_ALLFACES;
    std::memcpy(cube.data() + 112, &caps2, 4);
    auto c = dds_parse_header(cube);
    EXPECT_EQ(c.faces, 6u);
    EXPECT_EQ(c.surface_size, 6u * 4 * 8);

    auto vol = build_dds(4, 4, 1, DDPF_RGB, 0, 32);
    uint32_t depth = 3, vcaps2 = DDSCAPS2_VOLUME;
    std::memcpy(vol.data() + 24, &depth, 4);
    std::memcpy(vol.data() + 112, &vcaps2, 4);
    auto v = dds_parse_header(vol);
    EXPECT_EQ(v.depth, 3u);
    EXPECT_EQ(v.surface_size, 4u * 4 * 4 * 3);
}

TEST(DDS, UnknownFourCcIsNotSized) {
    auto data = build_dds(64, 64, 1, DDPF_FOURCC, 0x31495441); // "ATI1"
    auto dds = dds_parse_header(data);
    EXPECT_EQ(dds.surface_size, 0u);
    EXPECT_FALSE(dds.truncated());
}

TEST(DDS, Dx10HeaderMissingThrows) {
    auto data = build_dds(128, 128, 1, DDPF_FOURCC, FOURCC_DX10);
    data.insert(data.end(), 10, 0); // only half of the 20-byte DX10 header
    EXPECT_THROW(dds_parse_header(data), DdsError);
}

// dds_write builds the 128-byte preamble from the struct: header edits are written.
TEST(DDS, HeaderEditsReachTheOutput) {
    auto data = build_dds(64, 64, 1, DDPF_FOURCC, FOURCC_DXT1);
    data.insert(data.end(), 16 * 16 * 8, 0x5a);
    auto dds = dds_parse_header(data);
    dds.header.width = 32;
    dds.header.mip_map_count = 2;
    dds.header.reserved1[9] = 0x5454564e;
    std::span<const uint8_t> payload(data.data() + 128, data.size() - 128);
    auto out = dds_write(dds, payload);
    ASSERT_EQ(out.size(), data.size());
    auto again = dds_parse_header(out);
    EXPECT_EQ(again.width, 32u);
    EXPECT_EQ(again.mip_count, 2u);
    EXPECT_EQ(again.header.reserved1[9], 0x5454564eu);
    EXPECT_TRUE(std::equal(out.begin() + 128, out.end(), data.begin() + 128));
}
