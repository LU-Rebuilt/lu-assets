#include <gtest/gtest.h>
#include "havok/navmesh/hkai_navmesh.h"

#include <cstring>
#include <map>

using namespace lu::assets;

namespace {

// Writes a tagfile with a navmesh, member by member (the layout is in
// src/havok/reader/hkx_tagged_reader.cpp).
struct Tag {
    std::vector<uint8_t> d;
    std::map<std::string, int> pool = {{"", 1}};

    void u8(int v) { d.push_back(static_cast<uint8_t>(v)); }
    void f32(float v) { uint8_t b[4]; std::memcpy(b, &v, 4); d.insert(d.end(), b, b + 4); }
    void i(int64_t v) {
        const uint64_t u = static_cast<uint64_t>(v < 0 ? -v : v);
        uint64_t rest = u >> 6;
        u8((v < 0 ? 1 : 0) | static_cast<int>((u & 0x3f) << 1) | (rest ? 0x80 : 0));
        while (rest) { const int b = rest & 0x7f; rest >>= 7; u8(b | (rest ? 0x80 : 0)); }
    }
    void str(const std::string& s) {
        if (auto it = pool.find(s); it != pool.end()) { i(-it->second); return; }
        i(static_cast<int64_t>(s.size()));
        d.insert(d.end(), s.begin(), s.end());
        pool.emplace(s, static_cast<int>(pool.size()) + 1);
    }
    struct M { std::string name; int type; std::string cls; };
    void type(const std::string& name, int version, std::vector<M> members) {
        i(2); str(name); i(version); i(0); i(static_cast<int64_t>(members.size()));
        for (const auto& m : members) { str(m.name); i(m.type); if ((m.type & 15) == 8 || (m.type & 15) == 9) str(m.cls); }
    }
    // An object with every member present, except those with a 0 in `bits`.
    void object(int type, std::vector<int> bits) { i(3); i(type); mask(bits); }
    void mask(const std::vector<int>& bits) {
        for (size_t k = 0; k < bits.size(); k += 8) {
            int b = 0;
            for (size_t j = 0; j < 8 && k + j < bits.size(); ++j) b |= bits[k + j] << j;
            u8(b);
        }
    }
    void column(std::vector<int> v) { for (int x : v) i(x); }
    void reals(std::vector<float> v) { for (float x : v) f32(x); }
};

enum { Int = 2, Real = 3, Vec4 = 4, Object = 8, Struct = 9, Str = 10, Array = 16 };

// A 2 x 1 square (face 0, cluster 0) beside a triangle (face 1, cluster 1).
std::vector<uint8_t> two_faces(bool close = true, bool extra = false, int target = 1) {
    Tag t;
    for (int v : {0x1e, 0x0d, 0xb0, 0xca, 0xce, 0xfa, 0x11, 0xd0}) t.u8(v);
    t.i(1); t.i(0);
    t.type("hkRootLevelContainer", 0, {{"namedVariants", Struct | Array, "hkRootLevelContainerNamedVariant"}});   // 1
    t.type("hkRootLevelContainerNamedVariant", 0, {{"name", Str, ""}, {"className", Str, ""}, {"variant", Object, "x"}}); // 2
    std::vector<Tag::M> face = {{"startEdgeIndex", Int, ""}, {"numEdges", Int, ""}, {"regionId", Int, ""},
                                {"clusterIndex", Int, ""}, {"data", Int, ""}};
    if (extra) face.push_back({"mystery", Int, ""});
    t.type("hkaiNavMesh", 4, {{"faces", Struct | Array, "hkaiNavMeshFace"}, {"edges", Struct | Array, "hkaiNavMeshEdge"},
                              {"vertices", Vec4 | Array, ""}, {"numRegions", Int, ""}, {"aabb", Struct, "hkAabb"},
                              {"runtimeId", Int, ""}});                                            // 3
    t.type("hkaiNavMeshFace", 1, face);                                                          // 4
    t.type("hkaiNavMeshEdge", 3, {{"a", Int, ""}, {"b", Int, ""}, {"oppositeEdge", Int, ""}, {"oppositeFace", Int, ""},
                                  {"vertexClearance", Real, ""}, {"flags", Int, ""}, {"cutInfo", Int, ""}}); // 5
    t.type("hkAabb", 0, {{"min", Vec4, ""}, {"max", Vec4, ""}});                                    // 6
    t.type("hkaiDirectedGraphExplicitCost", 1, {{"positions", Vec4 | Array, ""}, {"nodes", Struct | Array, "N"},
                                                {"edges", Struct | Array, "E"}, {"sectionUid", Int, ""}});  // 7
    t.type("N", 0, {{"edgeStartIndex", Int, ""}, {"numEdges", Int, ""}});                          // 8
    t.type("E", 1, {{"cost", Real, ""}, {"flags", Int, ""}, {"target", Int, ""}});                 // 9

    t.object(1, {1});
    t.i(2); t.mask({1, 1, 1});
    t.str("mesh"); t.str("graph");
    t.str("hkaiNavMesh"); t.str("hkaiDirectedGraphExplicitCost");
    // The mesh; runtimeId left out, so it reads as 0.
    t.object(3, {1, 1, 1, 1, 1, 0});
    t.i(2); t.mask(extra ? std::vector<int>{1, 1, 1, 1, 1, 1} : std::vector<int>{1, 1, 1, 1, 1});
    t.column({0, 4}); t.column({4, 3}); t.column({0, 0}); t.column({0, 1}); t.column({10, 1});
    if (extra) t.column({7, 7});
    t.i(7); t.mask({1, 1, 1, 1, 1, 1, 1});
    t.column({0, 1, 2, 3, 2, 1, 4});                         // a
    t.column({1, 2, 3, close ? 0 : 1, 1, 4, 2});             // b
    t.column({-1, 4, -1, -1, 1, -1, -1});                    // oppositeEdge
    t.column({-1, 1, -1, -1, 0, -1, -1});                    // oppositeFace
    t.reals({-1, -1, -1, -1, -1, -1, 0.5f});
    t.column({4, 4, 4, 4, 4, 4, 4});
    t.column({255, 255, 255, 255, 255, 255, 255});
    t.i(5); t.i(4);
    t.reals({0, 1, 0, 9,  2, 1, 0, 0,  2, 1, 1, 0,  0, 1, 1, 0,  3, 1, 0, 0});
    t.i(1);
    t.object(6, {1, 1}); t.reals({0, 1, 0, -4, 3, 1, 1, 4});
    // The path graph.
    t.object(7, {1, 1, 1, 1});
    t.i(2); t.i(3); t.reals({1, 1, 0.5f, 2.3f, 1, 0.3f});
    t.i(2); t.mask({1, 1}); t.column({0, 1}); t.column({1, 1});
    t.i(2); t.mask({1, 0, 1}); t.reals({1.5f, 1.5f}); t.column({target, 0});
    t.i(77);
    return t.d;
}

} // namespace

TEST(HkaiNavMesh, ReadsEveryPart) {
    const auto f = hkai_navmesh_parse(two_faces());
    ASSERT_EQ(f.variants.size(), 2u);
    EXPECT_EQ(f.variants[1].class_name, "hkaiDirectedGraphExplicitCost");
    EXPECT_TRUE(f.unmodeled.empty());

    const auto& m = f.mesh;
    EXPECT_EQ(m.class_version, 4);
    EXPECT_EQ(m.edge_version, 3);
    EXPECT_EQ(m.region_count, 1);
    EXPECT_EQ(m.runtime_id, 0);
    EXPECT_EQ(m.aabb_min, (HkaiVec4{0, 1, 0, -4}));
    ASSERT_EQ(m.vertices.size(), 5u);
    EXPECT_EQ(m.vertices[0], (HkaiVec4{0, 1, 0, 9}));
    ASSERT_EQ(m.faces.size(), 2u);
    EXPECT_EQ(m.faces[1].first_edge, 4);
    EXPECT_EQ(m.faces[1].edge_count, 3);
    EXPECT_EQ(m.faces[1].cluster, 1);
    EXPECT_EQ(m.faces[0].data, 10);
    ASSERT_EQ(m.edges.size(), 7u);
    EXPECT_EQ(m.edges[1].opposite_face, 1);
    EXPECT_EQ(m.edges[0].opposite_face, -1);
    EXPECT_FLOAT_EQ(m.edges[6].vertex_clearance, 0.5f);
    EXPECT_EQ(m.edges[6].cut_info, 255);
    EXPECT_TRUE(hkai_face_is_closed(m, 0));
    EXPECT_TRUE(hkai_face_is_closed(m, 1));

    ASSERT_TRUE(f.has_graph);
    ASSERT_EQ(f.graph.nodes.size(), 2u);
    EXPECT_FLOAT_EQ(f.graph.positions[1][0], 2.3f);
    EXPECT_FLOAT_EQ(f.graph.edges[0].cost, 1.5f);
    EXPECT_EQ(f.graph.edges[0].target, 1);
    EXPECT_EQ(f.graph.section_uid, 77);
}

TEST(HkaiNavMesh, KeepsAFaceWhoseOutlineIsNotClosed) {
    const auto f = hkai_navmesh_parse(two_faces(false));
    EXPECT_FALSE(hkai_face_is_closed(f.mesh, 0));
    EXPECT_TRUE(hkai_face_is_closed(f.mesh, 1));
}

TEST(HkaiNavMesh, NamesMembersItDoesNotKnow) {
    const auto f = hkai_navmesh_parse(two_faces(true, true));
    EXPECT_EQ(f.unmodeled, std::vector<std::string>{"hkaiNavMeshFace.mystery"});
    EXPECT_EQ(f.mesh.faces.size(), 2u);
}

TEST(HkaiNavMesh, RejectsDamage) {
    EXPECT_THROW(hkai_navmesh_parse(two_faces(true, false, 9)), HkaiNavMeshError);   // a link to no node
    auto cut = two_faces();
    cut.resize(cut.size() / 2);
    EXPECT_THROW(hkai_navmesh_parse(cut), HkaiNavMeshError);
    EXPECT_THROW(hkai_navmesh_parse(std::vector<uint8_t>{1, 2, 3}), HkaiNavMeshError);
}
