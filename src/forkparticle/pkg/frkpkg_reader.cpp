#include "forkparticle/pkg/frkpkg_reader.h"

#include "common/binary_reader/binary_reader.h"

#include <algorithm>

namespace lu::assets {

std::string FrkPkgEntry::name() const {
    return {name_raw.begin(), std::find(name_raw.begin(), name_raw.end(), uint8_t{0})};
}

void FrkPkgEntry::set_name(const std::string& s) {
    if (s.size() >= name_raw.size()) throw FrkPkgError("PKG: file name longer than 31 bytes");
    name_raw.fill(0);
    std::copy(s.begin(), s.end(), name_raw.begin());
}

std::vector<uint8_t> FrkPkgEntry::file() const {
    size_t end = data.size();
    if (type == FrkPkgType::Model) {
        while (end > 0 && data[end - 1] == 0) --end;
    } else if (type == FrkPkgType::Texture) {
        static constexpr char footer[] = "TRUEVISION-XFILE.";  // its NUL is part of it
        const auto from = data.end() - static_cast<std::ptrdiff_t>(std::min<size_t>(data.size(), sizeof(footer) + 31));
        const auto at = std::search(from, data.end(), footer, footer + sizeof(footer));
        if (at != data.end()) end = static_cast<size_t>(at - data.begin()) + sizeof(footer);
    }
    return {data.begin(), data.begin() + static_cast<std::ptrdiff_t>(end)};
}

FrkPkgFile frkpkg_parse(std::span<const uint8_t> data) {
    FrkPkgFile f;
    BinaryReader r(data);
    while (!r.eof()) {
        const std::string where = "PKG: entry " + std::to_string(f.entries.size());
        if (r.remaining() < 0x40) throw FrkPkgError(where + " is cut off");
        const size_t start = r.pos();
        FrkPkgEntry e;
        for (auto& b : e.name_raw) b = r.read_u8();
        const uint32_t size = r.read_u32();
        const uint32_t header = r.read_u32();
        e.type = static_cast<FrkPkgType>(r.read_u32());
        bool zero = true;
        for (int i = 0; i < 5; ++i) zero &= r.read_u32() == 0;
        if (header != 0x40 || !zero) throw FrkPkgError(where + " has an unknown header");
        if (size < header || size > data.size() - start) throw FrkPkgError(where + " has a bad size");
        e.data.assign(data.begin() + static_cast<std::ptrdiff_t>(start + header),
                      data.begin() + static_cast<std::ptrdiff_t>(start + size));
        r.seek(start + size);
        f.entries.push_back(std::move(e));
    }
    if (f.entries.empty()) throw FrkPkgError("PKG: empty file");
    return f;
}

} // namespace lu::assets
