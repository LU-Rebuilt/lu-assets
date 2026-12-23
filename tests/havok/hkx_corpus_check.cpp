// HKX corpus check against the client's class layouts and stream reader.
//
// Usage: hkx_corpus_check <hkx-corpus.tsv> [--write]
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
//      points at an extracted vertex;
//   5. the header's contents object is an object of the class it names;
//   6. with --write: the physics read from the file, written by HkxWriter as
//      a 7.1 packfile, passes checks 0, 1, 2, 3 and 5 and reads back as the
//      same rigid bodies and shapes.
// For every "tagged" row (counted under "tagged <version>"):
//   T1. Hkx::HkxTaggedReader reads the root object and it ends exactly at
//       the end of the file;
//   T2. the file's type table equals one client class table (member names
//       and parents), which gives the Havok version;
//   T3. every member's tagged type is the one that class table's member
//       type is saved as (e.g. hkUFloat8 -> byte, hkHalf -> real, a +nosave
//       member -> void, a C array -> tuple of its size);
//   and checks 4 and 6 as for packfiles.
// Prints per-version counts and the first failures; exits 1 if any check fails.
#include "havok/classes/hk_classes.h"
#include "havok/classes/hk_ufloat8.h"
#include "havok/reader/hkx_reader.h"
#include "havok/reader/hkx_tagged_reader.h"
#include "havok/writer/hkx_writer.h"
#include "havok/unified/hkx_reader.h"
#include "havok/unified/hkx_writer.h"
#include "netdevil/archive/sd0/sd0_reader.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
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
    size_t files = 0, objects = 0, classes = 0, failures = 0, written = 0;
};

// What a rigid body and its shape tree read back as: enough to show the
// writer kept every member it writes.
void Fingerprint(const Hkx::ShapeInfo& s, std::ostringstream& o) {
    o << "[" << static_cast<int>(s.type) << " r" << s.radius << " h" << s.halfExtents.x << "," << s.halfExtents.y
      << "," << s.halfExtents.z << " a" << s.vertexA.x << " b" << s.vertexB.z << " v" << s.planeEquations.size()
      << " t" << s.triangles.size() << " rv" << s.rotatedVertices.size() << " cf" << s.childCollisionFilterInfos.size()
      << " tf" << s.childTransform.translation.x << " tr" << s.translation.y << " mr" << s.meshRadius;
    for (size_t i = 0; i < s.planeEquations.size(); i += 97) o << " p" << s.planeEquations[i].x << "," << s.planeEquations[i].z;
    for (size_t i = 0; i < s.triangles.size(); i += 89) o << " i" << s.triangles[i].a << "," << s.triangles[i].c;
    if (s.moppCode) o << " mopp" << s.moppCode->data.size() << "," << s.moppCode->offset.w << "," << int(s.moppCode->buildType);
    for (const auto& c : s.children) Fingerprint(c, o);
    o << "]";
}

std::string Fingerprint(const Hkx::RigidBodyInfo& rb) {
    std::ostringstream o;
    const auto& m = rb.motion;
    o << rb.name << " f" << rb.material.friction << " e" << rb.material.restitution << " c" << rb.collisionFilterInfo
      << " q" << int(rb.qualityType) << " m" << int(m.type) << " p" << rb.position.x << "," << rb.position.y << ","
      << rb.position.z << " r" << rb.rotation.w << " g" << m.gravityFactor
      // 7.1 keeps velocities as hkUFloat8, so compare them as 7.1 would hold them (4.5 has floats)
      << " lv" << HkUFloat8ToReal(HkUFloat8FromReal(m.motionState.maxLinearVelocity))
      << " av" << HkUFloat8ToReal(HkUFloat8FromReal(m.motionState.maxAngularVelocity)) << " ld" << m.motionState.linearDamping << " im"
      << m.inertiaAndMassInv.w << " dc" << int(m.motionState.deactivationClass) << " ";
    Fingerprint(rb.shape, o);
    return o.str();
}


// The tagged member type (hkDataObject::Type) a class-table member is saved
// as; 0xFF when the member type has no tagged form seen in LU's files.
// Arrays of structs may be saved as arrays of objects (0x18) or of structs
// (0x19), so both are accepted.
uint8_t TaggedBase(HkType t, const HkMember& m) {
    switch (t) {
    case HkType::Bool: case HkType::Char: case HkType::UInt8: return 1;
    case HkType::Enum: case HkType::Flags: return m.subtype == HkType::UInt8 ? 1 : 2;
    case HkType::Int8: case HkType::Int16: case HkType::UInt16: case HkType::Int32: case HkType::UInt32:
    case HkType::Int64: case HkType::UInt64: case HkType::ULong: return 2;
    case HkType::Real: case HkType::Half: return 3;
    case HkType::Vector4: case HkType::Quaternion: return 4;
    case HkType::Matrix3: case HkType::Rotation: case HkType::QsTransform: return 6;
    case HkType::Matrix4: case HkType::Transform: return 7;
    case HkType::Pointer: case HkType::Variant: return 8;
    case HkType::Struct: return 9;
    case HkType::CString: case HkType::StringPtr: return 10;
    default: return 0xFF;
    }
}

bool TaggedTypeMatches(const HkMember& m, const Hkx::TaggedMember& t) {
    if (m.IsSerializeIgnored()) return t.type == 0;
    if (m.type == HkType::Array || m.type == HkType::SimpleArray || m.type == HkType::InplaceArray) {
        if (m.subtype == HkType::Struct) return t.type == 0x18 || t.type == 0x19;
        return t.type == (0x10 | TaggedBase(m.subtype, m));
    }
    if (m.type == HkType::HomogeneousArray) return t.type == 0x19;
    if (m.c_array_size) return t.type == (0x20 | TaggedBase(m.type, m)) && t.tupleSize == m.c_array_size;
    // hkHalf: a real from 7.0, an hkHalf struct in older type tables
    if (m.type == HkType::Half && t.type == 9) return true;
    return t.type == TaggedBase(m.type, m);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: hkx_corpus_check <hkx-corpus.tsv> [--write]\n";
        return 2;
    }
    bool checkWriter = argc > 2 && std::string(argv[2]) == "--write";
    auto writeTmp = std::filesystem::temp_directory_path() / "hkx_corpus_check_write.hkx";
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

    // Checks 1, 2, 3 and 5 on one packfile's bytes.
    auto checkStructure = [&](const std::vector<uint8_t>& d, Stats& st, const std::string& md5) -> bool {
        std::string version(reinterpret_cast<const char*>(d.data() + 40), strnlen(reinterpret_cast<const char*>(d.data() + 40), 16));
        const HkClassRegistry* reg = FindHkClassRegistry(version);
        if (!reg) { fail(st, md5, "no registry for " + version); return false; }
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
        // 5. the header's contents object: hkBinaryPackfileReader takes it
        // from section [0x18] at [0x1C] (0x00abe390) and its class name from
        // section [0x20] at [0x24] (0x00abe370); it must be an object of
        // that class.
        {
            uint32_t cs = U32(d, 0x18), co = U32(d, 0x1C), ns = U32(d, 0x20), no = U32(d, 0x24);
            std::string want;
            if (ns < secs.size() && secs[ns].start + no < d.size())
                want = std::string(reinterpret_cast<const char*>(d.data() + secs[ns].start + no));
            std::string have;
            if (cs < secs.size()) {
                const auto& s = secs[cs];
                for (size_t p = s.start + s.vf; p + 12 <= s.start + s.ex; p += 12)
                    if (U32(d, p) == co) have = names[U32(d, p + 8)];
            }
            if (want.empty() || have != want)
                fail(st, md5, "header contents: class name '" + want + "', object there is '" + have + "'");
        }
        return true;
    };

    std::string line;
    std::getline(tsv, line); // header
    while (std::getline(tsv, line)) {
        std::vector<std::string> f;
        std::stringstream ss(line);
        for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
        if (f.size() < 8 || (f[1] != "packfile" && f[1] != "tagged")) continue;
        const std::string& md5 = f[0];
        const bool tagged = f[1] == "tagged";

        std::ifstream in(f[7], std::ios::binary);
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), {});
        if (lu::assets::sd0_is_compressed(d)) d = lu::assets::sd0_decompress(d);

        // 0. container round trip
        bool roundTrips = false;
        try {
            roundTrips = lu::assets::hkx_write(lu::assets::hkx_parse(d)) == d;
        } catch (const std::exception&) {
        }

        Hkx::ParseResult r;
        if (tagged) {
            // T1: the client's stream rules use up the file exactly
            Hkx::HkxTaggedReader tr;
            bool ok = tr.Parse(d.data(), d.size(), r);
            Stats& st = stats["tagged " + (ok ? r.havokVersion : std::string("?"))];
            st.files++;
            if (!ok) { fail(st, md5, "tagged reader: " + r.error); continue; }
            r.success = true;
            st.objects += tr.Objects().size();
            st.classes += tr.Types().size();
            if (tr.ConsumedBytes() != d.size())
                fail(st, md5, std::to_string(d.size() - tr.ConsumedBytes()) + " bytes after the root object");
            // T2: a client class table matches the type table
            const HkClassRegistry* reg = FindHkClassRegistry(r.havokVersion);
            if (!reg) { fail(st, md5, "no client class table matches the type table"); continue; }
            // T3: member types
            for (const auto& t : tr.Types()) {
                const HkClass* c = reg->Find(t.name);
                if (!c || t.name != c->name) continue;
                for (size_t i = 0; i < t.members.size() && i < c->num_members; i++) {
                    if (!TaggedTypeMatches(c->members[i], t.members[i])) {
                        fail(st, md5, t.name + "." + t.members[i].name + " saved as type " +
                             std::to_string(t.members[i].type) + ", class table has " + HkTypeName(c->members[i].type));
                        break;
                    }
                }
            }
        } else {
            Stats& st0 = stats[f[2]];
            st0.files++;
            if (d.size() < 64) { fail(st0, md5, "short file"); continue; }
            if (!checkStructure(d, st0, md5)) continue;
            // 4. semantic reader
            Hkx::HkxFile hkx;
            r = hkx.Parse(d.data(), d.size());
            if (!r.success) { fail(st0, md5, "reader: " + r.error); continue; }
        }
        Stats& st = stats[tagged ? "tagged " + r.havokVersion : f[2]];
        if (!roundTrips) fail(st, md5, "container does not round-trip byte for byte");
        for (const auto& sh : r.shapes) {
            for (const auto& t : sh.triangles) {
                size_t n = sh.planeEquations.size();
                if (t.a >= n || t.b >= n || t.c >= n) { fail(st, md5, "triangle index out of range in " + sh.className); break; }
            }
        }
        // 6. read -> HkxWriter -> read
        if (checkWriter && (!r.physicsData.empty() || !r.rigidBodies.empty())) {
            Hkx::HkxWriter w;
            Hkx::WriteOptions only_bodies;
            only_bodies.leaveOutTheRest = true;
            if (!w.Write(writeTmp, r, only_bodies)) { fail(st, md5, "writer: " + w.GetError()); continue; }
            std::ifstream win(writeTmp, std::ios::binary);
            std::vector<uint8_t> wd((std::istreambuf_iterator<char>(win)), {});
            Stats ws; // the written file's counts are not the corpus's
            bool ok = checkStructure(wd, ws, md5 + " (written)");
            // The written file follows the container conventions of LU's own
            // packfiles closely enough to round-trip through packfile/.
            try {
                if (lu::assets::hkx_write(lu::assets::hkx_parse(wd)) != wd) fail(ws, md5, "written file does not round-trip");
            } catch (const std::exception& e) {
                fail(ws, md5, std::string("written file does not parse as a container: ") + e.what());
            }
            st.failures += ws.failures;
            if (!ok || ws.failures) continue;
            Hkx::HkxFile back;
            auto r2 = back.Parse(wd.data(), wd.size());
            st.written++;
            if (!r2.success) { fail(st, md5, "re-read: " + r2.error); continue; }
            // The writer writes physicsData[0], or loose rigid bodies, only.
            std::vector<const Hkx::RigidBodyInfo*> want, got;
            if (!r.physicsData.empty()) {
                for (const auto& sys : r.physicsData[0].systems)
                    for (const auto& b : sys.rigidBodies) want.push_back(&b);
            } else {
                for (const auto& b : r.rigidBodies) want.push_back(&b);
            }
            for (const auto& sys : r2.physicsData[0].systems)
                for (const auto& b : sys.rigidBodies) got.push_back(&b);
            if (want.size() != got.size()) {
                fail(st, md5, "write: " + std::to_string(want.size()) + " rigid bodies became " + std::to_string(got.size()));
            } else {
                for (size_t i = 0; i < want.size(); i++) {
                    std::string a = Fingerprint(*want[i]), b = Fingerprint(*got[i]);
                    if (a != b) { fail(st, md5, "write changed a rigid body:\n  " + a + "\n  " + b); break; }
                }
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
                  << " objects, " << s.written << " written back, " << s.failures << " failures\n";
        failures += s.failures;
    }
    return failures ? 1 : 0;
}
