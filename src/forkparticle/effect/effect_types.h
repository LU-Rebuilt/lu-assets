#pragma once
// effect_types.h — ForkParticle effect description (.txt) data structures.
//
// An effect is a folder of .psb emitters plus a .txt description that places
// and configures each one. How legouniverse.exe 1.10.64 reads the .txt is in
// README.md and effect_client.h. In short:
//   ResourceCache::LoadEffectAssets 0x010509c0 — which .psb files are loaded
//     (lines starting "EMITTERNAME: ", case-insensitive);
//   ParticleSystem::sub_010c8610 — the per-emitter records (0x5c bytes,
//     defaults from sub_0045ca40), matched by name in ProcessLoadedEffectData
//     0x010db000.
//
// EffectFile keeps every line verbatim for a byte-exact round trip. The typed
// fields of each EffectEmitter hold what the client's parser takes from that
// emitter's own lines, on top of the client defaults. Where several emitter
// blocks share a key, the client merges them into one record:
// effect_client_records() gives that merged result.

#include <cstdint>
#include <string>
#include <vector>

namespace lu::assets {

// One comma-separated PRIO entry: either "N" or "zoneID:N".
struct EffectPrioEntry {
    bool has_zone = false;
    int32_t zone = 0;
    int32_t value = 0;   // atoi of the text; the client caps it (unsigned) at 10
    bool operator==(const EffectPrioEntry&) const = default;
};

struct EffectEmitter {
    // The .psb name as written after "EMITTERNAME:" (spaces trimmed). The
    // loader resolves <effect folder>/<name>.psb, but only for a line that
    // starts with "EMITTERNAME: " (see `loaded`).
    std::string name;
    // The client's record key: the text after the first 12 characters of the
    // line, with every whitespace character removed and lowercased. The
    // client matches it against each loaded .psb's lowercased file name.
    std::string key;
    // Whether LoadEffectAssets loads a .psb for this line: the line starts
    // with "EMITTERNAME: " (case-insensitive).
    bool loaded = true;

    // 4x4 matrix, row-major with row vectors (D3D style): elements 12-14 are
    // the translation, element 15 is w (1). A parsed emitter without a
    // TRANSFORM line gets the client default, all zeros; a new emitter built
    // in code starts as identity.
    float transform[16] = {
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };

    // FACING (atol). Only the sign is used: >= 0 takes the facing mode from
    // the .psb's emitter-info flags, < 0 leaves the instance's mode alone.
    int32_t facing = 0;

    // TIME (atof): with TRAIL, how long a particle must live to be detached
    // from the emitter into world space (at birth). Not a start delay.
    float time = 0.0f;

    // DIST / DMIN (atof), as written. The client stores them squared.
    float dist = 250.0f;        // fade out beyond this distance from the camera
    float dmin = 0.0f;          // fade out nearer than this (0 = off)

    // PRIO: the value used when no "zone:prio" entry matches the current zone
    // (default 1), and the entries in file order.
    int32_t prio = 1;
    std::vector<EffectPrioEntry> prio_list;

    // Flag tags, as atoi of their value; the client tests value > 0.
    int rot = 1;                // apply the TRANSFORM rotation (default on)
    int trail = 0;              // particles detach into world space at TIME
    int ds = 0;                 // stored (instance +0x28 bit1); no reader found
    int se = 0;                 // > 0: the emitter is not created
    int mt = 0;                 // snap the emitter to the terrain; flatten rotation
    int loop = 0;               // restart the emitter when its timeline ends
    int rsx = 0;                // each particle mirrored in X with 50% chance

    // CR (atof, default 50): stored (instance +0x18); no reader found.
    float cr = 50.0f;
    bool has_cr = false;        // whether a CR line was present

    // Verbatim source lines for this emitter, from its EMITTERNAME line up to (but not
    // including) the next line containing "EMITTERNAME" anywhere (the client starts a
    // new record at any such line), each WITHOUT its line terminator. The real
    // client corpus has no dedicated writer tool (confirmed via Ghidra: legouniverse.exe
    // only ever reads this format) — field order, conditional presence, integer-vs-float
    // formatting, and even authoring typos (e.g. "lEMITTERNAME", "DSl") vary per file with
    // no discoverable rule, so by default effect_write() re-emits these raw lines unchanged
    // rather than reformatting from the typed fields above.
    //
    // If a consumer (e.g. psb-editor's property panel) edits one of the typed fields after
    // parsing, effect_write() detects the divergence from parse_snapshot (below) and
    // regenerates that emitter's text from the current field values instead — trading
    // exact source formatting for the edit actually taking effect. Freshly-constructed
    // emitters (raw_lines empty, e.g. psb-editor's "Add Emitter") are always generated
    // this way. See effect_writer.cpp.
    std::vector<std::string> raw_lines;

    // Snapshot of every typed field taken at parse time (or default-constructed for a new
    // emitter with no raw_lines) — effect_write()'s only use for this is an equality check
    // against the live fields to decide raw-replay vs. regenerate. Never touch by hand.
    struct Snapshot {
        float transform[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        int facing = 0, prio = 1, rot = 1, trail = 0, ds = 0, se = 0, mt = 0, loop = 0, rsx = 0;
        float time = 0.0f, dist = 250.0f, dmin = 0.0f, cr = 50.0f;
        bool has_cr = false;
        std::vector<EffectPrioEntry> prio_list;
    } parse_snapshot;

    bool matches_snapshot() const {
        for (int i = 0; i < 16; ++i) if (transform[i] != parse_snapshot.transform[i]) return false;
        return facing == parse_snapshot.facing && prio == parse_snapshot.prio &&
               rot == parse_snapshot.rot && trail == parse_snapshot.trail &&
               ds == parse_snapshot.ds && se == parse_snapshot.se && mt == parse_snapshot.mt &&
               loop == parse_snapshot.loop && rsx == parse_snapshot.rsx &&
               time == parse_snapshot.time && dist == parse_snapshot.dist &&
               dmin == parse_snapshot.dmin && cr == parse_snapshot.cr &&
               has_cr == parse_snapshot.has_cr && prio_list == parse_snapshot.prio_list;
    }
};

struct EffectFile {
    std::vector<EffectEmitter> emitters;

    // Exact original line terminator ("\r\n" or "\n"), detected from the source text, so
    // effect_write() can reproduce it. Real files are inconsistent client-tree-wide but
    // internally consistent per-file.
    std::string line_ending = "\n";

    // Raw lines appearing before the first EMITTERNAME line (e.g. a stray leading blank
    // line — present in a large minority of real files). Empty in the common case.
    std::vector<std::string> prefix_lines;

    // Whether the file's last line is followed by a final line terminator.
    bool trailing_newline = true;
};

} // namespace lu::assets
