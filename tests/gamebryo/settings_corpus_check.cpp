// .settings corpus check.
//
// Usage: settings_corpus_check <corpus.tsv>...
//
// Each TSV line is: md5, absolute path[, anything else] (no header row). Every file
// must parse and write back byte for byte; with its stale tail cleared it must also
// parse again to the same fields. Prints the figures quoted in
// src/gamebryo/settings/README.md. Exits 1 on any failure.
#include "gamebryo/settings/settings_reader.h"
#include "gamebryo/settings/settings_writer.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace lu::assets;

namespace {

void count_nodes(const SettingsNode& n, std::map<int32_t, size_t>& types, std::set<uint32_t>& ids) {
    for (const SettingsNode& c : n.children) {
        types[c.type]++;
        if (c.type == 3) ids.insert(c.id);
        count_nodes(c, types, ids);
    }
}

std::string physics_key(const SettingsPhysics& p) {
    char buf[256];
    std::snprintf(buf, sizeof buf,
                  "debug=%u scale=%g step=%g gravity=(%g,%g,%g) friction=%g bounce=%g "
                  "force=%g seqs=%zu exponent=%g",
                  p.debug_enabled, p.debug_scale, p.timestep, p.gravity_x, p.gravity_y,
                  p.gravity_z, p.ground_friction, p.ground_bounce, p.force_power,
                  p.physical_sequence_ids.size(), p.force_exponent);
    return buf;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: settings_corpus_check <corpus.tsv>...\n";
        return 2;
    }
    size_t files = 0, ok = 0, failures = 0;
    std::map<std::string, size_t> versions, physics_values;
    std::map<int32_t, size_t> up_axis, node_types;
    size_t bg_name = 0, subfolder = 0, bg_height_nonzero = 0;
    size_t idle_none = 0, idle_in_file = 0, idle_other = 0;
    size_t bindings = 0, bindings_set = 0, bindings_match_tree = 0;
    size_t group_tables = 0, group_bindings = 0;
    size_t with_physics = 0, physics_seqs = 0, stale = 0, stale_only = 0;
    double bg_min = 0, bg_max = 0;
    for (int a = 1; a < argc; ++a) {
        std::ifstream tsv(argv[a]);
        std::string line;
        while (std::getline(tsv, line)) {
            std::vector<std::string> f;
            std::stringstream ss(line);
            for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
            if (f.size() < 2) continue;
            std::ifstream in(f[1], std::ios::binary);
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
            files++;
            SettingsFile s;
            try {
                s = settings_parse(data);
                if (settings_write(s) != data) {
                    std::cout << "DIFF  " << f[1] << "\n";
                    failures++;
                    continue;
                }
                SettingsFile clean = s;
                clean.stale_tail.clear();
                SettingsFile again = settings_parse(settings_write(clean));
                if (settings_write(again) != settings_write(clean)) {
                    std::cout << "DIFF  " << f[1] << ": not stable without its stale tail\n";
                    failures++;
                    continue;
                }
            } catch (const std::exception& e) {
                std::cout << "PARSE " << f[1] << ": " << e.what() << "\n";
                failures++;
                continue;
            }
            ok++;
            versions[s.version]++;
            up_axis[s.up_axis]++;
            if (!s.background_filename.empty()) bg_name++;
            if (!s.image_subfolder.empty()) subfolder++;
            if (s.background_height != 0.0) {
                if (bg_height_nonzero == 0 || s.background_height < bg_min) bg_min = s.background_height;
                if (bg_height_nonzero == 0 || s.background_height > bg_max) bg_max = s.background_height;
                bg_height_nonzero++;
            }
            std::set<uint32_t> ids;
            node_types[s.sequences.type]++;
            node_types[s.sequence_groups.type]++;
            count_nodes(s.sequences, node_types, ids);
            count_nodes(s.sequence_groups, node_types, ids);
            if (s.idle_sequence_id == 0xFFFFFFFF) idle_none++;
            else if (ids.count(s.idle_sequence_id)) idle_in_file++;
            else idle_other++;
            std::set<uint32_t> bound;
            for (const auto& b : s.input_bindings) {
                bindings++;
                bound.insert(b.sequence_id);
                if (b.sync || b.key_code || !b.key_text.empty() || !b.modifier_text.empty())
                    bindings_set++;
            }
            if (bound == ids) bindings_match_tree++;
            if (!s.group_input_bindings.empty()) group_tables++;
            for (const auto& g : s.group_input_bindings) group_bindings += g.bindings.size();
            if (s.physics) {
                with_physics++;
                physics_seqs += s.physics->physical_sequence_ids.size();
                if (s.stale_tail.empty()) physics_values[physics_key(*s.physics)]++;
            }
            if (!s.stale_tail.empty()) {
                stale++;
                if (!s.physics) stale_only++;
            }
        }
    }
    std::cout << files << " files, " << ok << " round-trip, " << failures << " failures\n";
    for (auto& [v, n] : versions) std::cout << "version " << v << ": " << n << "\n";
    for (auto& [v, n] : up_axis) std::cout << "up_axis " << v << ": " << n << "\n";
    std::cout << "background_filename set: " << bg_name << ", image_subfolder set: " << subfolder
              << "\nbackground_height non-zero: " << bg_height_nonzero << " (" << bg_min
              << " .. " << bg_max << ")\n";
    std::cout << "idle_sequence_id none: " << idle_none << ", a sequence of the file: "
              << idle_in_file << ", another id: " << idle_other << "\n";
    for (auto& [t, n] : node_types) std::cout << "node type " << t << ": " << n << "\n";
    std::cout << "bindings: " << bindings << " (" << bindings_set
              << " with sync/key set); files whose bindings cover exactly their tree's "
                 "sequences: " << bindings_match_tree << "\n";
    std::cout << "files with group bindings: " << group_tables << " (" << group_bindings
              << " bindings)\n";
    std::cout << "physics block: " << with_physics << " files (" << physics_seqs
              << " physical sequence ids)\n";
    std::cout << "stale tail: " << stale << " files (" << stale_only
              << " with no physics block before it)\n";
    std::cout << "physics values in files without a stale tail:\n";
    for (auto& [k, n] : physics_values) std::cout << "  " << n << "  " << k << "\n";
    return failures ? 1 : 0;
}
