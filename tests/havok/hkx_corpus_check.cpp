// HKX packfile corpus check against the client's class layouts.
//
// Usage: hkx_corpus_check <hkx-corpus.tsv>
//
// The TSV has a header row and the columns md5, container, havok_version,
// file_version, size, sd0, example_client_path, abs_path (one row per distinct
// .hkx blob). For every row whose container is "packfile" this checks:
//   1. the file's Havok version has a class registry (havok/classes);
//   2. every __classnames__ entry carries the signature the registry computes
//      for that class in that version;
//   3. every object (virtual fixup) fits its class size before the next
//      object, and every local/global fixup inside it lands on a pointer
//      member of the class layout;
//   4. Hkx::HkxFile parses the file, and every triangle index it extracts
//      points at an extracted vertex.
// Prints per-version counts and the first failures; exits 1 if any check fails.
#include "havok/classes/hk_classes.h"
#include "havok/reader/hkx_reader.h"
#include "netdevil/archive/sd0/sd0_reader.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace lu::assets::havok;

namespace {

uint32_t U32(const std::vector<uint8_t>& d, size_t at) {
    uint32_t v = 0;
    if (at + 4 <= d.size()) std::memcpy(&v, d.data() + at, 4);
    return v;
}

struct Stats {
    size_t files = 0, objects = 0, classes = 0, failures = 0;
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: hkx_corpus_check <hkx-corpus.tsv>\n";
        return 2;
    }
    std::ifstream tsv(argv[1]);
    if (!tsv) {
        std::cerr << "cannot open " << argv[1] << "\n";
        return 2;
    }
    std::map<std::string, Stats> stats;
    size_t shown = 0;
    auto fail = [&](Stats& s, const std::string& md5, const std::string& what) {
        s.failures++;
        if (shown++ < 40) std::cout << "FAIL " << md5 << ": " << what << "\n";
    };
    std::unordered_map<const HkClass*, std::vector<uint32_t>> slotCache;

    std::string line;
    std::getline(tsv, line); // header
    while (std::getline(tsv, line)) {
        std::vector<std::string> f;
        std::stringstream ss(line);
        for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
        if (f.size() < 8 || f[1] != "packfile") continue;
        const std::string& md5 = f[0];
        Stats& st = stats[f[2]];
        st.files++;

        std::ifstream in(f[7], std::ios::binary);
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), {});
        if (lu::assets::sd0_is_compressed(d)) d = lu::assets::sd0_decompress(d);
        if (d.size() < 64) { fail(st, md5, "short file"); continue; }

        std::string version(reinterpret_cast<const char*>(d.data() + 40), strnlen(reinterpret_cast<const char*>(d.data() + 40), 16));
        const HkClassRegistry* reg = FindHkClassRegistry(version);
        if (!reg) { fail(st, md5, "no registry for " + version); continue; }

        uint32_t numSections = U32(d, 20);
        struct Sec { std::string tag; uint32_t start, lf, gf, vf, ex; };
        std::vector<Sec> secs;
        for (uint32_t i = 0; i < numSections; i++) {
            size_t b = 64 + 48 * i;
            secs.push_back({std::string(reinterpret_cast<const char*>(d.data() + b), strnlen(reinterpret_cast<const char*>(d.data() + b), 19)),
                            U32(d, b + 20), U32(d, b + 24), U32(d, b + 28), U32(d, b + 32), U32(d, b + 36)});
        }
        // 2. __classnames__ signatures
        std::map<uint32_t, std::string> names; // offset in section -> name
        for (const auto& s : secs) {
            if (s.tag != "__classnames__") continue;
            size_t p = s.start, e = s.start + s.lf;
            while (p + 5 <= e && U32(d, p) != 0xFFFFFFFF && d[p + 4] == 0x09) {
                uint32_t sig = U32(d, p);
                std::string name(reinterpret_cast<const char*>(d.data() + p + 5));
                names[static_cast<uint32_t>(p + 5 - s.start)] = name;
                st.classes++;
                const HkClass* c = reg->Find(name);
                if (!c) fail(st, md5, version + " has no class " + name);
                else if (c->signature != sig) {
                    std::ostringstream o;
                    o << version << " " << name << " signature 0x" << std::hex << sig << " != 0x" << c->signature;
                    fail(st, md5, o.str());
                }
                p += 5 + name.size() + 1;
            }
        }
        // 3. object sizes and pointer slots
        for (size_t si = 0; si < secs.size(); si++) {
            const auto& s = secs[si];
            if (s.tag != "__data__") continue;
            std::vector<uint32_t> srcs;
            for (size_t p = s.start + s.lf; p + 8 <= s.start + s.gf; p += 8)
                if (U32(d, p) != 0xFFFFFFFF) srcs.push_back(U32(d, p));
            for (size_t p = s.start + s.gf; p + 12 <= s.start + s.vf; p += 12)
                if (U32(d, p) != 0xFFFFFFFF) srcs.push_back(U32(d, p));
            std::sort(srcs.begin(), srcs.end());
            std::vector<std::pair<uint32_t, std::string>> objs;
            for (size_t p = s.start + s.vf; p + 12 <= s.start + s.ex; p += 12) {
                if (U32(d, p) == 0xFFFFFFFF) continue;
                objs.push_back({U32(d, p), names[U32(d, p + 8)]});
            }
            std::sort(objs.begin(), objs.end());
            for (size_t i = 0; i < objs.size(); i++) {
                st.objects++;
                uint32_t at = objs[i].first;
                uint32_t next = i + 1 < objs.size() ? objs[i + 1].first : s.lf;
                const HkClass* c = reg->Find(objs[i].second);
                if (!c) { fail(st, md5, "object of unknown class " + objs[i].second); continue; }
                if (at + c->size > next) {
                    fail(st, md5, objs[i].second + " size " + std::to_string(c->size) + " overruns the next object");
                    continue;
                }
                auto it = slotCache.find(c);
                if (it == slotCache.end()) it = slotCache.emplace(c, reg->PointerSlots(*c)).first;
                const auto& slots = it->second;
                for (auto p = std::lower_bound(srcs.begin(), srcs.end(), at); p != srcs.end() && *p < at + c->size; ++p) {
                    if (!std::binary_search(slots.begin(), slots.end(), *p - at)) {
                        fail(st, md5, objs[i].second + " fixup at +" + std::to_string(*p - at) + " is not a pointer member");
                        break;
                    }
                }
            }
        }
        // 4. semantic reader
        Hkx::HkxFile hkx;
        auto r = hkx.Parse(d.data(), d.size());
        if (!r.success) { fail(st, md5, "reader: " + r.error); continue; }
        for (const auto& sh : r.shapes) {
            for (const auto& t : sh.triangles) {
                size_t n = sh.planeEquations.size();
                if (t.a >= n || t.b >= n || t.c >= n) { fail(st, md5, "triangle index out of range in " + sh.className); break; }
            }
        }
        for (const auto& sc : r.scenes) {
            for (const auto& m : sc.meshes) {
                for (const auto& t : m.triangles) {
                    size_t n = m.vertices.size();
                    if (t.a >= n || t.b >= n || t.c >= n) { fail(st, md5, "scene triangle index out of range"); break; }
                }
            }
        }
    }

    size_t failures = 0;
    for (const auto& [v, s] : stats) {
        std::cout << v << ": " << s.files << " files, " << s.classes << " class entries, " << s.objects
                  << " objects, " << s.failures << " failures\n";
        failures += s.failures;
    }
    return failures ? 1 : 0;
}
