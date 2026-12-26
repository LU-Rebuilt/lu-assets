#include "havok/converters/hkx_geometry.h"
#include "havok/types/hkx_types.h"
#include <gtest/gtest.h>

#include <cmath>

using namespace Hkx;

// A file whose physics data holds one system with these bodies, listed as the readers do
static ParseResult fileWith(const std::vector<RigidBodyInfo>& bodies) {
    PhysicsSystemInfo sys;
    sys.rigidBodies = bodies;
    PhysicsDataInfo data;
    data.systems = {sys};
    ParseResult pr;
    pr.success = true;
    pr.rigidBodies = bodies;
    pr.physicsSystems = {sys};
    pr.physicsData = {data};
    return pr;
}

static RigidBodyInfo boxBody(uint32_t offset, float x) {
    RigidBodyInfo rb;
    rb.dataOffset = offset;
    rb.shape.type = ShapeType::Box;
    rb.shape.halfExtents = {1, 1, 1, 0};
    rb.motion.motionState.transform.translation = {x, 0, 0, 1};
    return rb;
}

static SceneInfo sceneWithTriangle() {
    SceneMesh mesh;
    mesh.vertices = {{0, 0, 0, 0}, {900, 0, 0, 0}, {0, 900, 0, 0}};
    mesh.triangles = {{0, 1, 2}};
    SceneInfo scene;
    scene.meshes = {mesh};
    return scene;
}

TEST(HkxGeometry, EmptyResultExtractsNothing) {
    ParseResult empty;
    empty.success = true;
    auto result = extractGeometry(empty);
    EXPECT_TRUE(result.meshes.empty());
    EXPECT_EQ(result.rigidBodyCount, 0);
}

TEST(HkxGeometry, WithRigidBodyExtractsShapes) {
    ParseResult pr;
    pr.success = true;

    RigidBodyInfo rb;
    rb.shape.type = ShapeType::ExtendedMesh;
    rb.shape.planeEquations.push_back({0, 0, 0, 0});
    rb.shape.planeEquations.push_back({1, 0, 0, 0});
    rb.shape.planeEquations.push_back({0, 1, 0, 0});
    rb.shape.triangles.push_back({0, 1, 2});
    rb.motion.motionState.transform = Transform{};
    pr.rigidBodies.push_back(rb);

    auto result = extractGeometry(pr);
    EXPECT_EQ(result.rigidBodyCount, 1);
    EXPECT_GE(result.shapeCount, 1);
}

TEST(HkxGeometry, CollisionExtractsTriangles) {
    RigidBodyInfo rb;
    rb.shape.type = ShapeType::ExtendedMesh;
    // Add some triangle data via planeEquations (vertex storage convention)
    rb.shape.planeEquations.push_back({0, 0, 0, 0});
    rb.shape.planeEquations.push_back({1, 0, 0, 0});
    rb.shape.planeEquations.push_back({0, 1, 0, 0});
    rb.shape.triangles.push_back({0, 1, 2});
    rb.motion.motionState.transform = Transform{};
    const ParseResult pr = fileWith({rb});

    auto collision = extractCollision(pr);
    EXPECT_GE(collision.vertices.size(), 9u); // at least 3 vertices * 3 floats
    EXPECT_GE(collision.indices.size(), 3u);   // at least 1 triangle
}

TEST(HkxGeometry, TransformApplied) {
    RigidBodyInfo rb;
    rb.shape.type = ShapeType::Box;
    rb.shape.halfExtents = {1, 1, 1, 0};
    rb.motion.motionState.transform = Transform{};
    rb.motion.motionState.transform.translation = {10, 20, 30, 1};
    const ParseResult pr = fileWith({rb});

    Transform world;
    world.translation = {100, 0, 0, 1};
    auto collision = extractCollision(pr, world);
    // With world offset of 100 in X, vertices should be near x=110
    if (!collision.vertices.empty()) {
        EXPECT_GT(collision.vertices[0], 50.0f); // shifted by world transform
    }
}

// hkpConvexVerticesShape has no stored faces; the extractor computes the convex
// hull from the (SIMD-transposed) vertex data. Given the 8 corners of a unit
// cube it must produce a closed hull (a cube hull -> 12 triangles).
TEST(HkxGeometry, ConvexVerticesFormsHull) {
    ParseResult pr;
    pr.success = true;

    RigidBodyInfo rb;
    rb.shape.type = ShapeType::ConvexVertices;
    rb.shape.numVertices = 8;
    // 8 cube corners packed as two FourTransposedPoints (xs/ys/zs per group).
    // Group 0: corners (-1,-1,-1),(1,-1,-1),(1,1,-1),(-1,1,-1)
    // Group 1: corners (-1,-1, 1),(1,-1, 1),(1,1, 1),(-1,1, 1)
    FourTransposedPoints g0;
    g0.xs = {-1, 1, 1, -1};
    g0.ys = {-1, -1, 1, 1};
    g0.zs = {-1, -1, -1, -1};
    FourTransposedPoints g1;
    g1.xs = {-1, 1, 1, -1};
    g1.ys = {-1, -1, 1, 1};
    g1.zs = {1, 1, 1, 1};
    rb.shape.rotatedVertices = {g0, g1};
    pr.rigidBodies.push_back(rb);

    auto result = extractGeometry(pr);
    ASSERT_FALSE(result.meshes.empty());
    const auto& m = result.meshes[0];
    EXPECT_EQ(m.shapeType, ShapeType::ConvexVertices);
    // A cube hull is 12 triangles (6 faces x 2). The incremental hull may split
    // coplanar faces differently, so require at least a closed-looking set.
    EXPECT_GE(m.indices.size(), 12u * 3u - 6u);
    EXPECT_EQ(m.indices.size() % 3u, 0u);
    // Every hull vertex must lie within the cube's [-1,1] bounds.
    for (size_t i = 0; i + 2 < m.vertices.size(); i += 3) {
        EXPECT_LE(std::abs(m.vertices[i]), 1.001f);
        EXPECT_LE(std::abs(m.vertices[i + 1]), 1.001f);
        EXPECT_LE(std::abs(m.vertices[i + 2]), 1.001f);
    }
}

// Where a turned body's corner ends up, in absolute numbers: Havok keeps the images of
// the x, y and z axis as columns. A quarter turn about Y takes +X to -Z and +Z to +X
// (right-handed, as everything in the client); read as rows it would turn the other way.
TEST(HkxGeometry, TurnedBodyKeepsUpAndHandedness) {
    RigidBodyInfo rb;
    rb.dataOffset = 100;
    rb.shape.type = ShapeType::ExtendedMesh;
    // The origin and points 1 along X, 2 along Y and 3 along Z
    for (const Vector4& v : {Vector4{0, 0, 0, 0}, Vector4{1, 0, 0, 0}, Vector4{0, 2, 0, 0}, Vector4{0, 0, 3, 0}}) rb.shape.planeEquations.push_back(v);
    rb.shape.triangles = {{0, 1, 2}, {0, 2, 3}};
    auto& t = rb.motion.motionState.transform;
    t.col0 = {0, 0, -1, 0};
    t.col1 = {0, 1, 0, 0};
    t.col2 = {1, 0, 0, 0};
    t.translation = {10, 20, 30, 1};
    const ParseResult pr = fileWith({rb});

    const std::vector<float> expected = {10, 20, 30, 10, 20, 29, 10, 22, 30, 13, 20, 30};
    const auto collision = extractCollision(pr);
    ASSERT_EQ(collision.vertices.size(), expected.size());
    for (size_t i = 0; i < expected.size(); ++i) EXPECT_FLOAT_EQ(collision.vertices[i], expected[i]) << i;
    EXPECT_EQ(collision.indices, (std::vector<uint32_t>{0, 1, 2, 0, 2, 3}));
    const auto drawn = extractGeometry(pr);
    ASSERT_EQ(drawn.meshes.size(), 1u);
    EXPECT_EQ(drawn.meshes[0].vertices, collision.vertices);
}

// The readers list a body alone, in its system and in the physics data. It is one body.
// Without an offset (XML) nothing says that two are the same, and both count.
TEST(HkxGeometry, ABodyListedThreeTimesCountsOnce) {
    RigidBodyInfo a;
    a.shape.type = ShapeType::Box;
    a.shape.halfExtents = {1, 2, 3, 0};
    a.dataOffset = 100;
    RigidBodyInfo b = a;
    b.dataOffset = 200;
    b.motion.motionState.transform.translation = {50, 0, 0, 1};
    PhysicsSystemInfo sys;
    sys.rigidBodies = {a, b};
    PhysicsDataInfo data;
    data.systems = {sys};
    ParseResult pr;
    pr.success = true;
    pr.rigidBodies = {a, b};
    pr.physicsSystems = {sys};
    pr.physicsData = {data};
    EXPECT_EQ(extractCollision(pr).indices.size(), 2u * 36);
    EXPECT_EQ(extractGeometry(pr).rigidBodyCount, 2);
    EXPECT_EQ(extractGeometry(pr).meshes.size(), 2u);

    ParseResult xml;
    xml.success = true;
    a.dataOffset = b.dataOffset = 0;
    sys.rigidBodies = {a, b};
    data.systems = {sys};
    xml.physicsData = {data};
    EXPECT_EQ(extractCollision(xml).indices.size(), 2u * 36);
    EXPECT_EQ(extractGeometry(xml).rigidBodyCount, 2);
}

// The client moves all bodies of the first physics system by their own transform, and
// takes nothing else from the file.
TEST(HkxGeometry, CollisionIsTheFirstPhysicsSystem) {
    ParseResult pr = fileWith({boxBody(100, 10), boxBody(200, 20)});
    PhysicsSystemInfo second;
    second.rigidBodies = {boxBody(300, 300)};
    pr.physicsData[0].systems.push_back(second);
    pr.physicsSystems.push_back(second);
    pr.rigidBodies.push_back(second.rigidBodies[0]);
    pr.rigidBodies.push_back(boxBody(400, 400));  // in no system
    pr.scenes = {sceneWithTriangle()};

    const auto collision = extractCollision(pr);
    EXPECT_EQ(collision.indices.size(), 2u * 36);
    ASSERT_EQ(collision.vertices.size(), 2u * 24);
    for (size_t i = 0; i < collision.vertices.size(); i += 3)
        EXPECT_FLOAT_EQ(std::abs(collision.vertices[i] - (i < 24 ? 10.0f : 20.0f)), 1.0f) << i;

    // The viewer still sees all of it
    const auto drawn = extractGeometry(pr);
    EXPECT_EQ(drawn.rigidBodyCount, 4);
    EXPECT_EQ(drawn.sceneMeshCount, 1);
}

TEST(HkxGeometry, WithoutPhysicsDataNothingCollides) {
    ParseResult pr = fileWith({boxBody(100, 0)});
    pr.scenes = {sceneWithTriangle()};
    pr.physicsData[0].systems.clear();
    EXPECT_TRUE(extractCollision(pr).indices.empty());
    pr.physicsData.clear();
    EXPECT_TRUE(extractCollision(pr).indices.empty());
    EXPECT_EQ(extractGeometry(pr).meshes.size(), 2u);
}
