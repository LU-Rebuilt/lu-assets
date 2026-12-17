#include "netdevil/archive/pki/pki_reader.h"
#include <gtest/gtest.h>
#include "netdevil/archive/pki/pki_writer.h"

using namespace lu::assets;

static std::vector<uint8_t> make_pki(uint32_t version, std::vector<std::string> packs,
                                      std::vector<std::tuple<uint32_t, uint32_t>> crc_pack_pairs) {
    std::vector<uint8_t> data;
    auto write_u32 = [&](uint32_t v) {
        data.push_back(v & 0xFF);
        data.push_back((v >> 8) & 0xFF);
        data.push_back((v >> 16) & 0xFF);
        data.push_back((v >> 24) & 0xFF);
    };

    write_u32(version);
    write_u32(static_cast<uint32_t>(packs.size()));
    for (const auto& p : packs) {
        write_u32(static_cast<uint32_t>(p.size()));
        data.insert(data.end(), p.begin(), p.end());
    }
    write_u32(static_cast<uint32_t>(crc_pack_pairs.size()));
    for (const auto& [crc, pack_idx] : crc_pack_pairs) {
        write_u32(crc);
        write_u32(0); // lower_crc
        write_u32(0); // upper_crc
        write_u32(pack_idx);
        write_u32(0); // is_compressed (bool32)
    }
    return data;
}

TEST(PKI, ParseEmpty) {
    auto data = make_pki(3, {}, {});
    auto pki = pki_parse({data.data(), data.size()});
    EXPECT_EQ(pki.version, 3u);
    EXPECT_TRUE(pki.pack_paths.empty());
    EXPECT_TRUE(pki.entries.empty());
}

TEST(PKI, ParseWithPacks) {
    auto data = make_pki(3, {"client/res/pack/primary.pk", "client/res/pack/textures.pk"}, {});
    auto pki = pki_parse({data.data(), data.size()});
    ASSERT_EQ(pki.pack_paths.size(), 2u);
    EXPECT_EQ(pki.pack_paths[0], "client/res/pack/primary.pk");
    EXPECT_EQ(pki.pack_paths[1], "client/res/pack/textures.pk");
}

TEST(PKI, CrcToPackMapping) {
    auto data = make_pki(3, {"pack0.pk", "pack1.pk"}, {{0xDEADBEEF, 0}, {0xCAFEBABE, 1}});
    auto pki = pki_parse({data.data(), data.size()});
    ASSERT_EQ(pki.crc_to_pack.size(), 2u);
    EXPECT_EQ(pki.crc_to_pack[0xDEADBEEF], 0u);
    EXPECT_EQ(pki.crc_to_pack[0xCAFEBABE], 1u);
}

TEST(PKI, PathsPreservedVerbatimWithNormalizedAccessor) {
    auto data = make_pki(3, {"client\\res\\pack\\primary.pk"}, {});
    auto pki = pki_parse({data.data(), data.size()});
    ASSERT_EQ(pki.pack_paths.size(), 1u);
    // On-disk backslashes are preserved (byte-perfect round-trips); the helper normalizes.
    EXPECT_EQ(pki.pack_paths[0], "client\\res\\pack\\primary.pk");
    EXPECT_EQ(pki.pack_path_normalized(0), "client/res/pack/primary.pk");
}

// LoadPackCatalogIndex (0x0103d630) reads only version 3.
TEST(PKI, InvalidVersionThrows) {
    auto data = make_pki(99, {}, {});
    EXPECT_THROW(pki_parse({data.data(), data.size()}), PkiError);
}

TEST(PKI, TruncatedDataThrows) {
    uint8_t data[] = {3, 0, 0, 0}; // version only, no pack count
    EXPECT_THROW(pki_parse({data, sizeof(data)}), PkiError);
    auto full = make_pki(3, {"a.pk"}, {{1, 0}});
    full.pop_back();
    EXPECT_THROW(pki_parse({full.data(), full.size()}), PkiError);
}

TEST(PKI, TrailingBytesKept) {
    auto data = make_pki(3, {"a.pk"}, {{1, 0}});
    data.push_back(0x42);
    auto pki = pki_parse({data.data(), data.size()});
    EXPECT_EQ(pki.trailing, std::vector<uint8_t>{0x42});
    EXPECT_EQ(pki_write(pki), data);
}

// ---- Round-trip (pki_write) ----

#include "netdevil/archive/pki/pki_writer.h"

TEST(PKI, RoundTripByteIdentical) {
    auto data = make_pki(3, {"client\\res\\pack\\primary.pk", "client\\res\\pack\\textures.pk"},
                         {{0xDEADBEEF, 0}, {0xCAFEBABE, 1}});
    auto pki = pki_parse({data.data(), data.size()});
    auto out = pki_write(pki);
    EXPECT_EQ(out, data);
}

TEST(PKI, IsCompressedReadsLowByteOnly) {
    // The original packer leaves the upper 3 bytes of the bool32 uninitialized; only the
    // low byte is meaningful, and the raw word must survive a round-trip.
    auto data = make_pki(3, {"p.pk"}, {{0x11111111, 0}});
    data[data.size() - 4] = 0x01; // low byte of is_compressed
    data[data.size() - 1] = 0xAB; // garbage upper byte, as shipped files have
    auto pki = pki_parse({data.data(), data.size()});
    ASSERT_EQ(pki.entries.size(), 1u);
    EXPECT_TRUE(pki.entries[0].is_compressed());
    EXPECT_EQ(pki.entries[0].is_compressed_raw, 0xAB000001u);
    EXPECT_EQ(pki_write(pki), data);
}
