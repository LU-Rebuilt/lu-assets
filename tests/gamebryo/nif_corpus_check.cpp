// NIF/KF corpus check.
//
// Usage: nif_corpus_check <corpus.tsv>...
//
// Each TSV has a header row and the columns md5, header, version, user_version,
// user_version2, size, sd0, example_client_path, abs_path (one row per distinct blob;
// nif-corpus.tsv and kf-corpus.tsv have this shape). For every row:
//   1. nif_parse reads the file, or rejects it with a NifError. Files that are not
//      NIFs (no "File Format" banner) must be rejected; the rejections are listed.
//   2. nif_write writes the parsed file back byte for byte.
//   3. every block decodes with nif_decode_object: a layout exists for its type and
//      the file's version, and it accounts for every byte of the block;
//   4. nif_encode_object writes each decoded block back to the same bytes;
//   5. the typed views nif_parse fills agree with the decoded blocks (geometry
//      counts, node children and properties).
// Prints per-version counts, the rejected files and the first failures; exits 1 if
// any check fails.
#include "gamebryo/nif/nif_object.h"
#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_writer.h"

#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace lu::assets;

namespace {

struct Stats {
    size_t files = 0, blocks = 0, failures = 0;
    std::map<std::string, size_t> types;
};

std::map<std::string, size_t> g_kinds; // failure message without numbers -> count

void fail(Stats& st, const std::string& md5, const std::string& what) {
    st.failures++;
    std::string kind;
    for (char c : what) if (!(c >= '0' && c <= '9')) kind += c;
    if (g_kinds[kind]++ < 3) std::cout << "FAIL " << md5 << ": " << what << "\n";
}

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out;
    std::stringstream ss(line);
    std::string f;
    while (std::getline(ss, f, '\t')) out.push_back(f);
    return out;
}

std::string hex(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", v >> 24, (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff);
    return buf;
}

int64_t int_field(const NifObject& o, const char* name) {
    const NifValue* v = o.find(name);
    return v && v->is_int() ? v->as_int() : -1;
}

// Compare a typed view against its decoded block.
void check_views(Stats& st, const std::string& md5, const NifFile& nif,
                 const std::vector<NifObject>& objs) {
    for (const NifMesh& m : nif.meshes) {
        const NifObject& o = objs[m.block_index];
        if (static_cast<int64_t>(m.vertices.size()) != int_field(o, "Num Vertices")) {
            fail(st, md5, "block " + std::to_string(m.block_index) + " " + o.type +
                              ": typed view has " + std::to_string(m.vertices.size()) + " vertices");
        }
    }
    for (const NifNode& n : nif.nodes) {
        const NifObject& o = objs[n.block_index];
        const NifValue* props = o.find("Properties");
        if (props && props->ints().size() != n.properties.size()) {
            fail(st, md5, "block " + std::to_string(n.block_index) + " " + o.type +
                              ": typed view has " + std::to_string(n.properties.size()) + " properties");
        }
        const NifValue* kids = o.find("Children");
        if (kids && kids->ints().size() != n.children.size()) {
            fail(st, md5, "block " + std::to_string(n.block_index) + " " + o.type +
                              ": typed view has " + std::to_string(n.children.size()) + " children");
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: nif_corpus_check <corpus.tsv>...\n";
        return 2;
    }
    std::map<std::string, Stats> stats;
    std::map<std::string, std::string> rejected; // md5 -> reason
    for (int a = 1; a < argc; ++a) {
        std::ifstream tsv(argv[a]);
        std::string line;
        std::getline(tsv, line); // header
        while (std::getline(tsv, line)) {
            auto f = split(line);
            if (f.size() < 9) continue;
            const std::string& md5 = f[0];
            std::ifstream in(f[8], std::ios::binary);
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});

            NifFile nif;
            try {
                nif = nif_parse(data);
            } catch (const std::exception& e) {
                rejected[md5] = std::string(e.what()) + "  [" + f[7] + "]";
                continue;
            }
            Stats& st = stats[hex(nif.version)];

            st.files++;
            st.blocks += nif.block_data.size();

            try {
                if (nif_write(nif) != data) fail(st, md5, "nif_write does not reproduce the file");
            } catch (const std::exception& e) {
                fail(st, md5, std::string("nif_write: ") + e.what());
            }

            std::vector<NifObject> objs;
            bool all = true;
            for (size_t b = 0; b < nif.block_data.size(); ++b) {
                const std::string& type = nif.block_type(b);
                st.types[type]++;
                try {
                    objs.push_back(nif_decode_object(type, nif.block_data[b], nif.version));
                } catch (const std::exception& e) {
                    fail(st, md5, "block " + std::to_string(b) + ": " + e.what());
                    all = false;
                    break;
                }
                try {
                    if (nif_encode_object(objs.back(), nif.version) != nif.block_data[b]) {
                        fail(st, md5, "block " + std::to_string(b) + " " + type + ": re-encoding differs");
                    }
                } catch (const std::exception& e) {
                    fail(st, md5, "block " + std::to_string(b) + " encode: " + e.what());
                }
            }
            if (all) check_views(st, md5, nif, objs);
        }
    }

    size_t failures = 0;
    for (const auto& [v, s] : stats) {
        std::cout << v << ": " << s.files << " files, " << s.blocks << " blocks, " << s.types.size()
                  << " block types, " << s.failures << " failures\n";
        failures += s.failures;
    }
    for (const auto& [kind, n] : g_kinds) std::cout << n << " x " << kind << "\n";
    std::cout << "rejected: " << rejected.size() << "\n";
    for (const auto& [md5, why] : rejected) std::cout << "  " << md5 << ": " << why << "\n";
    return failures ? 1 : 0;
}
