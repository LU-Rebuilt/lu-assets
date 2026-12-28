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
    // A triangle mesh's own radius: the client collides with each triangle this much thicker,
    // on both sides. It is NOT in the vertices; a caller that needs it has to add it. An
    // object's scale does not change it. 0 for every other shape.
    float triangleRadius = 0;
    std::string label;
};

// Extract all renderable geometry from a ParseResult: every body, standalone shape and
// scene mesh, in the size the file stores, for viewing and export. For what the client collides with, use extractCollision.
// Produces one ExtractedMesh per shape/scene mesh, with all vertices
// transformed to world space using rigid body and node hierarchy transforms.
struct ExtractionResult {
    std::vector<ExtractedMesh> meshes;
    int rigidBodyCount = 0;
    int shapeCount = 0;
    int sceneMeshCount = 0;
};

ExtractionResult extractGeometry(const ParseResult& result);

// Extract what the client collides with, one mesh per shape: the rigid bodies of the first
// physics system in the file's hkpPhysicsData, each moved by its own transform. Further
// systems, bodies in no system and scene meshes are not collision. A file without physics
// data gives nothing.
//
// Boxes, convex vertices shapes and cylinders come in the size they collide with: as stored
// plus their convex radius (0.05 by default) on every side. extractGeometry gives the stored
// size. Triangle meshes come as stored, with their radius in triangleRadius.
//
// `scale` is the placed object's own scale. It is applied here and not by the caller, because
// the radius does not grow with it and capsules do not at all.
std::vector<ExtractedMesh> extractCollisionShapes(const ParseResult& result,
                                                  const Transform& worldTransform = Transform{},
                                                  float scale = 1.0f);

// The same as flat triangle data (for the navmesh)
struct CollisionMesh {
    std::vector<float> vertices;     // xyz interleaved
    std::vector<uint32_t> indices;   // triangle indices
};

CollisionMesh extractCollision(const ParseResult& result,
                                const Transform& worldTransform = Transform{},
                                float scale = 1.0f);

} // namespace Hkx
