// KFM corpus check.
//
// Usage: kfm_corpus_check <corpus.tsv>...
//
// Each TSV line is: md5, absolute path, client-relative path (no header row). For
// every file, kfm_parse reads it (or rejects it with a KfmError, listed) and
// kfm_write must reproduce it byte for byte. Exits 1 on any failure.
#include "gamebryo/kfm/kfm_reader.h"
#include "gamebryo/kfm/kfm_writer.h"

#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace lu::assets;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: kfm_corpus_check <corpus.tsv>...\n";
        return 2;
    }
    size_t files = 0, ok = 0, failures = 0, sequences = 0, transitions = 0, groups = 0;
    std::map<uint32_t, size_t> transition_types;
    std::map<std::string, std::string> rejected;
    for (int a = 1; a < argc; ++a) {
        std::ifstream tsv(argv[a]);
        std::string line;
        while (std::getline(tsv, line)) {
            std::vector<std::string> f;
            std::stringstream ss(line);
            for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
            if (f.size() < 3) continue;
            std::ifstream in(f[1], std::ios::binary);
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
            files++;
            KfmFile kfm;
            try {
                kfm = kfm_parse(data);
            } catch (const std::exception& e) {
                rejected[f[0]] = std::string(e.what()) + "  [" + f[2] + "]";
                continue;
            }
            try {
                if (kfm_write(kfm) != data) {
                    failures++;
                    std::cout << "FAIL " << f[0] << ": kfm_write does not reproduce the file\n";
                    continue;
                }
            } catch (const std::exception& e) {
                failures++;
                std::cout << "FAIL " << f[0] << ": kfm_write: " << e.what() << "\n";
                continue;
            }
            ok++;
            sequences += kfm.sequences.size();
            groups += kfm.sequence_groups.size();
            for (const auto& s : kfm.sequences) {
                transitions += s.transitions.size();
                for (const auto& t : s.transitions) transition_types[t.stored_type]++;
            }
            transition_types[1000 + kfm.default_sync_transition_type]++;
            transition_types[2000 + kfm.default_non_sync_transition_type]++;
        }
    }
    std::cout << files << " files, " << ok << " round-trip, " << failures << " failures; " << sequences
              << " sequences, " << transitions << " transitions, " << groups << " sequence groups\n";
    for (const auto& [t, n] : transition_types) {
        if (t >= 2000) std::cout << "default non-sync type " << t - 2000 << ": " << n << "\n";
        else if (t >= 1000) std::cout << "default sync type " << t - 1000 << ": " << n << "\n";
        else std::cout << "transition type " << t << ": " << n << "\n";
    }
    std::cout << "rejected: " << rejected.size() << "\n";
    for (const auto& [md5, why] : rejected) std::cout << "  " << md5 << ": " << why << "\n";
    return failures ? 1 : 0;
}
