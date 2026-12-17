#include "netdevil/archive/pk/pk_writer.h"

#include "common/md5/md5.h"

#include <algorithm>
#include <cstring>
#include <numeric>
#include <string>

namespace lu::assets {

namespace {

void put_u32(std::vector<uint8_t>& out, uint32_t v) {
    const auto* p = reinterpret_cast<const uint8_t*>(&v);
    out.insert(out.end(), p, p + 4);
}

uint32_t stored_size(const PackIndexEntry& e) {
    return (e.is_compressed & 0xFF) ? e.compressed_size : e.uncompressed_size;
}

void check_shape(const PkFile& pk) {
    if (pk.stored.size() != pk.records.size())
        throw PkError("PK: " + std::to_string(pk.records.size()) + " records but " +
                      std::to_string(pk.stored.size()) + " stored files");
    for (size_t i = 0; i < pk.records.size(); ++i)
        if (pk.stored[i].size() != stored_size(pk.records[i]))
            throw PkError("PK: record " + std::to_string(i) + " says " +
                          std::to_string(stored_size(pk.records[i])) + " stored bytes, has " +
                          std::to_string(pk.stored[i].size()));
}

void build_links(std::vector<PackIndexEntry>& r, int begin, int end, int& out) {
    // BuildFileSearchTreeLinks: returns the node of [begin, end), or -1.
    if (begin == end) {
        out = -1;
        return;
    }
    const int middle = (begin + end) >> 1;
    int lower = -1, upper = -1;
    build_links(r, begin, middle, lower);
    build_links(r, middle + 1, end, upper);
    r[middle].lower_crc = lower;
    r[middle].upper_crc = upper;
    out = middle;
}

} // namespace

std::vector<uint8_t> pk_write(const PkFile& pk) {
    check_shape(pk);
    if (!pk.divider.empty() && pk.divider.size() != pk.records.size())
        throw PkError("PK: divider flags do not match the records");
    auto has_divider = [&](size_t i) { return pk.divider.empty() || pk.divider[i] != 0; };
    size_t toc = PK_HEADER_SIZE;
    for (size_t i = 0; i < pk.records.size(); ++i)
        toc = std::max(toc, pk.records[i].data_offset + pk.stored[i].size() + (has_divider(i) ? 5 : 0));
    for (const auto& [off, bytes] : pk.gaps) toc = std::max(toc, off + bytes.size());

    std::vector<uint8_t> out(toc, 0);
    std::vector<uint8_t> covered(toc, 0);
    auto place = [&](size_t off, const uint8_t* p, size_t n) {
        if (off < PK_HEADER_SIZE) throw PkError("PK: data at offset " + std::to_string(off) + " inside the header");
        for (size_t k = 0; k < n; ++k) {
            if (covered[off + k] && out[off + k] != p[k])
                throw PkError("PK: spans disagree at offset " + std::to_string(off + k));
            out[off + k] = p[k];
            covered[off + k] = 1;
        }
    };
    std::memcpy(out.data(), PK_MAGIC, PK_HEADER_SIZE);
    std::fill(covered.begin(), covered.begin() + PK_HEADER_SIZE, 1);
    for (size_t i = 0; i < pk.records.size(); ++i) {
        place(pk.records[i].data_offset, pk.stored[i].data(), pk.stored[i].size());
        if (has_divider(i))
            place(pk.records[i].data_offset + pk.stored[i].size(), PK_DATA_DIVIDER, sizeof(PK_DATA_DIVIDER));
    }
    for (const auto& [off, bytes] : pk.gaps) place(off, bytes.data(), bytes.size());
    if (const auto hole = std::find(covered.begin(), covered.end(), 0); hole != covered.end())
        throw PkError("PK: nothing for offset " + std::to_string(hole - covered.begin()) + " of the data area");

    put_u32(out, static_cast<uint32_t>(pk.records.size()));
    for (const auto& r : pk.records) {
        const auto* p = reinterpret_cast<const uint8_t*>(&r);
        out.insert(out.end(), p, p + sizeof(r));
    }
    out.insert(out.end(), pk.toc_tail.begin(), pk.toc_tail.end());
    put_u32(out, static_cast<uint32_t>(toc));
    put_u32(out, pk.revision);
    return out;
}

PkFile pk_compact(const PkFile& pk) {
    check_shape(pk);
    PkFile out = pk;
    out.gaps.clear();
    out.divider.clear();
    out.toc_tail.clear();
    uint32_t pos = PK_HEADER_SIZE;
    for (size_t i = 0; i < out.records.size(); ++i) {
        out.records[i].data_offset = pos;
        pos += static_cast<uint32_t>(out.stored[i].size() + sizeof(PK_DATA_DIVIDER));
    }
    out.revision = pk.revision + 1;
    return out;
}

void pk_link_tree(PkFile& pk) {
    check_shape(pk);
    std::vector<size_t> order(pk.records.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return pk.records[a].crc < pk.records[b].crc; });
    std::vector<PackIndexEntry> records;
    std::vector<std::vector<uint8_t>> stored;
    std::vector<uint8_t> divider;
    for (size_t i : order) {
        records.push_back(pk.records[i]);
        stored.push_back(std::move(pk.stored[i]));
        if (!pk.divider.empty()) divider.push_back(pk.divider[i]);
    }
    pk.divider = std::move(divider);
    int root = -1;
    build_links(records, 0, static_cast<int>(records.size()), root);
    pk.records = std::move(records);
    pk.stored = std::move(stored);
}

void pk_md5_hex(const std::vector<uint8_t>& data, char out[32]) {
    static const char* hex = "0123456789abcdef";
    const auto d = Md5::of(data);
    for (int i = 0; i < 16; ++i) {
        out[2 * i] = hex[d[i] >> 4];
        out[2 * i + 1] = hex[d[i] & 15];
    }
}

} // namespace lu::assets
