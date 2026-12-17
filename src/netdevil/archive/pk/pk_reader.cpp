#include "netdevil/archive/pk/pk_reader.h"
#include "netdevil/archive/sd0/sd0_reader.h"
#include <string>

#include <cstring>
#include <algorithm>
#include <functional>

namespace lu::assets {

namespace {

uint32_t read_u32(std::span<const uint8_t> d, size_t off) {
    uint32_t v = 0;
    std::memcpy(&v, d.data() + off, 4);
    return v;
}

uint32_t stored_size(const PackIndexEntry& e) {
    return (e.is_compressed & 0xFF) ? e.compressed_size : e.uncompressed_size;
}

// OpenPack's checks, and the records. Returns the TOC offset.
uint32_t read_records(std::span<const uint8_t> data, std::vector<PackIndexEntry>& entries, uint32_t& revision) {
    if (data.size() < 16) throw PkError("PK: file too small (" + std::to_string(data.size()) + " bytes)");
    if (std::memcmp(data.data(), PK_MAGIC, PK_HEADER_SIZE) != 0) throw PkError("PK: invalid magic header");
    const uint32_t toc = read_u32(data, data.size() - 8);
    revision = read_u32(data, data.size() - 4);
    if (toc < PK_HEADER_SIZE || toc >= data.size())
        throw PkError("PK: TOC offset " + std::to_string(toc) + " out of bounds");
    const uint32_t count = read_u32(data, toc);
    if (count < 1 || count >= data.size() || count > 49999)
        throw PkError("PK: record count " + std::to_string(count) + " (the client takes 1 to 49,999)");
    const size_t end = static_cast<size_t>(toc) + 4 + static_cast<size_t>(count) * PK_ENTRY_SIZE;
    if (end > data.size() - 8)
        throw PkError("PK: " + std::to_string(count) + " records run past the end of the file");
    entries.resize(count);
    std::memcpy(entries.data(), data.data() + toc + 4, static_cast<size_t>(count) * PK_ENTRY_SIZE);
    uint64_t used = PK_HEADER_SIZE;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& e = entries[i];
        if (static_cast<int32_t>(e.data_offset) < 0 || e.data_offset > toc)
            throw PkError("PK: record " + std::to_string(i) + " data offset " + std::to_string(e.data_offset) +
                          " outside the data area");
        const uint64_t sz = stored_size(e);
        if (e.data_offset + sz > toc)
            throw PkError("PK: record " + std::to_string(i) + " data runs past the TOC");
        used += sz + sizeof(PK_DATA_DIVIDER);
    }
    if (used > toc) throw PkError("PK: the records' data adds up to more than the space before the TOC");
    return toc;
}

} // namespace

PkFile pk_parse(std::span<const uint8_t> data) {
    PkFile pk;
    const uint32_t toc = read_records(data, pk.records, pk.revision);
    const size_t records_end = static_cast<size_t>(toc) + 4 + pk.records.size() * PK_ENTRY_SIZE;
    pk.toc_tail.assign(data.begin() + records_end, data.end() - 8);
    // What each byte of the data area holds: a record's data or divider, or a gap.
    std::vector<uint8_t> covered(toc, 0);
    std::fill(covered.begin(), covered.begin() + PK_HEADER_SIZE, 1);
    pk.stored.reserve(pk.records.size());
    pk.divider.reserve(pk.records.size());
    for (const auto& e : pk.records) {
        const uint32_t off = e.data_offset, sz = stored_size(e);
        pk.stored.emplace_back(data.begin() + off, data.begin() + off + sz);
        std::fill(covered.begin() + off, covered.begin() + off + sz, 1);
        const bool div = off + sz + sizeof(PK_DATA_DIVIDER) <= toc &&
                         std::memcmp(data.data() + off + sz, PK_DATA_DIVIDER, sizeof(PK_DATA_DIVIDER)) == 0;
        pk.divider.push_back(div ? 1 : 0);
        if (div) std::fill(covered.begin() + off + sz, covered.begin() + off + sz + sizeof(PK_DATA_DIVIDER), 1);
    }
    for (uint32_t i = 0; i < toc;) {
        if (covered[i]) { ++i; continue; }
        uint32_t j = i;
        while (j < toc && !covered[j]) ++j;
        pk.gaps.emplace_back(i, std::vector<uint8_t>(data.begin() + i, data.begin() + j));
        i = j;
    }
    if (std::all_of(pk.divider.begin(), pk.divider.end(), [](uint8_t d) { return d != 0; })) pk.divider.clear();
    return pk;
}

PkArchive::PkArchive(std::span<const uint8_t> data)
    : data_(data)
{
    uint32_t revision = 0;
    read_records(data_, entries_, revision);
}

const PackIndexEntry& PkArchive::entry(size_t index) const {
    if (index >= entries_.size()) {
        throw PkError("PK: entry index out of range");
    }
    return entries_[index];
}

std::vector<uint8_t> PkArchive::extract(size_t index) const {
    return extract(entry(index));
}

std::vector<uint8_t> PkArchive::extract(const PackIndexEntry& entry) const {
    // Compression check: only the low byte of is_compressed matters.
    // Verified from DarkflameServer Pack.cpp: isCompressed = (m_IsCompressed & 0xff) > 0
    // When compressed, data is in SD0 format (5-byte header + zlib chunks).
    bool is_compressed = (entry.is_compressed & 0xFF) > 0;

    uint32_t raw_size = is_compressed ? entry.compressed_size : entry.uncompressed_size;

    if (raw_size == 0) {
        return {};
    }

    if (entry.data_offset + raw_size > data_.size()) {
        throw PkError("PK: data region exceeds file bounds for entry at offset " +
                       std::to_string(entry.data_offset));
    }

    std::span<const uint8_t> raw_data(
        data_.data() + entry.data_offset, raw_size
    );

    if (!is_compressed) {
        // Uncompressed: read uncompressed_size bytes directly
        return std::vector<uint8_t>(raw_data.begin(), raw_data.end());
    }

    // Compressed data is in SD0 format (5-byte header "sd0\x01\xff" + zlib chunks)
    // Verified from DarkflameServer Pack.cpp: skips 5 bytes then reads [u32 size][zlib] chunks
    return sd0_decompress(raw_data);
}

const PackIndexEntry* PkArchive::find_by_crc(uint32_t crc) const {
    for (const auto& e : entries_) {
        if (e.crc == crc) {
            return &e;
        }
    }
    return nullptr;
}

void PkArchive::for_each(std::function<void(size_t, const PackIndexEntry&)> callback) const {
    for (size_t i = 0; i < entries_.size(); ++i) {
        callback(i, entries_[i]);
    }
}

} // namespace lu::assets
