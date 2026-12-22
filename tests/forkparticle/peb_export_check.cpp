// Exports every emitter of Particle Studio projects and compares it with the .psb of the same
// name next to the project (run by hand: peb_export_check <list of .peb paths, one a line>).
//
// Many were edited on one side after the export, so not all can agree. What an export
// cannot know is left out: heap addresses, the serial number, the bounding box the editor
// measures, and leftover bytes after names.

#include "forkparticle/peb/peb_reader.h"
#include "forkparticle/peb/peb_writer.h"
#include "forkparticle/psb/psb_reader.h"
#include "forkparticle/psb/psb_writer.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

using namespace lu::assets;
namespace fs = std::filesystem;

static std::vector<uint8_t> read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static void clean(std::vector<PsbAsset>& v) {
    for (auto& a : v) {
        a.data_pointer = 0;
        a.set_key(a.key_string());
    }
}

static void clean(PsbEmitterInfo& e) {
    e.current_asset = e.particle_id = e.path_points_offset = 0;
    e.bounds_min = e.bounds_max = {};
    e.scale[3] = e.rotation[3] = 0;
    e.group_offset_w = 0;
    const std::string group = e.group_name_string();
    e.group_name.fill(0);
    std::memcpy(e.group_name.data(), group.data(), group.size());
    clean(e.assets);
    e.emission_assets.clear();
    e.custom_data.clear();
    for (auto& t : e.anim_track) {
        t.name.fill(0);
        for (auto& k : t.keys) {
            clean(k.info);
            k.info.header_size = k.info.section_offset = 0;
        }
    }
}

static std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    int equal = 0, differ = 0, alone = 0, curve_same = 0, curve_other = 0;
    std::map<size_t, int> where;
    std::ifstream list(argv[1]);
    for (std::string line; std::getline(list, line);) {
        const fs::path path = line;
        std::map<std::string, fs::path> beside;
        for (const auto& e : fs::directory_iterator(path.parent_path()))
            if (lower(e.path().extension().string()) == ".psb") beside[lower(e.path().stem().string())] = e.path();
        for (const auto& e : peb_parse(read(path)).emitters) {
            const auto it = beside.find(lower(e.name()));
            if (it == beside.end()) { ++alone; continue; }
            PsbFile a = peb_to_psb(e), b;
            // The export itself must be a readable .psb.
            const auto bytes = psb_write(a);
            if (psb_write(psb_parse(bytes)) != bytes) {
                std::printf("BROKEN %s\n", e.name().c_str());
                return 1;
            }
            try { b = psb_parse(read(it->second)); } catch (const std::exception&) { continue; }
            if (a.path_curve && b.path_curve) {
                const auto &p = a.path_curve->points, &q = b.path_curve->points;
                bool same = p.size() == q.size();
                for (size_t k = 0; same && k < p.size(); ++k)
                    for (int x = 0; x < 3; ++x) same = same && std::abs(p[k][x] - q[k][x]) < 0.001f;
                if (same) { ++curve_same; b.path_curve = a.path_curve; } else ++curve_other;
            }
            for (PsbFile* p : {&a, &b}) {
                clean(*p);
                clean(p->ref_assets);
                clean(p->shader_assets);
                psb_relayout(*p);
            }
            const auto x = psb_write(a), y = psb_write(b);
            if (x == y) { ++equal; continue; }
            ++differ;
            size_t at = 0;
            while (at < x.size() && at < y.size() && x[at] == y[at]) ++at;
            ++where[at & ~size_t{3}];
        }
    }
    std::printf("%d equal, %d differ, %d without a .psb; path curves: %d the same, %d other\n", equal, differ, alone,
                curve_same, curve_other);
    for (const auto& [at, n] : where)
        if (n > 20) std::printf("  first difference at 0x%zx: %d\n", at, n);
}
