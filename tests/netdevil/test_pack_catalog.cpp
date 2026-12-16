#include <gtest/gtest.h>
#include "netdevil/archive/manifest/manifest.h"
#include "netdevil/archive/pk/pack_catalog.h"
#include "netdevil/archive/vfs/vfs.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>

using namespace lu::assets;

namespace {
constexpr const char* kPsb = "forkp/effects/celebration/celebrationSentinelSword/celebrationSentinelSword4.psb";
constexpr const char* kBrick = "BrickPrimitives/LOD2/57563.g";
}

// Keys checked against the records of 1.10.64's forkpefx.pk and brickp2.pk.
TEST(PackCatalog, KnownKeys) {
    EXPECT_EQ(pack_catalog_key(kPsb), 0xa172e586u);
    EXPECT_EQ(pack_catalog_key(kBrick), 0xa172e586u);  // a real collision
    EXPECT_EQ(pack_catalog_key("forkp/effects/racing/rgf_tiki_lap_fire/rgf_tiki_lap_fire3.psb"), 0x2d5eb8ccu);
    EXPECT_EQ(pack_catalog_key("textures/ng_ninjago/ui/inventory/models/Rew_NinjagoMonastery_EntranceLeft.dds"),
              0x2d5eb8ccu);
}

TEST(PackCatalog, PathForms) {
    const std::string want = "client\\res\\forkp\\a.psb";
    EXPECT_EQ(pack_catalog_path("forkp/a.psb"), want);
    EXPECT_EQ(pack_catalog_path("res/forkp/a.psb"), want);
    EXPECT_EQ(pack_catalog_path("client/res/forkp/A.PSB"), want);
    EXPECT_EQ(pack_catalog_path("C:\\LU\\client\\res\\forkp\\a.psb"), want);
    EXPECT_EQ(Vfs::path_crc("res/forkp/a.psb"), pack_catalog_key("forkp/a.psb"));
}

TEST(PackCatalog, NotZlibCrc) {
    // The reflected zlib CRC of the same text is 0xd10e7558; packs never use it.
    EXPECT_NE(pack_catalog_key(kPsb), 0xd10e7558u);
}

namespace {
PackIndexEntry record(uint32_t crc, uint32_t size, const char* md5) {
    PackIndexEntry e{};
    e.crc = crc;
    e.uncompressed_size = size;
    std::memcpy(e.uncompressed_hash, md5, 32);
    return e;
}
}

TEST(Manifest, ParseAndResolveCollision) {
    const char* text =
        "[version]\r\n82,abc,0\r\n"
        "[files]\r\n"
        "client/res/forkp/effects/celebration/celebrationSentinelSword/celebrationSentinelSword4.psb,"
        "2436,6900757bf4b718fc923dfcb18cce4a1b,499,2ffdd52a2f1d3c5fdcc843d290cffe17,277325491ddb1cb86c97b0617365ee33\r\n"
        "client/res/BrickPrimitives/LOD2/57563.g,24692,2325857C0EA65093ABC636D4FE6869BF,10174,"
        "6a7f80cab22a12c206e129cab3d51ded,4600e11982012b55dc00316f710a4b30\r\n"
        "client/res/only.txt,3,00000000000000000000000000000001,3,00000000000000000000000000000001,x\r\n"
        "bad line\r\n";
    auto files = manifest_parse(text);
    ASSERT_EQ(files.size(), 3u);
    EXPECT_EQ(files[1].md5, "2325857c0ea65093abc636d4fe6869bf");
    EXPECT_EQ(files[1].compressed_size, 10174u);

    PackManifestIndex idx(files);
    EXPECT_EQ(idx.candidates(0xa172e586u).size(), 2u);

    bool verified = false;
    auto* m = idx.resolve(record(0xa172e586u, 24692, "2325857c0ea65093abc636d4fe6869bf"), &verified);
    ASSERT_NE(m, nullptr);
    EXPECT_TRUE(verified);
    EXPECT_EQ(m->path, "client/res/BrickPrimitives/LOD2/57563.g");

    m = idx.resolve(record(0xa172e586u, 2436, "6900757BF4B718FC923DFCB18CCE4A1B"), &verified);
    ASSERT_NE(m, nullptr);
    EXPECT_TRUE(verified);
    EXPECT_NE(m->path.find(".psb"), std::string::npos);

    // A colliding key whose bytes match neither path stays unresolved.
    EXPECT_EQ(idx.resolve(record(0xa172e586u, 1, "ffffffffffffffffffffffffffffffff")), nullptr);

    // A key only one path has resolves to it, unverified.
    m = idx.resolve(record(pack_catalog_key("only.txt"), 9, "ffffffffffffffffffffffffffffffff"), &verified);
    ASSERT_NE(m, nullptr);
    EXPECT_FALSE(verified);
}

// Packed client: set LU_PACKED_CLIENT_DIR to the folder holding res/pack (e.g. .../client).
TEST(VfsPacked, ReadsThroughCatalog) {
    const char* dir = std::getenv("LU_PACKED_CLIENT_DIR");
    if (!dir || !std::filesystem::exists(std::filesystem::path(dir) / "res" / "pack"))
        GTEST_SKIP() << "LU_PACKED_CLIENT_DIR not set";
    Vfs vfs;
    ASSERT_TRUE(vfs.init(dir));
    ASSERT_EQ(vfs.mode(), VfsMode::Packed);
    auto psb = vfs.read(std::string("res/") + kPsb);
    ASSERT_TRUE(psb.has_value());
    EXPECT_EQ(psb->size(), 2436u);  // 1.10.64's manifest size for the .psb
    EXPECT_TRUE(vfs.exists("res/maps/01_live_maps/avant_gardens/nd_avant_gardens.luz") ||
                vfs.exists("res/cdclient.fdb"));
}
