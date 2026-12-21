#include "microsoft/tga/tga_writer.h"
#include "microsoft/tga/tga_reader.h"
#include "common/binary_writer/binary_writer.h"

#include <string>

namespace lu::assets {

std::vector<uint8_t> tga_write(const TgaFile& tga) {
    if (tga.image_id.size() != tga.id_length) {
        throw TgaError("TGA write: id_length is " + std::to_string(tga.id_length) +
                       " but image_id holds " + std::to_string(tga.image_id.size()) + " bytes");
    }
    if (tga.color_map_type > 1) throw TgaError("TGA write: color_map_type must be 0 or 1");
    const size_t cm = tga.color_map_type == 1
        ? static_cast<size_t>(tga.color_map_length) * ((tga.color_map_depth + 7) / 8) : 0;
    if (tga.color_map.size() != cm) {
        throw TgaError("TGA write: color_map holds " + std::to_string(tga.color_map.size()) +
                       " bytes, the header fields need " + std::to_string(cm));
    }
    // The stored pixel data must be exactly what the header describes.
    if (tga_image_data_size(tga, tga.image_data, 0) != tga.image_data.size()) {
        throw TgaError("TGA write: image_data is longer than width*height pixels");
    }

    BinaryWriter w;
    w.write_u8(tga.id_length);
    w.write_u8(tga.color_map_type);
    w.write_u8(tga.image_type);
    w.write_u16(tga.color_map_first);
    w.write_u16(tga.color_map_length);
    w.write_u8(tga.color_map_depth);
    w.write_u16(tga.x_origin);
    w.write_u16(tga.y_origin);
    w.write_u16(tga.width);
    w.write_u16(tga.height);
    w.write_u8(tga.bits_per_pixel);
    w.write_u8(tga.descriptor);

    w.write_bytes(tga.image_id.data(), tga.image_id.size());
    w.write_bytes(tga.color_map.data(), tga.color_map.size());
    w.write_bytes(tga.image_data.data(), tga.image_data.size());
    w.write_bytes(tga.extra.data(), tga.extra.size());
    if (tga.has_footer) {
        w.write_u32(tga.extension_offset);
        w.write_u32(tga.developer_offset);
        static const char sig[18] = "TRUEVISION-XFILE.";
        w.write_bytes(reinterpret_cast<const uint8_t*>(sig), 18);
    }
    return std::move(w.data());
}

} // namespace lu::assets
