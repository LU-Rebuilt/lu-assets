#pragma once
// hkx_geometry.h — Extract world-space triangle meshes from parsed HKX data.
//
// Produces flat vertex/index arrays that can be converted to RenderMesh or ObjectGeo.

#include "havok/types/hkx_types.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Hkx {

// A single extracted mesh with world-space vertices.
struct ExtractedMesh {
    std::vector<float> vertices;     // xyz interleaved, world space
    std::vector<float> normals;      // xyz interleaved (optional)
    std::vector<uint32_t> indices;   // triangle indices
    ShapeType shapeType = ShapeType::Unknown;
    bool isSceneMesh = false;
    std::string label;
};

// Extract all renderable geometry from a ParseResult: every body, standalone shape and
// scene mesh, for viewing. For what the client collides with, use extractCollision.
// Produces one ExtractedMesh per shape/scene mesh, with all vertices
// transformed to world space using rigid body and node hierarchy transforms.
struct ExtractionResult {
    std::vector<ExtractedMesh> meshes;
    int rigidBodyCount = 0;
    int shapeCount = 0;
    int sceneMeshCount = 0;
};

ExtractionResult extractGeometry(const ParseResult& result);

// Extract what the client collides with, as flat triangle data (for the navmesh): the
// rigid bodies of the first physics system in the file's hkpPhysicsData, each moved by
// its own transform. Further systems, bodies in no system and scene meshes are not
// collision. A file without physics data gives an empty mesh.
struct CollisionMesh {
    std::vector<float> vertices;     // xyz interleaved
    std::vector<uint32_t> indices;   // triangle indices
};

CollisionMesh extractCollision(const ParseResult& result,
                                const Transform& worldTransform = Transform{});

} // namespace Hkx
