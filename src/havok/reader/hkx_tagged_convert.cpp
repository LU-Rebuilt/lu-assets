// Tagged format object conversion.
//
// Turns the objects HkxTaggedReader read into the same ParseResult a binary
// packfile gives: every shape, rigid body, physics system, physics data,
// root container and scene, each read the way hkx_binary_reader.cpp reads
// the packfile version of that class. The member names are Havok's own (an
// LU tagged file's type table equals one client class table, almost always
// 7.1's), so the same paths apply.
//
// Things that differ from a packfile:
// - An object's "offset" fields (ShapeInfo::dataOffset, rigidBodyOffsets,
//   NamedVariant::objectOffset, ...) hold its tagged object id instead.
// - Members left out of the stream are zero: Havok writes only nonzero
//   members.
// - hkVector4 arrays may store 3 components (when every w is 0); the reader
//   fills w with 0.

#include "havok/reader/hkx_tagged_reader.h"
#include "havok/classes/hk_classes.h"
#include "havok/classes/hk_ufloat8.h"

#include <cstring>
#include <algorithm>

namespace Hkx {

namespace {
constexpr int kMaxShapeDepth = 64;

Vector4 ToVec4(const std::vector<float>& f) {
    Vector4 v;
    if (f.size() > 0) v.x = f[0];
    if (f.size() > 1) v.y = f[1];
    if (f.size() > 2) v.z = f[2];
    if (f.size() > 3) v.w = f[3];
    return v;
}

ShapeType ClassifyTaggedShape(const std::string& className) {
    if (className == "hkpBoxShape") return ShapeType::Box;
    if (className == "hkpSphereShape") return ShapeType::Sphere;
    if (className == "hkpCapsuleShape") return ShapeType::Capsule;
    if (className == "hkpCylinderShape") return ShapeType::Cylinder;
    if (className == "hkpConvexVerticesShape") return ShapeType::ConvexVertices;
    if (className == "hkpConvexTransformShape") return ShapeType::ConvexTransform;
    if (className == "hkpConvexTranslateShape") return ShapeType::ConvexTranslate;
    if (className == "hkpMoppBvTreeShape") return ShapeType::Mopp;
    if (className == "hkpListShape") return ShapeType::List;
    if (className == "hkpTransformShape") return ShapeType::Transform;
    if (className == "hkpTriangleShape") return ShapeType::Triangle;
    if (className == "hkpBvTreeShape") return ShapeType::BvTree;
    if (className == "hkpCompressedMeshShape") return ShapeType::CompressedMesh;
    if (className == "hkpExtendedMeshShape") return ShapeType::ExtendedMesh;
    if (className == "hkpStorageExtendedMeshShape") return ShapeType::ExtendedMesh;
    if (className == "hkpSimpleMeshShape") return ShapeType::SimpleContainer;
    return ShapeType::Unknown;
}
} // namespace

// --- Member access ---

const TaggedObject* HkxTaggedReader::ResolveObject(int refId) const {
    if (refId <= 0 || refId > static_cast<int>(m_Objects.size())) return nullptr;
    return &m_Objects[refId - 1];
}

const TaggedValue* HkxTaggedReader::Find(const TaggedObject& obj, std::string_view path) const {
    const TaggedObject* cur = &obj;
    while (true) {
        size_t dot = path.find('.');
        std::string name(path.substr(0, dot));
        auto it = cur->fields.find(name);
        if (it == cur->fields.end()) return nullptr;
        if (dot == std::string_view::npos) return &it->second;
        auto* ref = std::get_if<int>(&it->second.data);
        cur = ref ? ResolveObject(*ref) : nullptr;
        if (!cur) return nullptr;
        path.remove_prefix(dot + 1);
    }
}

float HkxTaggedReader::GetReal(const TaggedObject& obj, std::string_view path) const {
    const TaggedValue* v = Find(obj, path);
    if (!v) return 0.0f;
    if (auto* d = std::get_if<double>(&v->data)) return static_cast<float>(*d);
    if (auto* i = std::get_if<int64_t>(&v->data)) return static_cast<float>(*i);
    return 0.0f;
}

int64_t HkxTaggedReader::GetInt(const TaggedObject& obj, std::string_view path) const {
    const TaggedValue* v = Find(obj, path);
    if (!v) return 0;
    if (auto* i = std::get_if<int64_t>(&v->data)) return *i;
    return 0;
}

std::string HkxTaggedReader::GetString(const TaggedObject& obj, std::string_view path) const {
    const TaggedValue* v = Find(obj, path);
    if (!v) return "";
    if (auto* s = std::get_if<std::string>(&v->data)) return *s;
    return "";
}

std::vector<float> HkxTaggedReader::GetFloats(const TaggedObject& obj, std::string_view path) const {
    const TaggedValue* v = Find(obj, path);
    if (!v) return {};
    if (auto* f = std::get_if<std::vector<float>>(&v->data)) return *f;
    return {};
}

Vector4 HkxTaggedReader::GetVec4(const TaggedObject& obj, std::string_view path) const {
    return ToVec4(GetFloats(obj, path));
}

Transform HkxTaggedReader::GetTransform(const TaggedObject& obj, std::string_view path) const {
    Transform t;
    std::vector<float> f = GetFloats(obj, path);
    if (f.size() >= 16) {
        t.col0 = {f[0], f[1], f[2], f[3]};
        t.col1 = {f[4], f[5], f[6], f[7]};
        t.col2 = {f[8], f[9], f[10], f[11]};
        t.translation = {f[12], f[13], f[14], f[15]};
    } else {
        t.col0 = {0, 0, 0, 0};
        t.col1 = {0, 0, 0, 0};
        t.col2 = {0, 0, 0, 0};
        t.translation = {0, 0, 0, 0};
    }
    return t;
}

const TaggedObject* HkxTaggedReader::GetObject(const TaggedObject& obj, std::string_view path) const {
    const TaggedValue* v = Find(obj, path);
    if (!v) return nullptr;
    auto* ref = std::get_if<int>(&v->data);
    return ref ? ResolveObject(*ref) : nullptr;
}

const TaggedArray* HkxTaggedReader::GetArray(const TaggedObject& obj, std::string_view path) const {
    const TaggedValue* v = Find(obj, path);
    return v ? std::get_if<TaggedArray>(&v->data) : nullptr;
}

std::vector<const TaggedObject*> HkxTaggedReader::GetObjects(const TaggedObject& obj, std::string_view path) const {
    std::vector<const TaggedObject*> out;
    if (const auto* arr = GetArray(obj, path)) {
        for (const auto& v : *arr) {
            auto* ref = std::get_if<int>(&v.data);
            out.push_back(ref ? ResolveObject(*ref) : nullptr);
        }
    }
    return out;
}

std::vector<int64_t> HkxTaggedReader::GetInts(const TaggedObject& obj, std::string_view path) const {
    std::vector<int64_t> out;
    if (const auto* arr = GetArray(obj, path)) {
        for (const auto& v : *arr) {
            auto* i = std::get_if<int64_t>(&v.data);
            out.push_back(i ? *i : 0);
        }
    }
    return out;
}

std::vector<uint8_t> HkxTaggedReader::GetBytes(const TaggedObject& obj, std::string_view path) const {
    const TaggedValue* v = Find(obj, path);
    if (!v) return {};
    if (auto* b = std::get_if<std::vector<uint8_t>>(&v->data)) return *b;
    return {};
}

std::string_view HkxTaggedReader::EnumName(const TaggedObject& obj, std::string_view member, int64_t value) const {
    if (!m_Registry) return {};
    auto ref = m_Registry->FindMember(obj.typeName, member);
    if (!ref || !ref.member->enum_def) return {};
    const char* n = ref.member->enum_def->NameOf(static_cast<int32_t>(value));
    return n ? std::string_view(n) : std::string_view();
}

// --- Shapes ---

ShapeInfo HkxTaggedReader::ConvertShape(const TaggedObject& obj, int depth) {
    ShapeInfo shape;
    shape.dataOffset = static_cast<uint32_t>(obj.id);
    shape.className = obj.typeName;
    shape.type = ClassifyTaggedShape(obj.typeName);
    if (shape.type == ShapeType::Unknown || depth > kMaxShapeDepth) return shape;

    shape.userData = static_cast<uint32_t>(GetInt(obj, "userData"));
    shape.radius = GetReal(obj, "radius");
    shape.disableWelding = GetInt(obj, "disableWelding") != 0;
    shape.collectionType = static_cast<uint8_t>(GetInt(obj, "collectionType"));

    auto addChild = [&](const TaggedObject* child) {
        if (child) shape.children.push_back(ConvertShape(*child, depth + 1));
    };

    switch (shape.type) {
    case ShapeType::Box:
        shape.halfExtents = GetVec4(obj, "halfExtents");
        break;
    case ShapeType::Sphere:
        break;
    case ShapeType::Capsule:
        shape.vertexA = GetVec4(obj, "vertexA");
        shape.vertexB = GetVec4(obj, "vertexB");
        break;
    case ShapeType::Cylinder:
        shape.cylRadius = GetReal(obj, "cylRadius");
        shape.cylBaseRadiusFactor = GetReal(obj, "cylBaseRadiusFactorForHeightFieldCollisions");
        shape.vertexA = GetVec4(obj, "vertexA");
        shape.vertexB = GetVec4(obj, "vertexB");
        shape.perpendicular1 = GetVec4(obj, "perpendicular1");
        shape.perpendicular2 = GetVec4(obj, "perpendicular2");
        break;
    case ShapeType::Triangle:
        shape.planeEquations = {GetVec4(obj, "vertexA"), GetVec4(obj, "vertexB"), GetVec4(obj, "vertexC")};
        shape.triangles.push_back({0, 1, 2});
        shape.numVertices = 3;
        shape.numTriangles = 1;
        break;
    case ShapeType::ConvexVertices: {
        shape.aabbHalfExtents = GetVec4(obj, "aabbHalfExtents");
        shape.aabbCenter = GetVec4(obj, "aabbCenter");
        shape.halfExtents = shape.aabbHalfExtents;
        shape.aabbMin = {shape.aabbCenter.x - shape.aabbHalfExtents.x, shape.aabbCenter.y - shape.aabbHalfExtents.y,
                         shape.aabbCenter.z - shape.aabbHalfExtents.z, 0};
        shape.aabbMax = {shape.aabbCenter.x + shape.aabbHalfExtents.x, shape.aabbCenter.y + shape.aabbHalfExtents.y,
                         shape.aabbCenter.z + shape.aabbHalfExtents.z, 0};
        shape.numVertices = static_cast<int32_t>(GetInt(obj, "numVertices"));
        for (const TaggedObject* fv : GetObjects(obj, "rotatedVertices")) {
            if (!fv) continue;
            shape.rotatedVertices.push_back({GetVec4(*fv, "x"), GetVec4(*fv, "y"), GetVec4(*fv, "z")});
        }
        if (const auto* pe = GetArray(obj, "planeEquations")) {
            for (const auto& v : *pe) {
                if (auto* f = std::get_if<std::vector<float>>(&v.data)) shape.planeEquations.push_back(ToVec4(*f));
            }
        }
        break;
    }
    case ShapeType::ConvexTransform:
        addChild(GetObject(obj, "childShape.childShape"));
        shape.childTransform = GetTransform(obj, "transform");
        break;
    case ShapeType::ConvexTranslate:
        addChild(GetObject(obj, "childShape.childShape"));
        shape.translation = GetVec4(obj, "translation");
        break;
    case ShapeType::Transform:
        addChild(GetObject(obj, "childShape.childShape"));
        shape.childTransform = GetTransform(obj, "transform");
        break;
    case ShapeType::Mopp: {
        if (const TaggedObject* code = GetObject(obj, "code")) {
            shape.moppCodeOffset = static_cast<uint32_t>(code->id);
            auto mc = std::make_shared<ShapeInfo::MoppCode>();
            mc->offset = GetVec4(*code, "info.offset");
            mc->data = GetBytes(*code, "data");
            mc->buildType = static_cast<int8_t>(GetInt(*code, "buildType"));
            shape.moppCode = std::move(mc);
        }
        addChild(GetObject(obj, "child.childShape"));
        break;
    }
    case ShapeType::List: {
        shape.listFlags = static_cast<uint16_t>(GetInt(obj, "flags"));
        shape.numDisabledChildren = static_cast<uint16_t>(GetInt(obj, "numDisabledChildren"));
        shape.listAabbHalfExtents = GetVec4(obj, "aabbHalfExtents");
        shape.listAabbCenter = GetVec4(obj, "aabbCenter");
        for (const TaggedObject* ci : GetObjects(obj, "childInfo")) {
            if (!ci) continue;
            if (const TaggedObject* child = GetObject(*ci, "shape")) shape.children.push_back(ConvertShape(*child, depth + 1));
            shape.childCollisionFilterInfos.push_back(static_cast<uint32_t>(GetInt(*ci, "collisionFilterInfo")));
        }
        break;
    }
    case ShapeType::SimpleContainer: { // hkpSimpleMeshShape
        shape.meshRadius = GetReal(obj, "radius");
        shape.weldingType = static_cast<uint8_t>(GetInt(obj, "weldingType"));
        if (const auto* verts = GetArray(obj, "vertices")) {
            for (const auto& v : *verts) {
                if (auto* f = std::get_if<std::vector<float>>(&v.data)) shape.planeEquations.push_back(ToVec4(*f));
            }
        }
        shape.numVertices = static_cast<int32_t>(shape.planeEquations.size());
        for (const TaggedObject* t : GetObjects(obj, "triangles")) {
            if (!t) continue;
            shape.triangles.push_back({static_cast<uint32_t>(GetInt(*t, "a")), static_cast<uint32_t>(GetInt(*t, "b")),
                                       static_cast<uint32_t>(GetInt(*t, "c"))});
        }
        shape.numTriangles = static_cast<int32_t>(shape.triangles.size());
        break;
    }
    case ShapeType::ExtendedMesh:
        ConvertExtendedMesh(shape, obj);
        break;
    case ShapeType::CompressedMesh: // no LU tagged file has one
    case ShapeType::BvTree:
    default:
        break;
    }
    return shape;
}

// hkpStorageExtendedMeshShape, as HkxFile::ReadExtendedMeshShape reads it:
// triangles subpart i takes its vertices and indices from meshstorage[i];
// a single subpart is kept in embeddedTrianglesSubpart.
void HkxTaggedReader::ConvertExtendedMesh(ShapeInfo& shape, const TaggedObject& obj) {
    std::vector<const TaggedObject*> storage = GetObjects(obj, "meshstorage");
    std::vector<const TaggedObject*> subparts = GetObjects(obj, "trianglesSubparts");
    if (subparts.empty() && storage.size() == 1) {
        if (const TaggedObject* emb = GetObject(obj, "embeddedTrianglesSubpart")) subparts.push_back(emb);
    }

    for (size_t s = 0; s < storage.size(); s++) {
        const TaggedObject* st = storage[s];
        if (!st) continue;
        uint32_t vertexBase = static_cast<uint32_t>(shape.planeEquations.size());
        if (const auto* verts = GetArray(*st, "vertices")) {
            for (const auto& v : *verts) {
                if (auto* f = std::get_if<std::vector<float>>(&v.data)) shape.planeEquations.push_back(ToVec4(*f));
            }
        }

        int64_t numTris = -1, indexStriding = 0;
        std::string_view stridingType;
        if (s < subparts.size() && subparts[s]) {
            const TaggedObject& sub = *subparts[s];
            numTris = GetInt(sub, "numTriangleShapes");
            indexStriding = GetInt(sub, "indexStriding");
            stridingType = EnumName(sub, "stridingType", GetInt(sub, "stridingType"));
        }

        struct Src { const char* name; uint32_t width; std::string_view type; };
        const Src sources[] = {{"indices16", 2, "INDICES_INT16"}, {"indices32", 4, "INDICES_INT32"},
                               {"indices8", 1, "INDICES_INT8"}};
        for (const auto& src : sources) {
            if (!stridingType.empty() && stridingType != src.type) continue;
            std::vector<int64_t> idx;
            if (src.width == 1) {
                for (uint8_t b : GetBytes(*st, src.name)) idx.push_back(b);
            } else {
                idx = GetInts(*st, src.name);
            }
            if (idx.empty()) continue;
            uint32_t step = indexStriding > 0 ? static_cast<uint32_t>(indexStriding) / src.width
                                              : (src.width == 4 ? 4u : 3u);
            if (step < 3) step = 3;
            uint32_t n = static_cast<uint32_t>(idx.size()) / step;
            if (numTris >= 0) n = std::min<uint32_t>(n, static_cast<uint32_t>(numTris));
            auto at = [&](uint32_t k) {
                uint32_t mask = src.width == 4 ? 0xFFFFFFFFu : src.width == 2 ? 0xFFFFu : 0xFFu;
                return static_cast<uint32_t>(idx[k]) & mask;
            };
            for (uint32_t t = 0; t < n; t++) {
                shape.triangles.push_back(
                    {at(t * step) + vertexBase, at(t * step + 1) + vertexBase, at(t * step + 2) + vertexBase});
            }
            break;
        }
    }

    shape.numVertices = static_cast<int32_t>(shape.planeEquations.size());
    shape.numTriangles = static_cast<int32_t>(shape.triangles.size());
    shape.meshRadius = GetReal(obj, "triangleRadius");
    // Convex children: shapesSubparts[i].childShapes (7.0+); 6.5 kept them in
    // shapestorage[i].shapes, read only when there are no shape subparts.
    std::vector<const TaggedObject*> shapeSubparts = GetObjects(obj, "shapesSubparts");
    for (const TaggedObject* sp : shapeSubparts) {
        if (!sp) continue;
        for (const TaggedObject* c : GetObjects(*sp, "childShapes"))
            if (c) shape.children.push_back(ConvertShape(*c, 1));
    }
    if (shapeSubparts.empty()) {
        for (const TaggedObject* st : GetObjects(obj, "shapestorage")) {
            if (!st) continue;
            for (const TaggedObject* c : GetObjects(*st, "shapes"))
                if (c) shape.children.push_back(ConvertShape(*c, 1));
        }
    }
    if (!shape.planeEquations.empty()) shape.type = ShapeType::SimpleContainer;
}

// --- Rigid bodies and physics systems ---

RigidBodyInfo HkxTaggedReader::ConvertRigidBody(const TaggedObject& obj) {
    RigidBodyInfo rb;
    rb.dataOffset = static_cast<uint32_t>(obj.id);

    if (const TaggedObject* shapeObj = GetObject(obj, "collidable.shape")) {
        if (ClassifyTaggedShape(shapeObj->typeName) != ShapeType::Unknown) {
            rb.shapeOffset = static_cast<uint32_t>(shapeObj->id);
            rb.shape = ConvertShape(*shapeObj);
        }
    }
    rb.shapeKey = static_cast<uint32_t>(GetInt(obj, "collidable.shapeKey"));
    rb.userData = static_cast<uint32_t>(GetInt(obj, "userData"));
    rb.collisionFilterInfo = static_cast<uint32_t>(GetInt(obj, "collidable.broadPhaseHandle.collisionFilterInfo"));
    rb.qualityType = static_cast<int8_t>(GetInt(obj, "collidable.broadPhaseHandle.objectQualityType"));
    rb.allowedPenetrationDepth = GetReal(obj, "collidable.allowedPenetrationDepth");

    rb.material.responseType = static_cast<int8_t>(GetInt(obj, "material.responseType"));
    rb.material.friction = GetReal(obj, "material.friction");
    rb.material.restitution = GetReal(obj, "material.restitution");
    rb.friction = rb.material.friction;
    rb.restitution = rb.material.restitution;

    rb.damageMultiplier = GetReal(obj, "damageMultiplier");
    rb.contactPointCallbackDelay = static_cast<uint16_t>(
        Find(obj, "contactPointCallbackDelay") ? GetInt(obj, "contactPointCallbackDelay")
                                               : GetInt(obj, "processContactCallbackDelay"));
    rb.autoRemoveLevel = static_cast<int8_t>(GetInt(obj, "autoRemoveLevel"));
    rb.numShapeKeysInContactPointProperties = static_cast<uint8_t>(
        Find(obj, "numShapeKeysInContactPointProperties") ? GetInt(obj, "numShapeKeysInContactPointProperties")
                                                          : GetInt(obj, "numUserDatasInContactPointProperties"));
    rb.responseModifierFlags = static_cast<uint8_t>(GetInt(obj, "responseModifierFlags"));
    rb.uid = static_cast<uint32_t>(GetInt(obj, "uid"));

    auto& m = rb.motion;
    const int64_t motionType = GetInt(obj, "motion.type");
    const std::string_view motionItem = EnumName(obj, "motion.type", motionType);
    m.type = motionItem.empty() ? static_cast<MotionType>(motionType) : MotionTypeFromItemName(motionItem);
    m.deactivationIntegrateCounter = static_cast<uint8_t>(GetInt(obj, "motion.deactivationIntegrateCounter"));
    std::vector<int64_t> frames = GetInts(obj, "motion.deactivationNumInactiveFrames");
    for (size_t i = 0; i < 2 && i < frames.size(); i++) m.deactivationNumInactiveFrames[i] = static_cast<uint16_t>(frames[i]);

    auto& ms = m.motionState;
    ms.transform = GetTransform(obj, "motion.motionState.transform");
    ms.centerOfMass0 = GetVec4(obj, "motion.motionState.sweptTransform.centerOfMass0");
    ms.centerOfMass1 = GetVec4(obj, "motion.motionState.sweptTransform.centerOfMass1");
    Vector4 r0 = GetVec4(obj, "motion.motionState.sweptTransform.rotation0");
    Vector4 r1 = GetVec4(obj, "motion.motionState.sweptTransform.rotation1");
    ms.rotation0 = {r0.x, r0.y, r0.z, r0.w};
    ms.rotation1 = {r1.x, r1.y, r1.z, r1.w};
    ms.centerOfMassLocal = GetVec4(obj, "motion.motionState.sweptTransform.centerOfMassLocal");
    ms.deltaAngle = GetVec4(obj, "motion.motionState.deltaAngle");
    ms.objectRadius = GetReal(obj, "motion.motionState.objectRadius");
    ms.linearDamping = GetReal(obj, "motion.motionState.linearDamping");
    ms.angularDamping = GetReal(obj, "motion.motionState.angularDamping");
    // hkUFloat8 (a byte member) from 5.1; a float before.
    auto velocity = [&](std::string_view path) {
        const TaggedValue* v = Find(obj, path);
        if (v && std::holds_alternative<int64_t>(v->data))
            return lu::assets::havok::HkUFloat8ToReal(static_cast<uint8_t>(std::get<int64_t>(v->data)));
        return GetReal(obj, path);
    };
    ms.maxLinearVelocity = velocity("motion.motionState.maxLinearVelocity");
    ms.maxAngularVelocity = velocity("motion.motionState.maxAngularVelocity");
    ms.deactivationClass = static_cast<uint8_t>(GetInt(obj, "motion.motionState.deactivationClass"));
    rb.position = ms.transform.translation;
    rb.rotation = ms.rotation1;

    m.inertiaAndMassInv = GetVec4(obj, "motion.inertiaAndMassInv");
    m.linearVelocity = GetVec4(obj, "motion.linearVelocity");
    m.angularVelocity = GetVec4(obj, "motion.angularVelocity");
    if (const auto* refPos = GetArray(obj, "motion.deactivationRefPosition")) {
        for (size_t i = 0; i < 2 && i < refPos->size(); i++) {
            if (auto* f = std::get_if<std::vector<float>>(&(*refPos)[i].data)) m.deactivationRefPosition[i] = ToVec4(*f);
        }
    }
    if (m.inertiaAndMassInv.w != 0.0f) rb.mass = 1.0f / m.inertiaAndMassInv.w;
    // A float, or (in one 6.5 file) an hkHalf struct: the top 16 bits of one.
    if (const TaggedObject* half = GetObject(obj, "motion.gravityFactor")) {
        uint32_t bits = static_cast<uint32_t>(static_cast<uint16_t>(GetInt(*half, "value"))) << 16;
        std::memcpy(&m.gravityFactor, &bits, 4);
    } else {
        m.gravityFactor = GetReal(obj, "motion.gravityFactor");
    }

    rb.name = GetString(obj, "name");
    return rb;
}

PhysicsSystemInfo HkxTaggedReader::ConvertPhysicsSystem(const TaggedObject& obj) {
    PhysicsSystemInfo sys;
    auto ids = [&](std::string_view path, std::vector<uint32_t>& out) {
        for (const TaggedObject* o : GetObjects(obj, path))
            if (o) out.push_back(static_cast<uint32_t>(o->id));
    };
    ids("rigidBodies", sys.rigidBodyOffsets);
    for (uint32_t id : sys.rigidBodyOffsets) sys.rigidBodies.push_back(ConvertRigidBody(*ResolveObject(static_cast<int>(id))));
    ids("constraints", sys.constraintOffsets);
    ids("actions", sys.actionOffsets);
    ids("phantoms", sys.phantomOffsets);
    sys.name = GetString(obj, "name");
    sys.userData = static_cast<uint32_t>(GetInt(obj, "userData"));
    sys.active = GetInt(obj, "active") != 0;
    return sys;
}

PhysicsDataInfo HkxTaggedReader::ConvertPhysicsData(const TaggedObject& obj) {
    PhysicsDataInfo data;
    if (const TaggedObject* wc = GetObject(obj, "worldCinfo")) data.worldCinfoOffset = static_cast<uint32_t>(wc->id);
    for (const TaggedObject* s : GetObjects(obj, "systems")) {
        if (!s) continue;
        data.systemOffsets.push_back(static_cast<uint32_t>(s->id));
        data.systems.push_back(ConvertPhysicsSystem(*s));
    }
    return data;
}

RootLevelContainerInfo HkxTaggedReader::ConvertRootLevelContainer(const TaggedObject& obj) {
    RootLevelContainerInfo rlc;
    for (const TaggedObject* nv : GetObjects(obj, "namedVariants")) {
        if (!nv) continue;
        NamedVariant v;
        v.name = GetString(*nv, "name");
        v.className = GetString(*nv, "className");
        if (const TaggedObject* o = GetObject(*nv, "variant")) v.objectOffset = static_cast<uint32_t>(o->id);
        rlc.namedVariants.push_back(std::move(v));
    }
    return rlc;
}

// --- Scenes ---

// Vertex positions and normals, as for a 7.0/7.1 packfile: `data` keeps each
// component kind in its own array and desc.decls gives each usage's byte
// offset and stride within it. In the tagged stream vectorData is a list of
// hkVector4 (16 bytes each) and floatData a list of floats. The one 6.5 file
// keeps a struct array in `vertexData` described by `vertexDesc`.
SceneMesh HkxTaggedReader::ConvertMeshSection(const TaggedObject& meshSectionObj) {
    SceneMesh mesh;
    const TaggedObject* vb = GetObject(meshSectionObj, "vertexBuffer");
    if (!vb) return mesh;

    if (const TaggedObject* data = GetObject(*vb, "data")) {
        std::vector<Vector4> vec;
        if (const auto* arr = GetArray(*data, "vectorData")) {
            for (const auto& v : *arr)
                if (auto* f = std::get_if<std::vector<float>>(&v.data)) vec.push_back(ToVec4(*f));
        }
        std::vector<float> flt;
        if (const auto* arr = GetArray(*data, "floatData")) {
            for (const auto& v : *arr)
                if (auto* d = std::get_if<double>(&v.data)) flt.push_back(static_cast<float>(*d));
        }
        uint32_t numVerts = static_cast<uint32_t>(GetInt(*data, "numVerts"));
        uint32_t vecStride = static_cast<uint32_t>(GetInt(*data, "vectorStride"));
        int64_t posOff = -1, nrmOff = -1;
        uint32_t posStride = 0, nrmStride = 0;
        bool posInVec = true, nrmInVec = true;
        for (const TaggedObject* d : GetObjects(*vb, "desc.decls")) {
            if (!d) continue;
            int64_t usage = GetInt(*d, "usage");
            int64_t type = GetInt(*d, "type");
            int64_t off = GetInt(*d, "byteOffset");
            uint32_t stride = static_cast<uint32_t>(GetInt(*d, "byteStride"));
            bool inVec = type == 6 || type == 7; // HKX_DT_FLOAT3 / FLOAT4 live in vectorData
            if (usage == 1 && posOff < 0) { posOff = off; posStride = stride; posInVec = inVec; }
            if (usage == 4 && nrmOff < 0) { nrmOff = off; nrmStride = stride; nrmInVec = inVec; }
        }
        if (posOff < 0) { posOff = 0; posStride = vecStride ? vecStride : 16; }
        if (!posStride) posStride = vecStride ? vecStride : 16;
        if (!nrmStride) nrmStride = vecStride ? vecStride : 16;
        auto at = [&](bool inVec, uint64_t byte, Vector4& out) {
            if (inVec) {
                if (byte % 16 || byte / 16 >= vec.size()) return false;
                out = vec[byte / 16];
                return true;
            }
            if (byte % 4 || byte / 4 + 4 > flt.size()) return false;
            out = {flt[byte / 4], flt[byte / 4 + 1], flt[byte / 4 + 2], flt[byte / 4 + 3]};
            return true;
        };
        for (uint32_t v = 0; v < numVerts; v++) {
            Vector4 p;
            if (!at(posInVec, static_cast<uint64_t>(v) * posStride + posOff, p)) break;
            mesh.vertices.push_back(p);
        }
        if (nrmOff >= 0) {
            for (uint32_t v = 0; v < numVerts; v++) {
                Vector4 n;
                if (!at(nrmInVec, static_cast<uint64_t>(v) * nrmStride + nrmOff, n)) break;
                mesh.normals.push_back(n);
            }
        }
    } else if (const auto* vd = GetArray(*vb, "vertexData")) {
        // Elements are structs (e.g. hkxVertexP4N4T4) with position/normal members.
        for (const auto& e : *vd) {
            auto* ref = std::get_if<int>(&e.data);
            const TaggedObject* vert = ref ? ResolveObject(*ref) : nullptr;
            if (!vert) continue;
            mesh.vertices.push_back(GetVec4(*vert, "position"));
            if (Find(*vert, "normal")) mesh.normals.push_back(GetVec4(*vert, "normal"));
        }
    }
    if (mesh.vertices.empty()) return mesh;

    for (const TaggedObject* ib : GetObjects(meshSectionObj, "indexBuffers")) {
        if (!ib) continue;
        int64_t indexType = GetInt(*ib, "indexType");
        uint32_t vertexBase = static_cast<uint32_t>(GetInt(*ib, "vertexBaseOffset"));
        std::vector<uint32_t> indices;
        std::vector<int64_t> i16 = GetInts(*ib, "indices16");
        std::vector<int64_t> i32 = GetInts(*ib, "indices32");
        if (!i16.empty()) {
            for (int64_t i : i16) indices.push_back(static_cast<uint32_t>(i) & 0xFFFF);
        } else if (!i32.empty()) {
            for (int64_t i : i32) indices.push_back(static_cast<uint32_t>(i));
        } else {
            uint32_t len = static_cast<uint32_t>(GetInt(*ib, "length"));
            for (uint32_t j = 0; j < len; j++) indices.push_back(vertexBase + j);
        }
        // hkxIndexBuffer::IndexType: 1 = INDEX_TYPE_TRI_LIST, 2 = INDEX_TYPE_TRI_STRIP
        if (indexType == 1) {
            for (size_t j = 0; j + 2 < indices.size(); j += 3) mesh.triangles.push_back({indices[j], indices[j + 1], indices[j + 2]});
        } else if (indexType == 2) {
            for (size_t j = 0; j + 2 < indices.size(); j++) {
                uint32_t a = indices[j], b = indices[j + 1], c = indices[j + 2];
                if (a == b || b == c || a == c) continue;
                if (j % 2 == 0) mesh.triangles.push_back({a, b, c}); else mesh.triangles.push_back({b, a, c});
            }
        }
    }
    return mesh;
}

SceneNode HkxTaggedReader::ConvertNode(const TaggedObject& nodeObj, SceneInfo& scene, int depth) {
    SceneNode node;
    if (depth > 256) return node;
    node.name = GetString(nodeObj, "name");
    if (const auto* kf = GetArray(nodeObj, "keyFrames"); kf && !kf->empty()) {
        if (auto* f = std::get_if<std::vector<float>>(&kf->front().data); f && f->size() >= 16) {
            node.transform.col0 = {(*f)[0], (*f)[1], (*f)[2], (*f)[3]};
            node.transform.col1 = {(*f)[4], (*f)[5], (*f)[6], (*f)[7]};
            node.transform.col2 = {(*f)[8], (*f)[9], (*f)[10], (*f)[11]};
            node.transform.translation = {(*f)[12], (*f)[13], (*f)[14], (*f)[15]};
        }
    }
    if (const TaggedObject* meshObj = GetObject(nodeObj, "object"); meshObj && meshObj->typeName == "hkxMesh") {
        for (const TaggedObject* sec : GetObjects(*meshObj, "sections")) {
            if (!sec) continue;
            SceneMesh m = ConvertMeshSection(*sec);
            if (!m.vertices.empty()) {
                node.meshIndex = static_cast<int>(scene.meshes.size());
                scene.meshes.push_back(std::move(m));
            }
        }
    }
    for (const TaggedObject* child : GetObjects(nodeObj, "children")) {
        if (!child) continue;
        int idx = static_cast<int>(scene.nodes.size());
        scene.nodes.push_back({});
        SceneNode n = ConvertNode(*child, scene, depth + 1);
        scene.nodes[idx] = std::move(n);
        node.childIndices.push_back(idx);
    }
    return node;
}

SceneInfo HkxTaggedReader::ConvertScene(const TaggedObject& obj) {
    SceneInfo scene;
    scene.modeller = GetString(obj, "modeller");
    if (const TaggedObject* root = GetObject(obj, "rootNode")) {
        scene.rootNodeIndex = static_cast<int>(scene.nodes.size());
        scene.nodes.push_back({});
        SceneNode n = ConvertNode(*root, scene, 0);
        scene.nodes[scene.rootNodeIndex] = std::move(n);
    }
    return scene;
}

// --- Entry point ---

void HkxTaggedReader::ConvertToParseResult(ParseResult& result) {
    result.havokVersion = m_Registry ? m_Registry->contents_version : "(tagged binary format)";

    for (const auto& obj : m_Objects) {
        result.objectsByClass[obj.typeName].push_back(static_cast<uint32_t>(obj.id));
    }
    for (const auto& obj : m_Objects) {
        if (ClassifyTaggedShape(obj.typeName) == ShapeType::Unknown) continue;
        ShapeInfo s = ConvertShape(obj);
        if (s.type != ShapeType::Unknown) result.shapes.push_back(std::move(s));
    }
    for (const auto& obj : m_Objects) {
        if (obj.typeName == "hkpRigidBody") result.rigidBodies.push_back(ConvertRigidBody(obj));
        else if (obj.typeName == "hkpPhysicsSystem") result.physicsSystems.push_back(ConvertPhysicsSystem(obj));
        else if (obj.typeName == "hkpPhysicsData") result.physicsData.push_back(ConvertPhysicsData(obj));
        else if (obj.typeName == "hkRootLevelContainer") result.rootContainers.push_back(ConvertRootLevelContainer(obj));
    }
    for (const auto& obj : m_Objects) {
        if (obj.typeName != "hkxScene") continue;
        SceneInfo scene = ConvertScene(obj);
        if (!scene.meshes.empty() || !scene.nodes.empty()) result.scenes.push_back(std::move(scene));
    }
    if (result.scenes.empty()) {
        SceneInfo scene;
        for (const auto& obj : m_Objects) {
            if (obj.typeName != "hkxMeshSection") continue;
            SceneMesh mesh = ConvertMeshSection(obj);
            if (!mesh.vertices.empty()) scene.meshes.push_back(std::move(mesh));
        }
        if (!scene.meshes.empty()) result.scenes.push_back(std::move(scene));
    }

    for (const auto& type : m_Types) {
        ClassEntry e;
        e.name = type.name;
        e.signature = 0;
        if (m_Registry) {
            if (const auto* cls = m_Registry->Find(type.name)) e.signature = cls->signature;
        }
        result.classEntries.push_back(e);
    }
}

} // namespace Hkx
