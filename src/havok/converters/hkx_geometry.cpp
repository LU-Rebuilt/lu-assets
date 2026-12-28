// hkx_geometry.cpp — Shared HKX geometry extraction.
//
// Extracts world-space triangle meshes from parsed HKX data (rigid body
// collision shapes + scene meshes).

#include "havok/converters/hkx_geometry.h"

#include "common/primitives/primitives.h"

#include <algorithm>
#include <string>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace Hkx {

// ---------------------------------------------------------------------------
// Transform math (same as gl_viewport::transformPoint/combineTransforms
// but self-contained here to avoid depending on the GL viewport library)
// ---------------------------------------------------------------------------

static std::array<float, 3> xformPt(const Transform& t, float x, float y, float z) {
    return {
        t.col0.x*x + t.col1.x*y + t.col2.x*z + t.translation.x,
        t.col0.y*x + t.col1.y*y + t.col2.y*z + t.translation.y,
        t.col0.z*x + t.col1.z*y + t.col2.z*z + t.translation.z
    };
}

static Transform xformCombine(const Transform& parent, const Transform& child) {
    Transform r;
    for (int row = 0; row < 3; row++) {
        float pRow[3];
        if (row==0) { pRow[0]=parent.col0.x; pRow[1]=parent.col1.x; pRow[2]=parent.col2.x; }
        else if (row==1) { pRow[0]=parent.col0.y; pRow[1]=parent.col1.y; pRow[2]=parent.col2.y; }
        else { pRow[0]=parent.col0.z; pRow[1]=parent.col1.z; pRow[2]=parent.col2.z; }
        float c0=pRow[0]*child.col0.x+pRow[1]*child.col0.y+pRow[2]*child.col0.z;
        float c1=pRow[0]*child.col1.x+pRow[1]*child.col1.y+pRow[2]*child.col1.z;
        float c2=pRow[0]*child.col2.x+pRow[1]*child.col2.y+pRow[2]*child.col2.z;
        if (row==0) { r.col0.x=c0; r.col1.x=c1; r.col2.x=c2; }
        else if (row==1) { r.col0.y=c0; r.col1.y=c1; r.col2.y=c2; }
        else { r.col0.z=c0; r.col1.z=c1; r.col2.z=c2; }
    }
    auto ct = xformPt(parent, child.translation.x, child.translation.y, child.translation.z);
    r.translation = {ct[0], ct[1], ct[2], 1.0f};
    return r;
}

static void addVertex(ExtractedMesh& m, const Transform& t, float x, float y, float z) {
    auto p = xformPt(t, x, y, z);
    m.vertices.push_back(p[0]); m.vertices.push_back(p[1]); m.vertices.push_back(p[2]);
}

// ---------------------------------------------------------------------------
// Collision shape extraction (recursive)
// ---------------------------------------------------------------------------

// Tessellate a box primitive into 12 triangles (6 faces x 2 tris)
static void tessellateBox(ExtractedMesh& m, const Transform& xform, const Vector4& halfExtents) {
    float hx = halfExtents.x, hy = halfExtents.y, hz = halfExtents.z;
    // 8 corners
    float corners[8][3] = {
        {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, {-hx,  hy, -hz},
        {-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz},
    };
    for (auto& c : corners) addVertex(m, xform, c[0], c[1], c[2]);
    // 6 faces, 2 triangles each (CCW winding)
    uint32_t faces[12][3] = {
        {0,2,1},{0,3,2}, {4,5,6},{4,6,7}, // -Z, +Z
        {0,1,5},{0,5,4}, {2,3,7},{2,7,6}, // -Y, +Y
        {0,4,7},{0,7,3}, {1,2,6},{1,6,5}, // -X, +X
    };
    for (auto& f : faces) {
        m.indices.push_back(f[0]); m.indices.push_back(f[1]); m.indices.push_back(f[2]);
    }
}

struct P { double x, y, z; };

static double dot(const P& a, const P& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static double length(const P& a) { return std::sqrt(dot(a, a)); }
static P sub(const P& a, const P& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static P cross(const P& a, const P& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static P times(const P& a, double by) { return {a.x * by, a.y * by, a.z * by}; }

// The convex hull of a set of points, as triangles of their numbers facing outward:
// a tetrahedron of points far apart, then again and again the point farthest
// outside, whose visible faces are replaced by faces from their rim to the point.
// Points in one plane give that polygon, facing both ways, and its rim in order;
// points in one line or place give nothing.
struct HullFaces {
    std::vector<std::array<int, 3>> triangles;
    std::vector<int> flatRim;
};

static HullFaces convexHull(const std::vector<P>& pts) {
    HullFaces out;
    const int count = static_cast<int>(pts.size());
    if (count < 3) return out;
    auto emit = [&](int a, int b, int c) { out.triangles.push_back({a, b, c}); };

    // What counts as "on the plane": a little more than the rounding of the stored floats
    double size = 0;
    for (const auto& p : pts) size = std::max({size, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    const double eps = size * 1e-6;

    auto farthest = [&](auto distance) {
        int best = 0;
        for (int i = 1; i < count; ++i) if (distance(pts[i]) > distance(pts[best])) best = i;
        return best;
    };
    const int i0 = farthest([&](const P& p) { return length(sub(p, pts[0])); });
    const int i1 = farthest([&](const P& p) { return length(sub(p, pts[i0])); });
    P along = sub(pts[i1], pts[i0]);
    if (length(along) <= eps) return out;  // all points in one place
    const double span = length(along);
    along = {along.x / span, along.y / span, along.z / span};
    auto fromLine = [&](const P& p) { return length(cross(along, sub(p, pts[i0]))); };
    const int i2 = farthest(fromLine);
    if (fromLine(pts[i2]) <= eps) return out;  // all points in one line
    P normal = cross(along, sub(pts[i2], pts[i0]));
    const double normalLength = length(normal);
    normal = {normal.x / normalLength, normal.y / normalLength, normal.z / normalLength};
    auto fromPlane = [&](const P& p) { return dot(normal, sub(p, pts[i0])); };
    const int i3 = farthest([&](const P& p) { return std::abs(fromPlane(p)); });

    if (std::abs(fromPlane(pts[i3])) <= eps) {  // flat
        const P side = cross(normal, along);
        auto u = [&](int i) { return dot(along, sub(pts[i], pts[i0])); };
        auto v = [&](int i) { return dot(side, sub(pts[i], pts[i0])); };
        std::vector<int> order(static_cast<size_t>(count)), rim;
        for (int i = 0; i < count; ++i) order[static_cast<size_t>(i)] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return std::pair(u(a), v(a)) < std::pair(u(b), v(b)); });
        for (int half = 0; half < 2; ++half) {  // the lower side, then the upper side back
            const size_t start = rim.size();
            for (int i : order) {
                while (rim.size() >= start + 2) {
                    const int a = rim[rim.size() - 2], b = rim.back();
                    if ((u(b) - u(a)) * (v(i) - v(a)) - (v(b) - v(a)) * (u(i) - u(a)) > 0) break;
                    rim.pop_back();
                }
                rim.push_back(i);
            }
            rim.pop_back();
            std::reverse(order.begin(), order.end());
        }
        for (size_t i = 2; i < rim.size(); ++i) {
            emit(rim[0], rim[i - 1], rim[i]);
            emit(rim[0], rim[i], rim[i - 1]);
        }
        out.flatRim = std::move(rim);
        return out;
    }

    struct Face {
        std::array<int, 3> v;
        P n;                  // unit length, or 0 for a face without area
        int far = -1;         // the point farthest outside, and how far
        double distance = 0;
        bool gone = false;
    };
    std::vector<Face> faces;
    std::vector<bool> used(static_cast<size_t>(count), false);
    std::map<std::pair<int, int>, size_t> faceAt;  // by its directed edges
    auto addFace = [&](int a, int b, int c) {
        Face f{{a, b, c}, cross(sub(pts[b], pts[a]), sub(pts[c], pts[a]))};
        const double l = length(f.n);
        f.n = l > 0 ? P{f.n.x / l, f.n.y / l, f.n.z / l} : P{0, 0, 0};
        for (int i = 0; i < count; ++i) {
            const double d = dot(f.n, sub(pts[i], pts[a]));
            if (!used[static_cast<size_t>(i)] && d > f.distance) { f.far = i; f.distance = d; }
        }
        for (int k = 0; k < 3; ++k) faceAt[{f.v[k], f.v[(k + 1) % 3]}] = faces.size();
        faces.push_back(f);
    };
    for (int i : {i0, i1, i2, i3}) used[static_cast<size_t>(i)] = true;
    const bool above = fromPlane(pts[i3]) > 0;  // the first face looks away from i3
    const int b = above ? i2 : i1, c = above ? i1 : i2;
    addFace(i0, b, c);
    addFace(b, i0, i3);
    addFace(c, b, i3);
    addFace(i0, c, i3);

    for (;;) {
        size_t from = faces.size();
        for (size_t i = 0; i < faces.size(); ++i)
            if (!faces[i].gone && faces[i].distance > eps && (from == faces.size() || faces[i].distance > faces[from].distance)) from = i;
        if (from == faces.size()) break;
        const int p = faces[from].far;
        used[static_cast<size_t>(p)] = true;

        // The faces the point sees, from neighbour to neighbour, and their rim
        std::vector<size_t> visible{from};
        std::vector<std::pair<int, int>> rim;
        faces[from].gone = true;
        for (size_t k = 0; k < visible.size(); ++k) {
            const auto v = faces[visible[k]].v;
            for (int e = 0; e < 3; ++e) {
                const int a = v[e], z = v[(e + 1) % 3];
                const size_t next = faceAt.at({z, a});
                Face& f = faces[next];
                if (f.gone) continue;
                const bool flat = f.n.x == 0 && f.n.y == 0 && f.n.z == 0;
                if (flat || dot(f.n, sub(pts[p], pts[f.v[0]])) > 0) { f.gone = true; visible.push_back(next); }
            }
        }
        for (size_t i : visible) for (int e = 0; e < 3; ++e) {
            const std::pair<int, int> edge{faces[i].v[e], faces[i].v[(e + 1) % 3]};
            if (!faces[faceAt.at({edge.second, edge.first})].gone) rim.push_back(edge);
        }
        for (const auto& [a, z] : rim) addFace(a, z, p);
    }

    for (const auto& f : faces) if (!f.gone) emit(f.v[0], f.v[1], f.v[2]);
    return out;
}

// The points of a hull grown by its convex radius: what a ball of that radius covers when its
// centre goes everywhere in the hull. The hull of the returned points is the grown shape.
//
// The exact shape has round edges and corners. This moves every face out by exactly the radius
// and lets the faces around a stored corner meet, so the rounded shape is covered and a cube
// stays a cube. Where they would meet far out, at a sharp edge or corner, there is no limit to
// how far. So a new corner farther out than a cube's is cut off by a plane that touches the
// ball, again until none is left: nothing is farther than 1.75 radii from the stored shape.
static std::vector<P> growHull(const std::vector<P>& pts, double radius) {
    const HullFaces hull = convexHull(pts);

    // The unit directions of the faces around each corner, each one once
    auto add = [](std::vector<P>& to, const P& n) {
        const double l = length(n);
        if (!(l > 0)) return false;
        const P u = times(n, 1 / l);
        for (const auto& d : to) if (dot(d, u) > 0.99999) return false;  // within 0.3 degrees
        to.push_back(u);
        return true;
    };
    std::map<int, std::vector<P>> around;
    for (const auto& [a, b, c] : hull.triangles) {
        const P n = cross(sub(pts[b], pts[a]), sub(pts[c], pts[a]));
        for (int i : {a, b, c}) add(around[i], n);
    }
    for (size_t i = 0; i < hull.flatRim.size(); ++i) {  // a plate: its rim moves out too
        const int a = hull.flatRim[i], b = hull.flatRim[(i + 1) % hull.flatRim.size()];
        const int c = hull.flatRim[(i + 2) % hull.flatRim.size()];
        const P along = sub(pts[b], pts[a]);
        P out = cross(along, cross(along, sub(pts[c], pts[a])));  // in the plate, away from the next corner
        for (int k : {a, b}) add(around[k], out);
    }
    if (hull.triangles.empty())  // a line or a point
        for (size_t i = 0; i < pts.size(); ++i) around[static_cast<int>(i)];

    std::vector<P> grown;
    for (auto& [i, directions] : around) {
        // The new corners, as if the radius were 1 and the stored corner the origin: where planes
        // at distance 1 in these directions meet. The hull of the directions and the origin has
        // a triangle for each. Those through the origin are the open side, into the shape.
        std::vector<P> corners;
        bool axes = false;
        for (int round = 0; round < 64; ++round) {
            corners.clear();
            std::vector<P> points = directions, far;
            points.push_back({0, 0, 0});
            for (const auto& [a, b, c] : convexHull(points).triangles) {
                const P n = cross(sub(points[b], points[a]), sub(points[c], points[a]));
                const double distance = dot(n, points[a]);
                if (!(distance > 1e-5 * length(n))) continue;
                corners.push_back(times(n, 1 / distance));
                if (length(corners.back()) > 1.75) far.push_back(n);
            }
            if (corners.empty() && !axes) {  // a corner in a face or an edge: a cube around the ball
                axes = true;
                for (const P& n : {P{1, 0, 0}, P{-1, 0, 0}, P{0, 1, 0}, P{0, -1, 0}, P{0, 0, 1}, P{0, 0, -1}}) add(directions, n);
                continue;
            }
            bool cut = false;
            for (const auto& n : far) cut = add(directions, n) || cut;
            if (!cut) break;
        }
        const P& p = pts[static_cast<size_t>(i)];
        for (const auto& c : corners) grown.push_back({p.x + radius * c.x, p.y + radius * c.y, p.z + radius * c.z});
    }
    return grown;
}

// hkpConvexVerticesShape stores its vertices SIMD-transposed (FourTransposedPoints: xs/ys/zs
// each hold four vertices' components) and does not store faces, so we compute the hull.
static void tessellateConvexHull(ExtractedMesh& m, const Transform& xform,
                                 const std::vector<FourTransposedPoints>& transposed,
                                 int numVertices, double radius) {
    std::vector<P> pts;
    pts.reserve(static_cast<size_t>(std::max(numVertices, 0)));
    for (const auto& ftp : transposed) {
        const float xs[4] = {ftp.xs.x, ftp.xs.y, ftp.xs.z, ftp.xs.w};
        const float ys[4] = {ftp.ys.x, ftp.ys.y, ftp.ys.z, ftp.ys.w};
        const float zs[4] = {ftp.zs.x, ftp.zs.y, ftp.zs.z, ftp.zs.w};
        for (int i = 0; i < 4 && static_cast<int>(pts.size()) < numVertices; ++i) {
            pts.push_back({xs[i], ys[i], zs[i]});
        }
    }
    if (radius > 0) pts = growHull(pts, radius);
    for (const auto& triangle : convexHull(pts).triangles) {
        const uint32_t base = static_cast<uint32_t>(m.vertices.size() / 3);
        for (int i : triangle)
            addVertex(m, xform, static_cast<float>(pts[i].x), static_cast<float>(pts[i].y), static_cast<float>(pts[i].z));
        for (uint32_t k = 0; k < 3; ++k) m.indices.push_back(base + k);
    }
}

// A generated primitive as a mesh of the given shape
static void addPrimitive(std::vector<ExtractedMesh>& out, ShapeType type, const Transform& xform,
                         const lu::assets::PrimitiveMesh& primitive) {
    if (primitive.indices.empty()) return;
    ExtractedMesh m;
    m.shapeType = type;
    for (size_t i = 0; i + 2 < primitive.vertices.size(); i += 3)
        addVertex(m, xform, primitive.vertices[i], primitive.vertices[i + 1], primitive.vertices[i + 2]);
    m.indices = primitive.indices;
    out.push_back(std::move(m));
}

// Which size a shape gets. The client collides with boxes, convex vertices shapes and cylinders
// as stored plus the shape's convex radius on every side. Viewers and exporters show and write
// the stored size: that is the default.
//
// For an object with a scale, the client makes its shapes anew: sizes, vertices and places times
// the scale, and then a convex radius that the scale does not change. A box keeps the stored one,
// a convex vertices shape and a cylinder get the default. A sphere's radius is its size and grows
// too. A capsule is not made anew: it only moves with the object. Shapes are built here in the
// file's units and scaled with everything else afterwards, so what must not grow is divided.
struct Margin {
    bool colliding = false;
    double scale = 1;
    double of(const ShapeInfo& shape) const {
        if (!colliding) return 0;
        const bool anew = scale != 1 && (shape.type == ShapeType::ConvexVertices || shape.type == ShapeType::Cylinder);
        const double radius = anew ? 0.05 : shape.radius;
        return radius > 0 ? radius / scale : 0;
    }
};

static void extractShape(std::vector<ExtractedMesh>& out, int& shapeCount,
                          const ShapeInfo& shape, const Transform& parentXform, const Margin& margin = {}) {
    if (shape.type == ShapeType::Unknown) return;
    shapeCount++;

    // Box primitive: tessellate into triangles
    if (shape.type == ShapeType::Box) {
        ExtractedMesh m;
        m.shapeType = ShapeType::Box;
        const float r = static_cast<float>(margin.of(shape));
        tessellateBox(m, parentXform, {shape.halfExtents.x + r, shape.halfExtents.y + r, shape.halfExtents.z + r, 0});
        if (!m.indices.empty()) out.push_back(std::move(m));
    }

    // Round shapes, as the shared generators draw them. A sphere's or capsule's radius is its
    // size already.
    const float endA[3] = {shape.vertexA.x, shape.vertexA.y, shape.vertexA.z};
    const float endB[3] = {shape.vertexB.x, shape.vertexB.y, shape.vertexB.z};
    if (shape.type == ShapeType::Sphere && shape.radius > 0)
        addPrimitive(out, shape.type, parentXform, lu::assets::generate_sphere(0, 0, 0, shape.radius));
    if (shape.type == ShapeType::Capsule && shape.radius > 0) {
        const float by = static_cast<float>(1 / margin.scale);
        const float a[3] = {endA[0] * by, endA[1] * by, endA[2] * by}, b[3] = {endB[0] * by, endB[1] * by, endB[2] * by};
        addPrimitive(out, shape.type, parentXform, lu::assets::generate_capsule(a, b, shape.radius * by));
    }
    if (shape.type == ShapeType::Cylinder && shape.cylRadius > 0) {
        // The convex radius makes a cylinder longer at both ends and thicker
        const double r = margin.of(shape);
        const P a{endA[0], endA[1], endA[2]}, b{endB[0], endB[1], endB[2]};
        const double height = length(sub(b, a));
        const P end = height > 0 ? times(sub(b, a), r / height) : P{0, 0, 0};
        const float grownA[3] = {static_cast<float>(a.x - end.x), static_cast<float>(a.y - end.y), static_cast<float>(a.z - end.z)};
        const float grownB[3] = {static_cast<float>(b.x + end.x), static_cast<float>(b.y + end.y), static_cast<float>(b.z + end.z)};
        addPrimitive(out, shape.type, parentXform, lu::assets::generate_cylinder(grownA, grownB, static_cast<float>(shape.cylRadius + r)));
    }

    // Convex-vertices hull: compute the hull from the stored (transposed) points.
    if (shape.type == ShapeType::ConvexVertices && !shape.rotatedVertices.empty()) {
        ExtractedMesh m;
        m.shapeType = ShapeType::ConvexVertices;
        tessellateConvexHull(m, parentXform, shape.rotatedVertices, shape.numVertices, margin.of(shape));
        if (!m.indices.empty()) out.push_back(std::move(m));
    }

    // Mesh shapes: planeEquations as vertices + triangles. The client collides
    // with each triangle at the mesh's own radius. The triangles stay where they are, and the
    // caller gets the radius.
    if (!shape.triangles.empty() && !shape.planeEquations.empty()) {
        ExtractedMesh m;
        m.shapeType = shape.type;
        m.triangleRadius = shape.type == ShapeType::Triangle ? shape.radius : shape.meshRadius;
        m.vertices.reserve(shape.planeEquations.size() * 3);
        for (const auto& v : shape.planeEquations)
            addVertex(m, parentXform, v.x, v.y, v.z);
        for (const auto& tri : shape.triangles) {
            if (tri.a < shape.planeEquations.size() && tri.b < shape.planeEquations.size() &&
                tri.c < shape.planeEquations.size()) {
                m.indices.push_back(tri.a); m.indices.push_back(tri.b); m.indices.push_back(tri.c);
            }
        }
        if (!m.indices.empty()) out.push_back(std::move(m));
    }

    // Compressed mesh
    if (shape.compressedMesh) {
        const auto& cm = *shape.compressedMesh;
        for (const auto& chunk : cm.chunks) {
            Transform cx = parentXform;
            if (chunk.transformIndex != 0xFFFF && chunk.transformIndex < cm.transforms.size())
                cx = xformCombine(parentXform, cm.transforms[chunk.transformIndex]);
            ExtractedMesh m;
            m.shapeType = ShapeType::CompressedMesh;
            int nv = static_cast<int>(chunk.vertices.size()) / 3;
            for (int i = 0; i < nv; i++) {
                float lx = chunk.offset.x + chunk.vertices[i*3] * cm.error;
                float ly = chunk.offset.y + chunk.vertices[i*3+1] * cm.error;
                float lz = chunk.offset.z + chunk.vertices[i*3+2] * cm.error;
                addVertex(m, cx, lx, ly, lz);
            }
            for (auto idx : chunk.indices) m.indices.push_back(static_cast<uint32_t>(idx));
            if (!m.vertices.empty() && !m.indices.empty()) out.push_back(std::move(m));
        }
        if (!cm.bigTriangles.empty() && !cm.bigVertices.empty()) {
            ExtractedMesh m;
            m.shapeType = ShapeType::CompressedMesh;
            for (auto& v : cm.bigVertices) addVertex(m, parentXform, v.x, v.y, v.z);
            for (auto& bt : cm.bigTriangles) {
                m.indices.push_back(bt.a); m.indices.push_back(bt.b); m.indices.push_back(bt.c);
            }
            if (!m.indices.empty()) out.push_back(std::move(m));
        }
    }

    // Recurse into children with appropriate transform
    for (const auto& child : shape.children) {
        Transform childXform = parentXform;
        if (shape.type == ShapeType::Transform || shape.type == ShapeType::ConvexTransform)
            childXform = xformCombine(parentXform, shape.childTransform);
        else if (shape.type == ShapeType::ConvexTranslate) {
            Transform xlate; xlate.translation = shape.translation; xlate.translation.w = 1.0f;
            childXform = xformCombine(parentXform, xlate);
        }
        extractShape(out, shapeCount, child, childXform, margin);
    }
}

// ---------------------------------------------------------------------------
// Scene mesh extraction (node hierarchy walk)
// ---------------------------------------------------------------------------

static void walkNode(std::vector<ExtractedMesh>& out, int& sceneMeshCount,
                      const SceneInfo& scene, int nodeIndex, const Transform& parentXform) {
    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(scene.nodes.size())) return;
    const auto& node = scene.nodes[nodeIndex];
    Transform worldXform = xformCombine(parentXform, node.transform);

    if (node.meshIndex >= 0 && node.meshIndex < static_cast<int>(scene.meshes.size())) {
        const auto& mesh = scene.meshes[node.meshIndex];
        bool hasNonzero = false;
        for (const auto& v : mesh.vertices)
            if (std::abs(v.x)>1e-6f||std::abs(v.y)>1e-6f||std::abs(v.z)>1e-6f) { hasNonzero=true; break; }
        if (hasNonzero && !mesh.vertices.empty() && !mesh.triangles.empty()) {
            ExtractedMesh em;
            em.shapeType = ShapeType::Unknown;
            em.isSceneMesh = true;
            em.label = "Scene node: " + node.name + " (mesh " + std::to_string(node.meshIndex) +
                ", " + std::to_string(mesh.vertices.size()) + " verts)";
            for (const auto& v : mesh.vertices) addVertex(em, worldXform, v.x, v.y, v.z);
            if (!mesh.normals.empty()) {
                for (const auto& n : mesh.normals) {
                    // Transform normal by rotation only (no translation)
                    auto rn = xformPt(worldXform, n.x, n.y, n.z);
                    auto o = xformPt(worldXform, 0, 0, 0);
                    em.normals.push_back(rn[0]-o[0]); em.normals.push_back(rn[1]-o[1]); em.normals.push_back(rn[2]-o[2]);
                }
            }
            for (const auto& tri : mesh.triangles) {
                if (tri.a<mesh.vertices.size()&&tri.b<mesh.vertices.size()&&tri.c<mesh.vertices.size()) {
                    em.indices.push_back(tri.a); em.indices.push_back(tri.b); em.indices.push_back(tri.c);
                }
            }
            sceneMeshCount++;
            out.push_back(std::move(em));
        }
    }
    for (int childIdx : node.childIndices)
        walkNode(out, sceneMeshCount, scene, childIdx, worldXform);
}

static void extractSceneMeshes(std::vector<ExtractedMesh>& out, int& sceneMeshCount,
                                 const SceneInfo& scene, const Transform& rootXform) {
    if (scene.meshes.empty()) return;
    if (scene.rootNodeIndex >= 0 && scene.rootNodeIndex < static_cast<int>(scene.nodes.size())) {
        walkNode(out, sceneMeshCount, scene, scene.rootNodeIndex, rootXform);
    } else {
        // No node hierarchy — apply root transform to all meshes
        for (size_t mi = 0; mi < scene.meshes.size(); mi++) {
            const auto& mesh = scene.meshes[mi];
            if (mesh.vertices.empty() || mesh.triangles.empty()) continue;
            ExtractedMesh em;
            em.shapeType = ShapeType::Unknown;
            em.isSceneMesh = true;
            char buf[128];
            snprintf(buf, sizeof(buf), "Scene mesh %zu (%zu verts, %zu tris)",
                mi, mesh.vertices.size(), mesh.triangles.size());
            em.label = buf;
            for (const auto& v : mesh.vertices) addVertex(em, rootXform, v.x, v.y, v.z);
            for (const auto& tri : mesh.triangles) {
                if (tri.a<mesh.vertices.size()&&tri.b<mesh.vertices.size()&&tri.c<mesh.vertices.size())
                    { em.indices.push_back(tri.a); em.indices.push_back(tri.b); em.indices.push_back(tri.c); }
            }
            sceneMeshCount++;
            out.push_back(std::move(em));
        }
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

static void collectOffsets(const ShapeInfo& shape, std::set<uint32_t>& offsets) {
    if (shape.dataOffset != 0) offsets.insert(shape.dataOffset);
    for (const auto& child : shape.children) collectOffsets(child, offsets);
}

// Every rigid body of the file, once. The packfile and tagged readers list a body up to three
// times: alone, in its physics system, and in the physics data that has the system. dataOffset
// tells which are the same. The XML reader leaves it 0 and lists each body only once.
static std::vector<const RigidBodyInfo*> rigidBodiesOf(const ParseResult& result) {
    std::vector<const RigidBodyInfo*> bodies;
    for (const auto& sys : result.physicsSystems) for (const auto& rb : sys.rigidBodies) bodies.push_back(&rb);
    for (const auto& pd : result.physicsData) for (const auto& sys : pd.systems) for (const auto& rb : sys.rigidBodies) bodies.push_back(&rb);
    for (const auto& rb : result.rigidBodies) bodies.push_back(&rb);
    std::stable_sort(bodies.begin(), bodies.end(), [](auto* a, auto* b) { return a->dataOffset < b->dataOffset; });
    bodies.erase(std::unique(bodies.begin(), bodies.end(), [](auto* a, auto* b) { return a->dataOffset != 0 && a->dataOffset == b->dataOffset; }), bodies.end());
    return bodies;
}

ExtractionResult extractGeometry(const ParseResult& result) {
    ExtractionResult out;

    const auto bodies = rigidBodiesOf(result);
    out.rigidBodyCount = static_cast<int>(bodies.size());

    std::set<uint32_t> renderedOffsets;
    for (auto* rb : bodies) {
        if (rb->shape.type != ShapeType::Unknown) {
            size_t before = out.meshes.size();
            extractShape(out.meshes, out.shapeCount, rb->shape, rb->motion.motionState.transform);
            collectOffsets(rb->shape, renderedOffsets);
            for (size_t i = before; i < out.meshes.size(); i++) {
                char buf[256];
                snprintf(buf, sizeof(buf), "RB shape: %s (pos %.1f,%.1f,%.1f)",
                    rb->shape.className.c_str(), rb->position.x, rb->position.y, rb->position.z);
                out.meshes[i].label = buf;
            }
        }
    }

    // Standalone shapes
    Transform standalone;
    if (result.rigidBodies.size() == 1) {
        auto& t = result.rigidBodies[0].motion.motionState.transform;
        if (std::abs(t.translation.x)>0.001f||std::abs(t.translation.y)>0.001f||std::abs(t.translation.z)>0.001f)
            standalone = t;
    }
    for (auto& shape : result.shapes) {
        if (renderedOffsets.count(shape.dataOffset)) continue;
        bool skip = false;
        for (auto* rb : bodies) {
            if (rb->shape.type==ShapeType::Unknown) continue;
            if (shape.className==rb->shape.className){skip=true;break;}
            for(auto&c:rb->shape.children){if(shape.className==c.className&&shape.numVertices==c.numVertices&&shape.numTriangles==c.numTriangles){skip=true;break;}}
            if(skip)break;
        }
        if (skip) continue;
        size_t before = out.meshes.size();
        extractShape(out.meshes, out.shapeCount, shape, standalone);
        for (size_t i = before; i < out.meshes.size(); i++)
            out.meshes[i].label = "Standalone: " + shape.className;
    }

    // Scene meshes
    Transform sceneRoot; // identity
    for (const auto& scene : result.scenes)
        extractSceneMeshes(out.meshes, out.sceneMeshCount, scene, sceneRoot);

    return out;
}

std::vector<ExtractedMesh> extractCollisionShapes(const ParseResult& result, const Transform& worldTransform, float scale) {
    std::vector<ExtractedMesh> out;
    if (!(scale > 0)) return out;

    // What the client takes: the first physics system of the file's hkpPhysicsData. The other
    // systems, bodies in no system and the scene never collide, and nothing stands in for them.
    if (result.physicsData.empty() || result.physicsData[0].systems.empty()) return out;

    // Closer to 1 than this the client takes the shapes as they are
    if (std::abs(scale - 1) <= 0.00001f) scale = 1;
    Transform world = worldTransform;
    for (Vector4* column : {&world.col0, &world.col1, &world.col2}) *column = {column->x * scale, column->y * scale, column->z * scale, 0};
    const Margin margin{true, scale};
    int count = 0;
    for (const auto& rb : result.physicsData[0].systems[0].rigidBodies) {
        const size_t before = out.size();
        extractShape(out, count, rb.shape, xformCombine(world, rb.motion.motionState.transform), margin);
        for (size_t i = before; i < out.size(); ++i) out[i].label = rb.shape.className;
    }
    return out;
}

CollisionMesh extractCollision(const ParseResult& result, const Transform& worldTransform, float scale) {
    CollisionMesh out;
    for (const auto& m : extractCollisionShapes(result, worldTransform, scale)) {
        const uint32_t base = static_cast<uint32_t>(out.vertices.size() / 3);
        out.vertices.insert(out.vertices.end(), m.vertices.begin(), m.vertices.end());
        for (auto idx : m.indices) out.indices.push_back(base + idx);
    }
    return out;
}

} // namespace Hkx
