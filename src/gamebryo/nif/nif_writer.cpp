#include "gamebryo/nif/nif_writer.h"
#include "common/binary_writer/binary_writer.h"
#include "gamebryo/nif/nif_object.h"

#include <algorithm>

namespace lu::assets {

void nif_set_object(NifFile& nif, size_t i, NifObject object) {
    if (i >= nif.block_data.size() || i >= nif.objects.size()) {
        throw NifError("NIF: no block " + std::to_string(i));
    }
    if (object.type != nif.block_type(i)) {
        throw NifError("NIF: block " + std::to_string(i) + " is a " + nif.block_type(i) + ", not a " + object.type);
    }
    nif.block_data[i] = nif_encode_object(object, nif.version);
    nif.objects[i] = std::move(object);
}

void nif_set_block(NifFile& nif, size_t i, std::vector<uint8_t> bytes) {
    if (i >= nif.block_data.size() || i >= nif.objects.size()) {
        throw NifError("NIF: no block " + std::to_string(i));
    }
    nif.objects[i] = nif_decode_object(nif.block_type(i), bytes, nif.version);
    nif.block_data[i] = std::move(bytes);
}

std::vector<uint8_t> nif_write(const NifFile& nif) {
    if (nif.header_line.empty() || nif.header_line.back() != '\n') {
        throw NifError("NIF write: header_line must be the original text line ending in \\n");
    }
    if (nif.version < 0x14020007) {
        throw NifError("NIF write: only versions with a block-size table (>= 20.2.0.7) are supported");
    }
    if (nif.block_data.size() != nif.block_type_indices.size()) {
        throw NifError("NIF write: block_data/block_type_indices size mismatch");
    }

    if (nif.user_version != 0) {
        throw NifError("NIF write: user version must be 0 (LU's client reads no user "
                       "version 2 or export info)");
    }
    if (nif.endian != 1) throw NifError("NIF write: the endian flag must be 1 (little-endian)");
    if (nif.block_types.size() > 0x7fff) throw NifError("NIF write: too many block types");
    for (size_t i = 0; i < nif.block_type_indices.size(); ++i) {
        if (static_cast<size_t>(nif.block_type_indices[i] & 0x7fff) >= nif.block_types.size()) {
            throw NifError("NIF write: block " + std::to_string(i) + " has no type in block_types");
        }
    }
    for (int32_t root : nif.roots) {
        if (root < 0 || static_cast<size_t>(root) >= nif.block_data.size()) {
            throw NifError("NIF write: root " + std::to_string(root) + " is not a block of this file");
        }
    }
    if (!nif.objects.empty()) {
        if (nif.objects.size() != nif.block_data.size()) {
            throw NifError("NIF write: objects/block_data size mismatch");
        }
        for (size_t i = 0; i < nif.objects.size(); ++i) {
            if (nif.objects[i].type != nif.block_type(i) ||
                nif_encode_object(nif.objects[i], nif.version) != nif.block_data[i]) {
                throw NifError("NIF write: block " + std::to_string(i) + " (" + nif.block_type(i) +
                               ") differs between objects and block_data; change it with "
                               "nif_set_object or nif_set_block");
            }
        }
    }

    BinaryWriter w;

    // Text header line, preserved verbatim (exporter spelling/formatting varies).
    w.write_bytes(reinterpret_cast<const uint8_t*>(nif.header_line.data()),
                  nif.header_line.size());

    // Binary header — field order mirrors nif_parse.
    w.write_u32(nif.version);
    w.write_u8(nif.endian);
    w.write_u32(nif.user_version);
    w.write_u32(static_cast<uint32_t>(nif.block_data.size()));

    // Block type table
    w.write_u16(static_cast<uint16_t>(nif.block_types.size()));
    for (const std::string& name : nif.block_types) {
        w.write_string32(name);
    }
    for (uint16_t idx : nif.block_type_indices) {
        w.write_u16(idx);
    }

    // Block sizes — recomputed from the raw block bytes so edits stay consistent.
    for (const auto& block : nif.block_data) {
        w.write_u32(static_cast<uint32_t>(block.size()));
    }

    // String table
    w.write_u32(static_cast<uint32_t>(nif.string_table.size()));
    size_t longest = nif.string_table_max_len;
    for (const std::string& str : nif.string_table) longest = std::max(longest, str.size());
    w.write_u32(static_cast<uint32_t>(longest));
    for (const std::string& s : nif.string_table) {
        w.write_string32(s);
    }

    // Groups
    w.write_u32(static_cast<uint32_t>(nif.groups.size()));
    for (uint32_t g : nif.groups) {
        w.write_u32(g);
    }

    // Blocks
    for (const auto& block : nif.block_data) {
        w.write_bytes(block.data(), block.size());
    }

    // Footer
    w.write_u32(static_cast<uint32_t>(nif.roots.size()));
    for (int32_t root : nif.roots) {
        w.write_s32(root);
    }

    return std::move(w.data());
}

} // namespace lu::assets
