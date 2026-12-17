#include "netdevil/archive/pki/pki_reader.h"

#include <string>

namespace lu::assets {

// As PackCatalog::LoadPackCatalogIndex (0x0103d630): u32 version, which must be
// 3 (the client ignores the file otherwise); s32 pack count, then each pack's
// u32 name length and name; u32 record count and 20 bytes per record. The
// client reads with fread and stops there, so a short file loads partly in the
// client; here it is an error. Bytes after the records are kept (none in any
// shipped file).
PkiFile pki_parse(std::span<const uint8_t> data) {
    PkiFile pki;
    size_t off = 0;
    auto need = [&](size_t n, const char* what) {
        if (data.size() - off < n)
            throw PkiError(std::string("PKI: file ends inside the ") + what + " at offset " + std::to_string(off));
    };
    auto read_u32 = [&](const char* what) -> uint32_t {
        need(4, what);
        const uint8_t* d = data.data() + off;
        off += 4;
        return d[0] | (d[1] << 8) | (d[2] << 16) | (static_cast<uint32_t>(d[3]) << 24);
    };

    pki.version = read_u32("version");
    if (pki.version != 3)
        throw PkiError("PKI: version " + std::to_string(pki.version) + " (the client reads only version 3)");

    const int32_t pack_count = static_cast<int32_t>(read_u32("pack count"));
    for (int32_t i = 0; i < pack_count; ++i) {
        const uint32_t len = read_u32("pack name length");
        need(len, "pack name");
        // Verbatim (backslash separators) — see PkiFile::pack_path_normalized.
        pki.pack_paths.emplace_back(reinterpret_cast<const char*>(data.data() + off), len);
        off += len;
    }

    const uint32_t count = read_u32("record count");
    need(static_cast<size_t>(count) * 20, "records");
    pki.entries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        PkiEntry e;
        e.crc = read_u32("record");
        e.lower_crc = static_cast<int32_t>(read_u32("record"));
        e.upper_crc = static_cast<int32_t>(read_u32("record"));
        e.pack_index = read_u32("record");
        e.is_compressed_raw = read_u32("record");
        if (e.pack_index < pki.pack_paths.size()) pki.crc_to_pack[e.crc] = e.pack_index;
        pki.entries.push_back(e);
    }
    pki.trailing.assign(data.begin() + off, data.end());
    return pki;
}

} // namespace lu::assets
