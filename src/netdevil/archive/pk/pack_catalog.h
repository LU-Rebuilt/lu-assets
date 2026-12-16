#pragma once
// pack_catalog.h — how the LU client turns a file path into the key its packs are indexed by.
//
// legouniverse.exe (1.10.64):
//   NormalizeManifestPath (0x010fb880): normalize the path (NormalizeFilePath: lowercase,
//     backslashes), then make it start with "client\res\": if that text occurs in the path,
//     keep the path from there; otherwise prepend it.
//   PackCatalog::ComputePackCatalogKey (0x01038140): append four NUL bytes, then run an
//     MSB-first CRC-32 (polynomial 0x04C11DB7, init 0xFFFFFFFF, no final XOR) over it.
//   FileExistsInCatalog (0x0103d440) / ReadFileFromPack: look the key up in primary.pki to
//     find the pack (FindPackIndexByKey), then in that pack's own records
//     (FindFileEntryIndexByCrc).
// This is not zlib's crc32: zlib is reflected (0xEDB88320) and inverts its result.
//
// Two paths can share a key. Three pairs do in LU's manifests (for example
// forkp/effects/celebration/celebrationsentinelsword/celebrationsentinelsword4.psb and
// brickprimitives/lod2/57563.g, key a172e586). The client can only reach one file per key;
// tools that know the manifest can tell the two apart by the record's MD5 (manifest.h).

#include <cstdint>
#include <string>
#include <string_view>

namespace lu::assets {

// The path the key is computed over: lowercase, backslashes, starting with "client\res\".
// For convenience a leading "res\" is dropped first, so "res/maps/x.luz" and "maps/x.luz"
// give the same result (the client's own callers pass paths under res\).
std::string pack_catalog_path(std::string_view path);

// The pack key (record CRC) of a path: ComputePackCatalogKey(pack_catalog_path(path)).
uint32_t pack_catalog_key(std::string_view path);

// The CRC alone, over bytes already normalized (no NUL padding added).
uint32_t pack_catalog_crc(std::string_view normalized_with_padding);

} // namespace lu::assets
