#pragma once
// effect_client.h — what legouniverse.exe 1.10.64 makes of an effect .txt.
//
// ParticleSystem::sub_010c8610 (called from ProcessLoadedEffectData 0x010db000
// with the current zone ID) splits the text into lines with strtok "\n" (so
// blank lines vanish and a '\r' stays on the end of its line), then tests each
// line with strstr against these keys, first hit wins:
//   EMITTERNAME TRANSFORM FACING ROT TRAIL TIME SE DS DIST DMIN MT CR PRIO: LOOP RSX
// The value is read from (line start + the key's length), not from where the
// key matched, with strtok " :,\t\n". effect_client_records() reproduces that.

#include "forkparticle/effect/effect_types.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lu::assets {

// The client's 0x5c-byte per-emitter record. Defaults are sub_0045ca40's.
struct EffectClientRecord {
    float transform[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};  // +0x00
    uint8_t prio = 1;             // +0x40, capped at 10
    float dist_sq = 62500.0f;     // +0x44, DIST squared (250^2)
    float dmin_sq = 0.0f;         // +0x48, DMIN squared
    float time = 0.0f;            // +0x4c
    float cr = 50.0f;             // +0x50
    int32_t facing = 0;           // +0x54
    uint8_t flags = 0x01;         // +0x58, bits below; ROT is on by default

    static constexpr uint8_t ROT = 0x01, TRAIL = 0x02, DS = 0x04, SE = 0x08,
                             MT = 0x10, LOOP = 0x20, RSX = 0x40;
    bool has(uint8_t bit) const { return (flags & bit) != 0; }
};

struct EffectClientView {
    // Records by key (lowercase, whitespace removed). Lines naming a key that
    // is already present continue to edit that record.
    std::map<std::string, EffectClientRecord> records;
    // .psb names the loader requests, in file order, as written after the
    // "EMITTERNAME: " prefix (the loader keeps the set sorted by full path).
    std::vector<std::string> psb_names;
    // A TRANSFORM line with fewer than 16 values ends the client's parse:
    // nothing after it is read.
    bool stopped_at_short_transform = false;
    // Key lines before the first EMITTERNAME line. The client writes them
    // through an iterator that points at no record; they set nothing.
    int lines_before_first_emitter = 0;
};

// Parse as the client does, for the given zone (used by "zone:prio" entries).
EffectClientView effect_client_records(const std::string& text, int32_t zone_id = -1);

// The record the client gives the .psb with this file name (no folder, with or
// without ".psb"): the matching record, or the defaults (all-zero TRANSFORM).
EffectClientRecord effect_client_record_for(const EffectClientView& view, const std::string& psb_name);

// The client's record key for an EMITTERNAME line.
std::string effect_client_key(const std::string& line);

// Apply one non-EMITTERNAME line to an emitter's typed fields as the client
// would. Returns false if the line is a TRANSFORM line with fewer than 16
// values (the client stops parsing there). Used by effect_parse().
bool effect_apply_line(EffectEmitter& em, const std::string& line);

// Index of the first client key the line contains (0 = EMITTERNAME ...
// 14 = RSX), or -1.
int effect_line_key(const std::string& line);

} // namespace lu::assets
