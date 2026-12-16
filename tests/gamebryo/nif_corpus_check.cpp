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
//      counts, node children and properties; every field of the animation views:
//      sequences, text keys, interpolators and key data, bit for bit).
// Prints per-version counts, the rejected files and the first failures; exits 1 if
// any check fails.
#include "gamebryo/nif/nif_anim.h"
#include "gamebryo/nif/nif_object.h"
#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_writer.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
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

// Bit-exact float comparison (NaN-safe).
bool same(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }

std::string str_field(const NifFile& nif, const NifValue::Fields& fs, const char* name) {
    for (const NifField& f : fs) {
        if (f.name == name) {
            int64_t i = f.value.as_int();
            return i >= 0 && static_cast<size_t>(i) < nif.string_table.size() ? nif.string_table[i] : "";
        }
    }
    return "<missing " + std::string(name) + ">";
}

const NifValue* sub(const NifValue::Fields& fs, const char* name) {
    for (const NifField& f : fs) if (f.name == name) return &f.value;
    return nullptr;
}

std::map<std::string, size_t> g_key_types; // "<group> interpolation N" -> count
std::map<std::string, std::set<std::string>> g_anomalies; // kind -> files

// Keys whose times are not ascending or whose values are not finite: the file's own
// data is broken there, so evaluation is not checked.
template <class K, class F> bool well_formed(const std::vector<K>& keys, F values_finite) {
    for (size_t k = 0; k < keys.size(); ++k) {
        if (!std::isfinite(keys[k].time) || !values_finite(keys[k])) return false;
        if (k && keys[k].time < keys[k - 1].time) return false;
    }
    return true;
}

bool tbc_match(const NifKeyTBC& t, const float* p) {
    return same(t.tension, p[0]) && same(t.bias, p[1]) && same(t.continuity, p[2]);
}
bool extra_match(const NifKeyFloat& k, int64_t interp, const float* p) {
    if (interp == 2) return same(k.in_tangent, p[0]) && same(k.out_tangent, p[1]);
    if (interp == 3) return tbc_match(k.tbc, p);
    return true;
}
bool extra_match(const NifKeyVec3& k, int64_t interp, const float* p) {
    if (interp == 2)
        return same(k.in_tangent.x, p[0]) && same(k.in_tangent.y, p[1]) &&
               same(k.in_tangent.z, p[2]) && same(k.out_tangent.x, p[3]) &&
               same(k.out_tangent.y, p[4]) && same(k.out_tangent.z, p[5]);
    if (interp == 3) return tbc_match(k.tbc, p);
    return true;
} // "<group> type N" -> count

// Compare a typed float-key array with a packed key group (Num Keys, Interpolation, Keys).
template <class K, class V>
bool keys_match(const NifValue* group, const std::vector<K>& keys, size_t width, V value_at,
                const char* label) {
    if (!group) return false;
    const NifValue::Fields& g = group->fields();
    const NifValue* n = sub(g, "Num Keys");
    if (!n || static_cast<size_t>(n->as_int()) != keys.size()) return false;
    if (keys.empty()) return true;
    int64_t interp = sub(g, "Interpolation")->as_int();
    g_key_types[std::string(label) + " interpolation " + std::to_string(interp)]++;
    size_t stride = 1 + width + (interp == 2 ? 2 * width : 0) + (interp == 3 ? 3 : 0);
    const auto& fl = sub(g, "Keys")->floats();
    for (size_t k = 0; k < keys.size(); ++k) {
        const float* p = &fl[k * stride];
        if (!same(keys[k].time, p[0])) return false;
        for (size_t c = 0; c < width; ++c)
            if (!same(value_at(keys[k], c), p[1 + c])) return false;
        if (!extra_match(keys[k], interp, p + 1 + width)) return false;
    }
    return true;
}

// Compare the animation views (.kf content) against their decoded blocks.
void check_anim_views(Stats& st, const std::string& md5, const NifFile& nif,
                      const std::vector<NifObject>& objs) {
    auto bad = [&](uint32_t b, const std::string& what) {
        fail(st, md5, "block " + std::to_string(b) + " " + objs[b].type + ": typed view " + what);
    };
    for (const NifControllerSequence& s : nif.sequences) {
        const NifObject& o = objs[s.block_index];
        const NifValue::Fields& f = o.fields;
        if (s.name != str_field(nif, f, "Name")) bad(s.block_index, "name");
        if (s.array_grow_by != o.find("Array Grow By")->as_int()) bad(s.block_index, "array grow by");
        if (!same(s.weight, o.find("Weight")->as_float())) bad(s.block_index, "weight");
        if (s.text_keys_ref != o.find("Text Keys")->as_int()) bad(s.block_index, "text keys ref");
        if (s.cycle_type != o.find("Cycle Type")->as_int()) bad(s.block_index, "cycle type");
        if (!same(s.frequency, o.find("Frequency")->as_float())) bad(s.block_index, "frequency");
        if (!same(s.start_time, o.find("Start Time")->as_float())) bad(s.block_index, "start time");
        if (!same(s.stop_time, o.find("Stop Time")->as_float())) bad(s.block_index, "stop time");
        if (s.manager_ref != o.find("Manager")->as_int()) bad(s.block_index, "manager");
        if (s.accum_root_name != str_field(nif, f, "Accum Root Name")) bad(s.block_index, "accum root");
        const NifValue* af = o.find("Accum Flags");
        if (s.accum_flags != (af ? af->as_int() : 0)) bad(s.block_index, "accum flags");
        const auto& cbs = o.find("Controlled Blocks")->list();
        if (cbs.size() != s.controlled_blocks.size()) { bad(s.block_index, "block count"); continue; }
        for (size_t i = 0; i < cbs.size(); ++i) {
            const NifControlledBlock& c = s.controlled_blocks[i];
            const NifValue::Fields& cf = cbs[i].fields();
            if (c.interpolator_ref != sub(cf, "Interpolator")->as_int() ||
                c.controller_ref != sub(cf, "Controller")->as_int() ||
                c.node_name != str_field(nif, cf, "Node Name") ||
                c.property_type != str_field(nif, cf, "Property Type") ||
                c.controller_type != str_field(nif, cf, "Controller Type") ||
                c.controller_id != str_field(nif, cf, "Controller ID") ||
                c.interpolator_id != str_field(nif, cf, "Interpolator ID")) {
                bad(s.block_index, "controlled block " + std::to_string(i));
            }
        }
    }
    for (const NifTextKeyExtraData& t : nif.text_key_data) {
        const NifObject& o = objs[t.block_index];
        const auto& keys = o.find("Text Keys")->list();
        bool ok = t.name == str_field(nif, o.fields, "Name") && keys.size() == t.keys.size();
        for (size_t i = 0; ok && i < keys.size(); ++i) {
            ok = same(t.keys[i].time, sub(keys[i].fields(), "Time")->as_float()) &&
                 t.keys[i].text == str_field(nif, keys[i].fields(), "Value");
        }
        if (!ok) bad(t.block_index, "text keys");
    }
    for (const NifTransformInterpolator& ti : nif.transform_interpolators) {
        const NifObject& o = objs[ti.block_index];
        const NifValue::Fields& tf = o.find("Transform")->fields();
        const auto& tr = sub(tf, "Translation")->floats();
        const auto& rot = sub(tf, "Rotation")->floats();
        bool ok = same(ti.translation.x, tr[0]) && same(ti.translation.y, tr[1]) &&
                  same(ti.translation.z, tr[2]) && same(ti.rotation.w, rot[0]) &&
                  same(ti.rotation.x, rot[1]) && same(ti.rotation.y, rot[2]) &&
                  same(ti.rotation.z, rot[3]) && same(ti.scale, sub(tf, "Scale")->as_float()) &&
                  ti.data_ref == o.find("Data")->as_int();
        if (!ok) bad(ti.block_index, "transform interpolator");
    }
    for (const NifFloatInterpolator& fi : nif.float_interpolators) {
        const NifObject& o = objs[fi.block_index];
        if (!same(fi.default_value, o.find("Value")->as_float()) || fi.data_ref != o.find("Data")->as_int())
            bad(fi.block_index, "float interpolator");
    }
    for (const NifFloatData& fd : nif.float_data) {
        const NifObject& o = objs[fd.block_index];
        if (!keys_match(o.find("Data"), fd.keys, 1, [](const NifKeyFloat& k, size_t) { return k.value; },
                        "NiFloatData"))
            bad(fd.block_index, "float keys");
    }
    // Evaluating a channel at a key's time gives that key's value (unless another
    // key shares the time), and every key type in the files can be evaluated.
    auto near = [](float a, float b) { return std::abs(a - b) <= 1e-4f * std::max(1.0f, std::abs(b)); };
    auto float_close = [](const std::vector<NifKeyFloat>& keys, size_t k, float got) {
        float mag = 1.0f;
        for (size_t j = (k ? k - 1 : 0); j <= k; ++j)
            for (float f : {keys[j].value, keys[j].in_tangent, keys[j].out_tangent}) mag = std::max(mag, std::abs(f));
        return std::abs(got - keys[k].value) <= 1e-5f * mag;
    };
    auto unique_time = [](const auto& keys, size_t k) {
        return (k == 0 || keys[k - 1].time != keys[k].time) &&
               (k + 1 == keys.size() || keys[k + 1].time != keys[k].time);
    };
    auto fin = [](float f) { return std::isfinite(f); };
    auto fk_any = [](const NifKeyFloat& k) {
        return std::isfinite(k.value) && std::isfinite(k.in_tangent) && std::isfinite(k.out_tangent);
    };
    for (const NifTransformData& td : nif.transform_data) {
        const bool rot_ok = well_formed(td.rotation_keys, [&](const NifKeyQuat& k) {
            return fin(k.value.w) && fin(k.value.x) && fin(k.value.y) && fin(k.value.z);
        });
        const bool trans_ok = well_formed(td.translation_keys, [&](const NifKeyVec3& k) {
            return fin(k.value.x) && fin(k.value.y) && fin(k.value.z) && fin(k.in_tangent.x) &&
                   fin(k.in_tangent.y) && fin(k.in_tangent.z) && fin(k.out_tangent.x) &&
                   fin(k.out_tangent.y) && fin(k.out_tangent.z);
        });
        auto fk = [&](const NifKeyFloat& k) { return fin(k.value) && fin(k.in_tangent) && fin(k.out_tangent); };
        const bool scale_ok = well_formed(td.scale_keys, fk);
        if (!rot_ok) g_anomalies["rotation keys unsorted or not finite"].insert(md5);
        if (!trans_ok) g_anomalies["translation keys unsorted or not finite"].insert(md5);
        if (!scale_ok) g_anomalies["scale keys unsorted or not finite"].insert(md5);
        try {
            for (size_t k = 0; trans_ok && k < td.translation_keys.size(); ++k) {
                const NifKeyVec3& key = td.translation_keys[k];
                Vec3 v = nif_sample_translation(td, key.time, {});
                // The cubic loses precision in proportion to the interval's magnitudes.
                float mag = 1.0f;
                for (size_t j = (k ? k - 1 : 0); j <= k; ++j) {
                    const NifKeyVec3& kj = td.translation_keys[j];
                    for (float f : {kj.value.x, kj.value.y, kj.value.z, kj.in_tangent.x, kj.in_tangent.y,
                                    kj.in_tangent.z, kj.out_tangent.x, kj.out_tangent.y, kj.out_tangent.z})
                        mag = std::max(mag, std::abs(f));
                }
                auto close = [&](float a, float b) { return std::abs(a - b) <= 1e-5f * mag; };
                if (unique_time(td.translation_keys, k) &&
                    !(close(v.x, key.value.x) && close(v.y, key.value.y) && close(v.z, key.value.z)))
                    bad(td.block_index, "translation sample at key " + std::to_string(k));
            }
            for (size_t k = 0; scale_ok && k < td.scale_keys.size(); ++k) {
                if (unique_time(td.scale_keys, k) &&
                    !float_close(td.scale_keys, k, nif_sample_scale(td, td.scale_keys[k].time, 0)))
                    bad(td.block_index, "scale sample at key " + std::to_string(k));
            }
            for (size_t k = 0; rot_ok && k < td.rotation_keys.size(); ++k) {
                Quat q = nif_sample_rotation(td, td.rotation_keys[k].time, {});
                const Quat& e = td.rotation_keys[k].value;
                // q and -q are the same rotation.
                const float d = q.w * e.w + q.x * e.x + q.y * e.y + q.z * e.z;
                const float len = std::sqrt(e.w * e.w + e.x * e.x + e.y * e.y + e.z * e.z);
                const float qlen = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
                if (unique_time(td.rotation_keys, k) && len > 1e-6f && qlen > 1e-6f &&
                    !near(std::abs(d) / (len * qlen), 1.0f))
                    bad(td.block_index, "rotation sample at key " + std::to_string(k));
            }
            for (float t : nif_key_times(td)) nif_sample_rotation(td, t, {});
        } catch (const std::exception& e) {
            bad(td.block_index, std::string("evaluation: ") + e.what());
        }
    }
    for (const NifFloatData& fd : nif.float_data) {
        const bool ok = well_formed(fd.keys, fk_any);
        if (!ok) g_anomalies["float keys unsorted or not finite"].insert(md5);
        try {
            for (size_t k = 0; ok && k < fd.keys.size(); ++k) {
                if (unique_time(fd.keys, k) &&
                    !float_close(fd.keys, k, nif_sample_float_keys(fd.keys, fd.key_type, fd.keys[k].time, 0)))
                    bad(fd.block_index, "float sample at key " + std::to_string(k));
            }
        } catch (const std::exception& e) {
            bad(fd.block_index, std::string("evaluation: ") + e.what());
        }
    }
    for (const NifTransformData& td : nif.transform_data) {
        const NifObject& o = objs[td.block_index];
        uint32_t b = td.block_index;
        if (td.num_rotation_keys != o.find("Num Rotation Keys")->as_int()) bad(b, "rotation key count");
        if (td.num_rotation_keys) {
            g_key_types["rotation type " + std::to_string(td.rotation_key_type)]++;
            if (td.rotation_key_type == 4) {
                const auto& axes = o.find("XYZ Rotations")->list();
                const std::vector<NifKeyFloat>* typed[3] = {&td.euler_x_keys, &td.euler_y_keys,
                                                            &td.euler_z_keys};
                for (int a = 0; a < 3; ++a) {
                    const NifValue* it = sub(axes[a].fields(), "Interpolation");
                    if (td.euler_key_types[a] != (it ? it->as_int() : 0))
                        bad(b, "euler key type " + std::to_string(a));
                    if (!keys_match(&axes[a], *typed[a], 1,
                                    [](const NifKeyFloat& k, size_t) { return k.value; }, "euler axis"))
                        bad(b, "euler axis " + std::to_string(a));
                }
            } else {
                const auto& q = o.find("Quaternion Keys")->floats();
                size_t stride = td.rotation_key_type == 3 ? 8 : 5;
                bool ok = td.rotation_keys.size() == td.num_rotation_keys;
                for (size_t k = 0; ok && k < td.rotation_keys.size(); ++k) {
                    const NifKeyQuat& key = td.rotation_keys[k];
                    const float* p = &q[k * stride];
                    ok = same(key.time, p[0]) && same(key.value.w, p[1]) && same(key.value.x, p[2]) &&
                         same(key.value.y, p[3]) && same(key.value.z, p[4]) &&
                         (stride == 5 || tbc_match(key.tbc, p + 5));
                }
                if (!ok) bad(b, "quaternion keys");
            }
        }
        if (!keys_match(o.find("Translations"), td.translation_keys, 3,
                        [](const NifKeyVec3& k, size_t c) { return c == 0 ? k.value.x : c == 1 ? k.value.y : k.value.z; },
                        "translation"))
            bad(b, "translation keys");
        if (!keys_match(o.find("Scales"), td.scale_keys, 1,
                        [](const NifKeyFloat& k, size_t) { return k.value; }, "scale"))
            bad(b, "scale keys");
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
            if (all) {
                check_views(st, md5, nif, objs);
                check_anim_views(st, md5, nif, objs);
            }
        }
    }

    size_t failures = 0;
    for (const auto& [v, s] : stats) {
        std::cout << v << ": " << s.files << " files, " << s.blocks << " blocks, " << s.types.size()
                  << " block types, " << s.failures << " failures\n";
        failures += s.failures;
    }
    for (const auto& [k, files] : g_anomalies) {
        std::cout << "data anomaly: " << k << ": " << files.size() << " files";
        size_t shown = 0;
        for (const auto& f : files) if (shown++ < 4) std::cout << " " << f;
        std::cout << "\n";
    }
    for (const auto& [k, n] : g_key_types) std::cout << "keys: " << k << ": " << n << "\n";
    for (const auto& [kind, n] : g_kinds) std::cout << n << " x " << kind << "\n";
    std::cout << "rejected: " << rejected.size() << "\n";
    for (const auto& [md5, why] : rejected) std::cout << "  " << md5 << ": " << why << "\n";
    return failures ? 1 : 0;
}
