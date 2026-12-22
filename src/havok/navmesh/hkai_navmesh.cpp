#include "havok/navmesh/hkai_navmesh.h"

#include "havok/reader/hkx_tagged_reader.h"

#include <algorithm>
#include <map>
#include <set>

namespace lu::assets {

namespace {

using Hkx::TaggedArray;
using Hkx::TaggedObject;
using Hkx::TaggedValue;

[[noreturn]] void fail(const std::string& what) { throw HkaiNavMeshError("Havok navmesh: " + what); }

// Reads members by name and remembers which ones were asked for. Havok leaves out members
// that are zero, so an absent one reads as zero.
class Source {
public:
    explicit Source(const Hkx::HkxTaggedReader& reader) : reader_(reader) {}

    int32_t integer(const TaggedObject& o, const char* name) {
        const auto* v = member<int64_t>(o, name);
        return v ? static_cast<int32_t>(*v) : 0;
    }
    float real(const TaggedObject& o, const char* name) {
        const auto* v = member<double>(o, name);
        return v ? static_cast<float>(*v) : 0.0f;
    }
    std::string text(const TaggedObject& o, const char* name) {
        const auto* v = member<std::string>(o, name);
        return v ? *v : std::string();
    }
    HkaiVec4 vector(const TaggedObject& o, const char* name) {
        const auto* v = member<std::vector<float>>(o, name);
        return v ? to_vec(*v) : HkaiVec4{};
    }
    std::vector<HkaiVec4> vectors(const TaggedObject& o, const char* name) {
        std::vector<HkaiVec4> out;
        for (const TaggedValue& v : items(o, name)) {
            const auto* f = std::get_if<std::vector<float>>(&v.data);
            if (!f) fail(o.typeName + "." + name + " holds something other than vectors");
            out.push_back(to_vec(*f));
        }
        return out;
    }
    std::vector<int32_t> integers(const TaggedObject& o, const char* name) {
        std::vector<int32_t> out;
        for (const TaggedValue& v : items(o, name)) {
            const auto* i = std::get_if<int64_t>(&v.data);
            if (!i) fail(o.typeName + "." + name + " holds something other than integers");
            out.push_back(static_cast<int32_t>(*i));
        }
        return out;
    }
    std::vector<const TaggedObject*> objects(const TaggedObject& o, const char* name) {
        std::vector<const TaggedObject*> out;
        for (const TaggedValue& v : items(o, name)) out.push_back(resolve(v, o, name));
        return out;
    }
    const TaggedObject* object(const TaggedObject& o, const char* name) {
        used_.insert(o.typeName + "." + name);
        auto it = o.fields.find(name);
        return it == o.fields.end() ? nullptr : resolve(it->second, o, name);
    }
    int32_t version(const char* type) const {
        for (const auto& t : reader_.Types())
            if (t.name == type) return t.version;
        return 0;
    }
    // Members the file's types declare, for types that have an object, never asked for.
    std::vector<std::string> unused() const {
        std::set<std::string> out;
        std::set<int> seen;
        for (const auto& o : reader_.Objects()) {
            if (!seen.insert(o.typeIndex).second) continue;
            for (const auto* m : reader_.Types()[static_cast<size_t>(o.typeIndex - 1)].allMembers)
                if (!used_.count(o.typeName + "." + m->name)) out.insert(o.typeName + "." + m->name);
        }
        return {out.begin(), out.end()};
    }
    // Note a member as read although no object of its type was there to ask.
    void know(const std::string& type, std::initializer_list<const char*> names) {
        for (const char* n : names) used_.insert(type + "." + n);
    }

private:
    template <class T>
    const T* member(const TaggedObject& o, const char* name) {
        // (Checked per type once: these run for millions of edges.)
        if (last_type_ != o.typeName) { last_type_ = o.typeName; asked_.clear(); }
        if (asked_.insert(name).second) used_.insert(o.typeName + "." + name);
        auto it = o.fields.find(name);
        if (it == o.fields.end()) return nullptr;
        const T* v = std::get_if<T>(&it->second.data);
        if (!v) fail(o.typeName + "." + name + " has an unexpected type");
        return v;
    }
    const TaggedArray& items(const TaggedObject& o, const char* name) {
        static const TaggedArray none;
        const auto* a = member<TaggedArray>(o, name);
        return a ? *a : none;
    }
    const TaggedObject* resolve(const TaggedValue& v, const TaggedObject& o, const char* name) const {
        const auto* id = std::get_if<int>(&v.data);
        const TaggedObject* r = id ? reader_.ResolveObjectPublic(*id) : nullptr;
        if (!r) fail(o.typeName + "." + name + " holds a null object");
        return r;
    }
    static HkaiVec4 to_vec(const std::vector<float>& f) {
        if (f.size() != 4) fail("a vector does not have 4 numbers");
        return {f[0], f[1], f[2], f[3]};
    }

    const Hkx::HkxTaggedReader& reader_;
    std::set<std::string> used_;
    std::string last_type_;
    std::set<const char*> asked_;
};

HkaiNavMesh read_mesh(Source& s, const TaggedObject& o) {
    HkaiNavMesh m;
    m.class_version = s.version("hkaiNavMesh");
    m.face_version = s.version("hkaiNavMeshFace");
    m.edge_version = s.version("hkaiNavMeshEdge");
    m.mem_size_and_flags = s.integer(o, "memSizeAndFlags");
    m.reference_count = s.integer(o, "referenceCount");
    m.vertices = s.vectors(o, "vertices");
    for (const TaggedObject* e : s.objects(o, "edges")) {
        HkaiNavMeshEdge x;
        x.a = s.integer(*e, "a");
        x.b = s.integer(*e, "b");
        x.opposite_edge = s.integer(*e, "oppositeEdge");
        x.opposite_face = s.integer(*e, "oppositeFace");
        x.opposite_section_uid = s.integer(*e, "oppositeSectionUid");
        x.vertex_clearance = s.real(*e, "vertexClearance");
        x.flags = s.integer(*e, "flags");
        x.cut_info = s.integer(*e, "cutInfo");
        x.data = s.integer(*e, "data");
        m.edges.push_back(x);
    }
    for (const TaggedObject* f : s.objects(o, "faces")) {
        HkaiNavMeshFace x;
        x.first_edge = s.integer(*f, "startEdgeIndex");
        x.edge_count = s.integer(*f, "numEdges");
        x.first_user_edge = s.integer(*f, "startUserEdgeIndex");
        x.user_edge_count = s.integer(*f, "numUserEdges");
        x.region = s.integer(*f, "regionId");
        x.cluster = s.integer(*f, "clusterIndex");
        x.flags = s.integer(*f, "flags");
        x.data = s.integer(*f, "data");
        m.faces.push_back(x);
    }
    for (const TaggedObject* u : s.objects(o, "userEdges")) {
        HkaiNavMeshUserEdge x;
        x.start = s.vector(*u, "startPoint");
        x.end = s.vector(*u, "endPoint");
        x.face = s.integer(*u, "faceIndex");
        x.opposite_face = s.integer(*u, "oppositeFace");
        x.data = s.integer(*u, "data");
        x.opposite_section_uid = s.integer(*u, "oppositeSectionUid");
        m.user_edges.push_back(x);
    }
    m.section_dependencies = s.integers(o, "sectionDependencies");
    m.section_uid = s.integer(o, "sectionUid");
    m.runtime_id = s.integer(o, "runtimeId");
    m.region_count = s.integer(o, "numRegions");
    if (const TaggedObject* box = s.object(o, "aabb")) {
        m.aabb_min = s.vector(*box, "min");
        m.aabb_max = s.vector(*box, "max");
    }

    const auto vertices = static_cast<int64_t>(m.vertices.size());
    const auto edges = static_cast<int64_t>(m.edges.size());
    const auto faces = static_cast<int64_t>(m.faces.size());
    for (size_t i = 0; i < m.edges.size(); ++i) {
        const auto& e = m.edges[i];
        if (e.a < 0 || e.a >= vertices || e.b < 0 || e.b >= vertices || e.opposite_edge < -1 ||
            e.opposite_edge >= edges || e.opposite_face < -1 || e.opposite_face >= faces) {
            fail("edge " + std::to_string(i) + " points outside the mesh");
        }
    }
    for (size_t i = 0; i < m.faces.size(); ++i) {
        const auto& f = m.faces[i];
        if (f.edge_count < 0 || f.first_edge < 0 || static_cast<int64_t>(f.first_edge) + f.edge_count > edges)
            fail("face " + std::to_string(i) + " points outside the edges");
    }
    return m;
}

HkaiPathGraph read_graph(Source& s, const TaggedObject& o) {
    HkaiPathGraph g;
    g.class_version = s.version("hkaiDirectedGraphExplicitCost");
    g.edge_version = s.version("hkaiDirectedGraphExplicitCostEdge");
    g.mem_size_and_flags = s.integer(o, "memSizeAndFlags");
    g.reference_count = s.integer(o, "referenceCount");
    g.positions = s.vectors(o, "positions");
    for (const TaggedObject* n : s.objects(o, "nodes"))
        g.nodes.push_back({s.integer(*n, "edgeStartIndex"), s.integer(*n, "numEdges")});
    for (const TaggedObject* e : s.objects(o, "edges"))
        g.edges.push_back({s.real(*e, "cost"), s.integer(*e, "target"), s.integer(*e, "flags")});
    for (const TaggedObject* e : s.objects(o, "externalEdges"))
        g.external_edges.push_back({s.integer(*e, "nodeIndex"), s.integer(*e, "edgeKey"), s.integer(*e, "targetUid")});
    g.section_uid = s.integer(o, "sectionUid");

    if (g.positions.size() != g.nodes.size()) fail("the path graph has a different number of nodes and positions");
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        const auto& n = g.nodes[i];
        if (n.first_edge < 0 || n.edge_count < 0 ||
            static_cast<size_t>(n.first_edge) + static_cast<size_t>(n.edge_count) > g.edges.size()) {
            fail("path graph node " + std::to_string(i) + " points outside its edges");
        }
    }
    for (const auto& e : g.edges)
        if (e.target < 0 || static_cast<size_t>(e.target) >= g.nodes.size()) fail("a path graph edge leads nowhere");
    return g;
}

} // namespace

bool hkai_face_is_closed(const HkaiNavMesh& mesh, size_t face) {
    const auto& f = mesh.faces.at(face);
    if (f.edge_count < 3) return false;
    for (int32_t k = 0; k < f.edge_count; ++k) {
        if (mesh.edges[static_cast<size_t>(f.first_edge + k)].b !=
            mesh.edges[static_cast<size_t>(f.first_edge + (k + 1) % f.edge_count)].a) return false;
    }
    return true;
}

HkaiNavMeshFile hkai_navmesh_parse(std::span<const uint8_t> data) {
    Hkx::HkxTaggedReader reader;
    Hkx::ParseResult result;
    if (!reader.Parse(data.data(), data.size(), result)) fail(result.error);

    Source s(reader);
    HkaiNavMeshFile out;
    const TaggedObject *mesh = nullptr, *graph = nullptr;
    for (const TaggedObject& o : reader.Objects()) {
        if (o.typeName == "hkRootLevelContainer") {
            for (const TaggedObject* v : s.objects(o, "namedVariants")) {
                out.variants.push_back({s.text(*v, "name"), s.text(*v, "className")});
                s.know(v->typeName, {"variant"});
            }
        } else if (o.typeName == "hkaiNavMesh" && !mesh) {
            mesh = &o;
        } else if (o.typeName == "hkaiDirectedGraphExplicitCost" && !graph) {
            graph = &o;
        }
    }
    if (!mesh) fail("the file holds no hkaiNavMesh");
    out.mesh = read_mesh(s, *mesh);
    if (graph) {
        out.graph = read_graph(s, *graph);
        out.has_graph = true;
        // Each face's cluster is a node of the graph.
        for (size_t i = 0; i < out.mesh.faces.size(); ++i) {
            const int32_t c = out.mesh.faces[i].cluster;
            if (c < 0 || static_cast<size_t>(c) >= out.graph.nodes.size())
                fail("face " + std::to_string(i) + " is in a cluster the path graph does not have");
        }
    }
    out.unmodeled = s.unused();
    return out;
}

} // namespace lu::assets
