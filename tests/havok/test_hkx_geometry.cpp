#include "havok/converters/hkx_geometry.h"
#include "havok/types/hkx_types.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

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

// Volume inside a mesh with outward faces; 0 for one that is flat or open to both sides
static double volume(const CollisionMesh& m) {
    double sum = 0;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const float *a = &m.vertices[m.indices[t] * 3], *b = &m.vertices[m.indices[t + 1] * 3], *c = &m.vertices[m.indices[t + 2] * 3];
        sum += a[0] * (double(b[1]) * c[2] - double(b[2]) * c[1]) + a[1] * (double(b[2]) * c[0] - double(b[0]) * c[2]) +
               a[2] * (double(b[0]) * c[1] - double(b[1]) * c[0]);
    }
    return sum / 6;
}

// The lowest and highest x, y and z of the vertices
static std::vector<float> boundsOf(const CollisionMesh& m) {
    std::vector<float> b = {1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        b[i % 3] = std::min(b[i % 3], m.vertices[i]);
        b[3 + i % 3] = std::max(b[3 + i % 3], m.vertices[i]);
    }
    return b;
}

static void expectBounds(const CollisionMesh& m, const std::vector<float>& expected) {
    const auto b = boundsOf(m);
    for (size_t i = 0; i < 6; ++i) EXPECT_NEAR(b[i], expected[i], 1e-3f) << i;
}

TEST(HkxGeometry, RoundShapesCollide) {
    RigidBodyInfo rb;
    rb.dataOffset = 100;
    rb.motion.motionState.transform.translation = {10, 0, 0, 1};
    const double pi = 3.14159265358979;

    rb.shape.type = ShapeType::Sphere;
    rb.shape.radius = 2;
    auto mesh = extractCollision(fileWith({rb}));
    expectBounds(mesh, {8, -2, -2, 12, 2, 2});
    EXPECT_NEAR(volume(mesh), 4.0 / 3 * pi * 8, 5);

    rb.shape.type = ShapeType::Capsule;
    rb.shape.vertexA = {0, 0, 0, 0};
    rb.shape.vertexB = {0, 6, 0, 0};
    mesh = extractCollision(fileWith({rb}));
    expectBounds(mesh, {8, -2, -2, 12, 8, 2});
    EXPECT_NEAR(volume(mesh), 4.0 / 3 * pi * 8 + pi * 4 * 6, 7);

    rb.shape.type = ShapeType::Cylinder;
    rb.shape.radius = 0.05f;
    rb.shape.cylRadius = 2;
    mesh = extractCollision(fileWith({rb}));
    // Its convex radius (0.05) makes it thicker and longer at both ends
    expectBounds(mesh, {7.95f, -0.05f, -2.05f, 12.05f, 6.05f, 2.05f});
    EXPECT_NEAR(volume(mesh), pi * 2.05 * 2.05 * 6.1, 3);
}

static RigidBodyInfo hullBody(const std::vector<Vector4>& points) {
    RigidBodyInfo rb;
    rb.dataOffset = 100;
    rb.shape.type = ShapeType::ConvexVertices;
    rb.shape.numVertices = static_cast<int32_t>(points.size());
    for (size_t i = 0; i < points.size(); i += 4) {
        const auto at = [&](size_t k) { return points[std::min(i + k, points.size() - 1)]; };
        rb.shape.rotatedVertices.push_back({{at(0).x, at(1).x, at(2).x, at(3).x}, {at(0).y, at(1).y, at(2).y, at(3).y}, {at(0).z, at(1).z, at(2).z, at(3).z}});
    }
    return rb;
}

// The order of the points says nothing: here the first three are in one line
TEST(HkxGeometry, HullWithItsFirstPointsInALine) {
    const auto mesh = extractCollision(fileWith({hullBody({{0, 0, 0, 0}, {1, 0, 0, 0}, {2, 0, 0, 0}, {0, 2, 0, 0}, {2, 2, 0, 0},
                                                           {0, 0, 2, 0}, {2, 0, 2, 0}, {0, 2, 2, 0}, {2, 2, 2, 0}})}));
    expectBounds(mesh, {0, 0, 0, 2, 2, 2});
    EXPECT_NEAR(volume(mesh), 8, 1e-4);
}

// All points in one plane: a plate, seen from above and from below
TEST(HkxGeometry, FlatHullIsAPlate) {
    const auto mesh = extractCollision(fileWith({hullBody({{0, 1, 0, 0}, {4, 1, 3, 0}, {2, 1, 1, 0}, {4, 1, 0, 0}, {0, 1, 3, 0}})}));
    expectBounds(mesh, {0, 1, 0, 4, 1, 3});
    double up = 0, down = 0;
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const float *a = &mesh.vertices[mesh.indices[t] * 3], *b = &mesh.vertices[mesh.indices[t + 1] * 3], *c = &mesh.vertices[mesh.indices[t + 2] * 3];
        const double y = ((b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2])) / 2;
        (y > 0 ? up : down) += std::abs(y);
    }
    EXPECT_NEAR(up, 12, 1e-4);
    EXPECT_NEAR(down, 12, 1e-4);
}

// How far a point is outside the planes of a convex mesh; negative inside
static double outside(const CollisionMesh& m, double x, double y, double z) {
    double most = -1e30;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const float *a = &m.vertices[m.indices[t] * 3], *b = &m.vertices[m.indices[t + 1] * 3], *c = &m.vertices[m.indices[t + 2] * 3];
        const double u[3] = {double(b[0]) - a[0], double(b[1]) - a[1], double(b[2]) - a[2]}, v[3] = {double(c[0]) - a[0], double(c[1]) - a[1], double(c[2]) - a[2]};
        const double n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const double l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l > 1e-6) most = std::max(most, (n[0] * (x - a[0]) + n[1] * (y - a[1]) + n[2] * (z - a[2])) / l);
    }
    return most;
}

// A ball of the radius around every stored point is inside the grown mesh, and no vertex of
// the mesh is farther from the nearest stored corner than `reach` radii
static void expectGrown(const CollisionMesh& m, const std::vector<Vector4>& points, double radius, double reach) {
    for (const auto& p : points)
        for (int i = 0; i < 400; ++i) {
            const double y = 1 - 2 * (i + 0.5) / 400, r = std::sqrt(1 - y * y), at = i * 2.399963;
            EXPECT_LT(outside(m, p.x + radius * r * std::cos(at), p.y + radius * y, p.z + radius * r * std::sin(at)), 1e-4);
        }
    for (size_t i = 0; i < m.vertices.size(); i += 3) {
        double nearest = 1e30;
        for (const auto& p : points) nearest = std::min<double>(nearest, std::hypot(m.vertices[i] - p.x, m.vertices[i + 1] - p.y, m.vertices[i + 2] - p.z));
        EXPECT_LE(nearest, radius * reach + 1e-4);
    }
}

// The convex radius is added to the stored size for what collides, and never shown or exported
TEST(HkxGeometry, ConvexRadiusGrowsABoxOnEverySide) {
    auto body = boxBody(100, 10);
    body.shape.halfExtents = {1, 2, 3, 0};
    body.shape.radius = 0.25f;
    const auto pr = fileWith({body});
    expectBounds(extractCollision(pr), {8.75f, -2.25f, -3.25f, 11.25f, 2.25f, 3.25f});
    CollisionMesh stored;
    stored.vertices = extractGeometry(pr).meshes.at(0).vertices;
    expectBounds(stored, {9, -2, -3, 11, 2, 3});
}

TEST(HkxGeometry, ConvexRadiusGrowsACubeHullToACube) {
    std::vector<Vector4> cube;
    for (int i = 0; i < 8; ++i) cube.push_back({i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f, 0});
    auto body = hullBody(cube);
    body.shape.radius = 0.25f;
    const auto mesh = extractCollision(fileWith({body}));
    expectBounds(mesh, {-1.25f, -1.25f, -1.25f, 1.25f, 1.25f, 1.25f});
    EXPECT_NEAR(volume(mesh), 2.5 * 2.5 * 2.5, 1e-4);
    expectGrown(mesh, cube, 0.25, 1.7321);
}

// A thin wedge: the planes of its two long sides meet far beyond its edge
TEST(HkxGeometry, ConvexRadiusKeepsASharpEdgeShort) {
    const std::vector<Vector4> wedge = {{0, 0, 0, 0}, {0, 0, 4, 0}, {10, 0, 0, 0}, {10, 0, 4, 0}, {10, 0.5f, 0, 0}, {10, 0.5f, 4, 0}};
    auto body = hullBody(wedge);
    body.shape.radius = 0.05f;
    const auto mesh = extractCollision(fileWith({body}));
    expectGrown(mesh, wedge, 0.05, 1.7501);
    EXPECT_NEAR(boundsOf(mesh)[1], -0.05, 1e-4);  // the flat side moves by the radius
    EXPECT_GT(boundsOf(mesh)[0], -0.0876);
}

// A plate, a line and a point get a thickness
TEST(HkxGeometry, ConvexRadiusGrowsAPlate) {
    for (const auto& points : {std::vector<Vector4>{{0, 1, 0, 0}, {4, 1, 0, 0}, {4, 1, 3, 0}, {0, 1, 3, 0}},
                               std::vector<Vector4>{{0, 1, 0, 0}, {4, 1, 0, 0}, {2, 1, 0, 0}}, std::vector<Vector4>{{1, 1, 1, 0}}}) {
        auto body = hullBody(points);
        body.shape.radius = 0.05f;
        const auto mesh = extractCollision(fileWith({body}));
        expectGrown(mesh, points, 0.05, 1.7501);
        const auto b = boundsOf(mesh);
        EXPECT_NEAR(b[1], 0.95, 1e-4);
        EXPECT_NEAR(b[4], 1.05, 1e-4);
        EXPECT_GT(volume(mesh), 0);
    }
}

// An object's scale is for the stored size; the convex radius comes after it. A box keeps its
// own, a hull and a cylinder get the default, and a capsule stays as it is.
TEST(HkxGeometry, ScaleComesBeforeTheRadius) {
    auto box = boxBody(100, 10);
    box.shape.radius = 0.25f;
    Transform world;
    world.translation = {100, 0, 0, 1};
    expectBounds(extractCollision(fileWith({box}), world, 3), {126.75f, -3.25f, -3.25f, 133.25f, 3.25f, 3.25f});

    auto hull = hullBody({{0, 0, 0, 0}, {1, 0, 0, 0}, {0, 1, 0, 0}, {1, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 1, 0}, {0, 1, 1, 0}, {1, 1, 1, 0}});
    hull.shape.radius = 0.25f;
    expectBounds(extractCollision(fileWith({hull})), {-0.25f, -0.25f, -0.25f, 1.25f, 1.25f, 1.25f});
    expectBounds(extractCollision(fileWith({hull}), {}, 1.000005f), {-0.25f, -0.25f, -0.25f, 1.25f, 1.25f, 1.25f});
    expectBounds(extractCollision(fileWith({hull}), {}, 2), {-0.05f, -0.05f, -0.05f, 2.05f, 2.05f, 2.05f});

    RigidBodyInfo round;
    round.dataOffset = 100;
    round.motion.motionState.transform.translation = {10, 0, 0, 1};
    round.shape.type = ShapeType::Cylinder;
    round.shape.radius = 0.25f;
    round.shape.cylRadius = 1;
    round.shape.vertexB = {0, 6, 0, 0};
    expectBounds(extractCollision(fileWith({round}), {}, 2), {17.95f, -0.05f, -2.05f, 22.05f, 12.05f, 2.05f});
    round.shape.type = ShapeType::Sphere;
    expectBounds(extractCollision(fileWith({round}), {}, 2), {19.5f, -0.5f, -0.5f, 20.5f, 0.5f, 0.5f});
    round.shape.type = ShapeType::Capsule;
    expectBounds(extractCollision(fileWith({round}), {}, 2), {19.75f, -0.25f, -0.25f, 20.25f, 6.25f, 0.25f});

    // Around a child, the place scales and the child follows its own rule
    RigidBodyInfo moved;
    moved.dataOffset = 100;
    moved.shape.type = ShapeType::ConvexTranslate;
    moved.shape.translation = {5, 0, 0, 0};
    moved.shape.children = {box.shape};
    expectBounds(extractCollision(fileWith({moved}), {}, 2), {7.75f, -2.25f, -2.25f, 12.25f, 2.25f, 2.25f});
}

// A triangle mesh stays where it is; its radius is there for who needs it
TEST(HkxGeometry, TriangleRadiusIsGivenNotAdded) {
    RigidBodyInfo rb;
    rb.dataOffset = 100;
    rb.shape.type = ShapeType::ExtendedMesh;
    rb.shape.meshRadius = 0.1f;
    rb.shape.planeEquations = {{0, 0, 0, 0}, {1, 0, 0, 0}, {0, 0, 1, 0}};
    rb.shape.triangles = {{0, 1, 2}};
    const auto shapes = extractCollisionShapes(fileWith({rb}), {}, 2);
    ASSERT_EQ(shapes.size(), 1u);
    EXPECT_FLOAT_EQ(shapes[0].triangleRadius, 0.1f);
    EXPECT_EQ(shapes[0].vertices, (std::vector<float>{0, 0, 0, 2, 0, 0, 0, 0, 2}));
}
