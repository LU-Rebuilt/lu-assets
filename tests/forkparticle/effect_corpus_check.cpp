// effect_corpus_check — run by hand over every distinct effect .txt:
//   effect_corpus_check <effect-corpus.tsv>
// Each TSV row is: md5, absolute path, path relative to the client root.
//
// For each file it checks that:
//   - effect_write(effect_parse(text)) gives back the same bytes;
//   - each emitter's typed fields match the client's record for its key, when
//     the key is written by that emitter block alone (the record is the result
//     of all blocks with the key, so shared keys are only counted);
// and it reports what the client's parser does to the file: emitters the
// loader requests but the parser gives no record (they run on defaults),
// records the loader loads no .psb for, short TRANSFORM lines that end the
// parse, and key lines before the first emitter.

#include "forkparticle/effect/effect_client.h"
#include "forkparticle/effect/effect_reader.h"
#include "forkparticle/effect/effect_writer.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>

using namespace lu::assets;

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool same(const EffectEmitter& e, const EffectClientRecord& r) {
    for (int i = 0; i < 16; ++i)
        if (e.transform[i] != r.transform[i]) return false;
    auto bit = [](int v) { return v > 0; };
    uint32_t p = static_cast<uint32_t>(e.prio);
    bool prio_ok = !e.prio_list.empty() || r.prio == (p > 10 ? 10 : p);
    return prio_ok && float(double(e.dist) * e.dist) == r.dist_sq &&
           float(double(e.dmin) * e.dmin) == r.dmin_sq && e.time == r.time && e.cr == r.cr &&
           e.facing == r.facing && bit(e.rot) == r.has(EffectClientRecord::ROT) &&
           bit(e.trail) == r.has(EffectClientRecord::TRAIL) && bit(e.ds) == r.has(EffectClientRecord::DS) &&
           bit(e.se) == r.has(EffectClientRecord::SE) && bit(e.mt) == r.has(EffectClientRecord::MT) &&
           bit(e.loop) == r.has(EffectClientRecord::LOOP) && bit(e.rsx) == r.has(EffectClientRecord::RSX);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: effect_corpus_check <effect-corpus.tsv>\n";
        return 2;
    }
    std::ifstream tsv(argv[1]);
    std::string row;
    int files = 0, identical = 0, failures = 0, emitters = 0, checked = 0, shared = 0;
    int unloaded_lines = 0, no_record = 0, stopped = 0, before_first = 0, zoned_prio = 0;
    std::map<std::string, int> flag_counts;
    while (std::getline(tsv, row)) {
        std::istringstream rs(row);
        std::string md5, abs, rel;
        std::getline(rs, md5, '\t');
        std::getline(rs, abs, '\t');
        std::getline(rs, rel, '\t');
        std::ifstream in(abs, std::ios::binary);
        if (!in) { std::cout << "MISSING " << rel << "\n"; ++failures; continue; }
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ++files;

        EffectFile ef = effect_parse(text);
        if (effect_write(ef) == text) ++identical;
        else { std::cout << "ROUNDTRIP " << md5 << " " << rel << "\n"; ++failures; }

        EffectClientView view = effect_client_records(text);
        if (view.stopped_at_short_transform) { ++stopped; std::cout << "SHORT-TRANSFORM " << rel << "\n"; }
        if (view.lines_before_first_emitter) {
            ++before_first;
            std::cout << "BEFORE-FIRST-EMITTER " << view.lines_before_first_emitter << " " << rel << "\n";
        }

        std::map<std::string, int> blocks;
        for (const auto& e : ef.emitters) ++blocks[e.key];
        for (const auto& e : ef.emitters) {
            ++emitters;
            if (!e.loaded) { ++unloaded_lines; std::cout << "NOT-LOADED key='" << e.key << "' " << rel << "\n"; }
            if (!e.prio_list.empty()) ++zoned_prio;
            if (e.rot > 0) ++flag_counts["ROT"];
            if (e.trail > 0) ++flag_counts["TRAIL"];
            if (e.ds > 0) ++flag_counts["DS"];
            if (e.se > 0) ++flag_counts["SE"];
            if (e.mt > 0) ++flag_counts["MT"];
            if (e.loop > 0) ++flag_counts["LOOP"];
            if (e.rsx > 0) ++flag_counts["RSX"];
            if (e.facing < 0) ++flag_counts["FACING<0"];
            if (blocks[e.key] > 1) { ++shared; continue; }
            if (view.stopped_at_short_transform) continue;
            ++checked;
            if (!same(e, view.records.at(e.key))) {
                std::cout << "MISMATCH key='" << e.key << "' " << rel << "\n";
                ++failures;
            }
        }
        for (const auto& n : view.psb_names) {
            std::string k = lower(n);
            while (!k.empty() && std::isspace(static_cast<unsigned char>(k.back()))) k.pop_back();
            if (!view.records.count(k)) { ++no_record; std::cout << "NO-RECORD '" << n << "' " << rel << "\n"; }
        }
    }
    std::cout << "files " << files << ", byte-identical " << identical << ", emitters " << emitters
              << " (" << checked << " checked against the client record, " << shared
              << " in shared keys), failures " << failures << "\n";
    std::cout << "loader names without a parser record " << no_record << ", emitter lines the loader skips "
              << unloaded_lines << ", files with a short TRANSFORM " << stopped
              << ", files with key lines before the first emitter " << before_first
              << ", emitters with zone:prio entries " << zoned_prio << "\n";
    std::cout << "flags set:";
    for (const auto& [k, v] : flag_counts) std::cout << " " << k << "=" << v;
    std::cout << "\n";
    return failures ? 1 : 0;
}
