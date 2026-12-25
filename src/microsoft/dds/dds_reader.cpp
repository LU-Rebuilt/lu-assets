#include "microsoft/dds/dds_reader.h"
#include "common/binary_reader/binary_reader.h"
#include <string>

#include <algorithm>
#include <bit>
#include <cstring>

namespace lu::assets {

DdsFile dds_parse_header(std::span<const uint8_t> data) {
    if (data.size() < 128) { // 4 magic + 124 header
        throw DdsError("DDS: file too small for header");
    }

    BinaryReader r(data);

    // Magic "DDS "
    uint32_t magic = r.read_u32();
    if (magic != DDS_MAGIC) {
        throw DdsError("DDS: invalid magic (expected 0x20534444)");
    }

    DdsFile dds{};

    // Header (124 bytes)
    dds.header.size = r.read_u32();
    if (dds.header.size != 124) {
        throw DdsError("DDS: invalid header size " + std::to_string(dds.header.size));
    }

    dds.header.flags = r.read_u32();
    dds.header.height = r.read_u32();
    dds.header.width = r.read_u32();
    dds.header.pitch_or_linear_size = r.read_u32();
    dds.header.depth = r.read_u32();
    dds.header.mip_map_count = r.read_u32();

    // Not used by Direct3D or the client; some programs sign their files here (README.md)
    for (int i = 0; i < 11; ++i) {
        dds.header.reserved1[i] = r.read_u32();
    }

    // Pixel format (32 bytes)
    dds.header.pixel_format.size = r.read_u32();
    dds.header.pixel_format.flags = r.read_u32();
    dds.header.pixel_format.four_cc = r.read_u32();
    dds.header.pixel_format.rgb_bit_count = r.read_u32();
    dds.header.pixel_format.r_bit_mask = r.read_u32();
    dds.header.pixel_format.g_bit_mask = r.read_u32();
    dds.header.pixel_format.b_bit_mask = r.read_u32();
    dds.header.pixel_format.a_bit_mask = r.read_u32();

    // Caps
    dds.header.caps = r.read_u32();
    dds.header.caps2 = r.read_u32();
    dds.header.caps3 = r.read_u32();
    dds.header.caps4 = r.read_u32();
    dds.header.reserved2 = r.read_u32();

    // Fill convenience fields
    dds.width = dds.header.width;
    dds.height = dds.header.height;
    dds.mip_count = dds.header.mip_map_count > 0 ? dds.header.mip_map_count : 1;

    dds.is_compressed = (dds.header.pixel_format.flags & DDPF_FOURCC) != 0;
    dds.four_cc = dds.header.pixel_format.four_cc;
    dds.bits_per_pixel = dds.header.pixel_format.rgb_bit_count;

    // Data offset: right after header (and DX10 extended header if present)
    dds.data_offset = 128;
    if (dds.is_compressed && dds.four_cc == FOURCC_DX10) {
        dds.data_offset += 20; // DX10 extended header
        if (data.size() < dds.data_offset) {
            throw DdsError("DDS: file too small for the DX10 extended header");
        }
    }

    const uint32_t caps2 = dds.header.caps2;
    if (caps2 & DDSCAPS2_CUBEMAP) {
        dds.faces = static_cast<uint32_t>(std::popcount(caps2 & DDSCAPS2_CUBEMAP_ALLFACES));
    }
    if (caps2 & DDSCAPS2_VOLUME) dds.depth = std::max<uint32_t>(dds.header.depth, 1);
    dds.surface_size = dds_surface_size(dds.header);
    dds.file_data_size = data.size() - dds.data_offset;

    return dds;
}

void dds_require_complete(const DdsFile& dds) {
    if (!dds.truncated()) return;
    throw DdsError("DDS: the file is cut short: its header describes " + std::to_string(dds.surface_size) +
                   " bytes of picture data and it holds " + std::to_string(dds.file_data_size) +
                   ". The game would show random memory for the rest");
}

uint64_t dds_surface_size(const DdsHeader& h) {
    const DdsPixelFormat& pf = h.pixel_format;
    uint64_t block_bytes = 0; // per 4x4 block, for block-compressed formats
    uint64_t bits = 0;        // per pixel, for uncompressed formats
    if (pf.flags & DDPF_FOURCC) {
        switch (pf.four_cc) {
        case FOURCC_DXT1: block_bytes = 8; break;
        case 0x32545844: // "DXT2"
        case FOURCC_DXT3:
        case 0x34545844: // "DXT4"
        case FOURCC_DXT5: block_bytes = 16; break;
        default: return 0;
        }
    } else if (pf.flags & (DDPF_RGB | DDPF_LUMINANCE | DDPF_ALPHA | DDPF_BUMPDUDV)) {
        bits = pf.rgb_bit_count;
        if (bits == 0) return 0;
    } else {
        return 0;
    }

    uint32_t faces = 1;
    if (h.caps2 & DDSCAPS2_CUBEMAP) {
        faces = static_cast<uint32_t>(std::popcount(h.caps2 & DDSCAPS2_CUBEMAP_ALLFACES));
    }
    uint64_t w = h.width, ht = h.height;
    uint64_t d = (h.caps2 & DDSCAPS2_VOLUME) ? std::max<uint32_t>(h.depth, 1) : 1;
    const uint32_t mips = h.mip_map_count > 0 ? h.mip_map_count : 1;
    uint64_t total = 0;
    for (uint32_t m = 0; m < mips; ++m) {
        uint64_t level = block_bytes
            ? std::max<uint64_t>(1, (w + 3) / 4) * std::max<uint64_t>(1, (ht + 3) / 4) * block_bytes
            : (w * bits + 7) / 8 * ht;
        if (w <= 1 && ht <= 1 && d <= 1) { // every further level is this small; a broken header can claim billions
            total += level * (mips - m);
            break;
        }
        total += level * d;
        w = std::max<uint64_t>(1, w / 2);
        ht = std::max<uint64_t>(1, ht / 2);
        d = std::max<uint64_t>(1, d / 2);
        if (total > (uint64_t(1) << 40)) return 0; // nonsense header; not sizeable
    }
    if (total > (uint64_t(1) << 40)) return 0;
    return total * faces;
}

} // namespace lu::assets
