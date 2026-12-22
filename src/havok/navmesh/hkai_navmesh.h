#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

// A zone's Havok AI navmesh file (.hkt) as plain data: the mesh and the coarse path graph
// over it. Every member the file stores is here; README.md says what LU's files hold.

struct HkaiNavMeshError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

using HkaiVec4 = std::array<float, 4>;   // x, y (up), z in world space; w as stored

struct HkaiNavMeshEdge {
    int32_t a = 0, b = 0;           // vertex indices; the next edge of the face starts at b
    int32_t opposite_edge = -1;     // the neighbouring face's edge along this one, -1: border
    int32_t opposite_face = -1;     // the neighbouring face, -1: border
    int32_t opposite_section_uid = 0;
    float vertex_clearance = 0.0f;
    int32_t flags = 0;
    int32_t cut_info = 0;           // only in edges of class version 3 and up
    int32_t data = 0;
};

struct HkaiNavMeshFace {
    int32_t first_edge = 0;         // index into HkaiNavMesh::edges
    int32_t edge_count = 0;
    int32_t first_user_edge = 0;
    int32_t user_edge_count = 0;
    int32_t region = 0;             // connected area of the mesh
    int32_t cluster = 0;            // the face's node in the path graph
    int32_t flags = 0;
    int32_t data = 0;
};

// A hand-placed link between two faces. No LU file has one.
struct HkaiNavMeshUserEdge {
    HkaiVec4 start{}, end{};
    int32_t face = 0, opposite_face = 0, opposite_section_uid = 0, data = 0;
};

struct HkaiNavMesh {
    std::vector<HkaiVec4> vertices;
    std::vector<HkaiNavMeshEdge> edges;       // face by face, in order around each face
    std::vector<HkaiNavMeshFace> faces;
    std::vector<HkaiNavMeshUserEdge> user_edges;
    std::vector<int32_t> section_dependencies;
    int32_t section_uid = 0;
    int32_t runtime_id = 0;
    int32_t region_count = 0;
    HkaiVec4 aabb_min{}, aabb_max{};
    int32_t mem_size_and_flags = 0, reference_count = 0;   // hkReferencedObject
    int32_t class_version = 0, face_version = 0, edge_version = 0;
};

// The coarse graph Havok searches first (hkaiDirectedGraphExplicitCost): one node per
// cluster of faces, one edge per pair of clusters that touch.
struct HkaiPathGraph {
    struct Node { int32_t first_edge = 0, edge_count = 0; };
    struct Edge { float cost = 0.0f; int32_t target = 0, flags = 0; };
    struct ExternalEdge { int32_t node = 0, edge_key = 0, target_uid = 0; };

    std::vector<HkaiVec4> positions;          // one per node
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<ExternalEdge> external_edges;
    int32_t section_uid = 0;
    int32_t mem_size_and_flags = 0, reference_count = 0;
    int32_t class_version = 0, edge_version = 0;
};

struct HkaiNavMeshFile {
    // The root container's entries, in file order.
    struct Variant { std::string name, class_name; };
    std::vector<Variant> variants;

    HkaiNavMesh mesh;
    bool has_graph = false;
    HkaiPathGraph graph;

    // "Class.member" of anything the file declares that is not read here. Empty for
    // every known file.
    std::vector<std::string> unmodeled;
};

// Read a Havok tagfile that holds a navmesh. Throws HkaiNavMeshError if the file is
// damaged, holds no hkaiNavMesh, or has an index that points nowhere.
HkaiNavMeshFile hkai_navmesh_parse(std::span<const uint8_t> data);

// Whether a face's edges run once around it, each starting where the last ended. Two faces
// in LU's files do not (one each in two early files); they have no usable polygon.
bool hkai_face_is_closed(const HkaiNavMesh& mesh, size_t face);

} // namespace lu::assets
