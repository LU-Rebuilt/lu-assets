// Havok class layout tables (havok/classes): per-version layouts and signatures.
#include <gtest/gtest.h>

#include "havok/classes/hk_classes.h"
#include "havok/reader/hkx_binary_offsets.h"

#include <string>

using namespace lu::assets::havok;

namespace {

const HkClassRegistry& Reg(const char* version) {
    const auto* r = FindHkClassRegistry(version);
    EXPECT_NE(r, nullptr) << version;
    return *r;
}

uint32_t Offset(const char* version, const char* cls, const char* path) {
    auto ref = Reg(version).FindMember(cls, path);
    EXPECT_TRUE(ref) << version << " " << cls << "." << path;
    return ref ? ref.offset : 0xFFFFFFFF;
}

constexpr const char* kVersions[] = {"Havok-4.5.0-r1", "Havok-5.1.0-r1", "Havok-6.5.0-r1",
                                     "Havok-7.0.0-r1", "Havok-7.1.0-r1"};

} // namespace

TEST(HkClasses, OneRegistryPerLuVersion) {
    ASSERT_EQ(AllHkClassRegistries().size(), 5u);
    for (const char* v : kVersions) EXPECT_NE(FindHkClassRegistry(v), nullptr) << v;
    EXPECT_EQ(FindHkClassRegistry("Havok-2010.2.0-r1"), nullptr);
    EXPECT_EQ(FindHkClassRegistry("Havok-5.5.0-r1"), nullptr);
}

// The table's own definitions reproduce the stored signatures (the generator
// also checked them against LU's files before writing the table).
TEST(HkClasses, EverySignatureRecomputes) {
    for (const auto& reg : AllHkClassRegistries()) {
        for (const auto& c : reg.Classes()) {
            EXPECT_EQ(reg.ComputeSignature(c), c.signature) << reg.contents_version << " " << c.name;
        }
    }
}

// Signatures as LU's own files carry them in __classnames__.
TEST(HkClasses, SignaturesMatchLuFiles) {
    struct Known { const char* version; const char* cls; uint32_t sig; };
    const Known known[] = {
        {"Havok-4.5.0-r1", "hkBoxShape", 0x3444d2d5},
        {"Havok-5.1.0-r1", "hkpBoxShape", 0x3444d2d5},
        {"Havok-7.1.0-r1", "hkpBoxShape", 0x3444d2d5},
        {"Havok-4.5.0-r1", "hkRigidBody", 0x7c9531a4},
        {"Havok-5.1.0-r1", "hkpRigidBody", 0x3224de76},
        {"Havok-6.5.0-r1", "hkpRigidBody", 0xbfc0c463},
        {"Havok-7.0.0-r1", "hkpRigidBody", 0xd9df2535},
        {"Havok-7.1.0-r1", "hkpRigidBody", 0xaa8c3b19},
        {"Havok-6.5.0-r1", "hkRootLevelContainer", 0xf598a34e},
        {"Havok-7.1.0-r1", "hkRootLevelContainer", 0x2772c11e},
        {"Havok-7.0.0-r1", "hkpMoppCode", 0x72ee59f8},
        {"Havok-7.1.0-r1", "hkpMoppCode", 0x924c2661}, // needs the dynamically set BuildType enum
        {"Havok-6.5.0-r1", "hkpConvexVerticesShape", 0x44ff20d2},
        {"Havok-7.1.0-r1", "hkpConvexVerticesShape", 0x4e8ab2b7},
        {"Havok-4.5.0-r1", "hkxScene", 0x1c6f8636},
        {"Havok-7.1.0-r1", "hkxScene", 0x5f673ddd},
    };
    for (const auto& k : known) {
        const HkClass* c = Reg(k.version).Find(k.cls);
        ASSERT_NE(c, nullptr) << k.version << " " << k.cls;
        EXPECT_EQ(c->signature, k.sig) << k.version << " " << k.cls;
        EXPECT_TRUE(c->seen_in_lu_files) << k.version << " " << k.cls;
    }
}

TEST(HkClasses, Havok45NamesMapToHkp) {
    const auto& r = Reg("Havok-4.5.0-r1");
    const HkClass* rb = r.Find("hkpRigidBody");
    ASSERT_NE(rb, nullptr);
    EXPECT_STREQ(rb->name, "hkRigidBody");
    EXPECT_STREQ(rb->canonical_name, "hkpRigidBody");
    EXPECT_TRUE(r.IsA(*rb, "hkpEntity"));
    EXPECT_TRUE(r.IsA(*rb, "hkWorldObject"));
    EXPECT_STREQ(r.Find("hkxScene")->canonical_name, "hkxScene");
}

// Layouts that differ between versions: the reason one set of offsets cannot read them all.
TEST(HkClasses, LayoutsDifferByVersion) {
    // hkpConvexVerticesShape: 6.5 adds connectivity, 7.0 inserts convexPiece before planeEquations.
    EXPECT_EQ(Offset("Havok-5.1.0-r1", "hkpConvexVerticesShape", "planeEquations"), 80u);
    EXPECT_FALSE(Reg("Havok-5.1.0-r1").FindMember("hkpConvexVerticesShape", "connectivity"));
    EXPECT_EQ(Offset("Havok-6.5.0-r1", "hkpConvexVerticesShape", "planeEquations"), 80u);
    EXPECT_EQ(Offset("Havok-6.5.0-r1", "hkpConvexVerticesShape", "connectivity"), 92u);
    EXPECT_EQ(Offset("Havok-7.1.0-r1", "hkpConvexVerticesShape", "planeEquations"), 84u);
    EXPECT_EQ(Offset("Havok-7.1.0-r1", "hkpConvexVerticesShape", "connectivity"), 96u);

    // hkpRigidBody: the material and motion move with each version.
    EXPECT_EQ(Offset("Havok-4.5.0-r1", "hkRigidBody", "material"), 88u);
    EXPECT_EQ(Offset("Havok-5.1.0-r1", "hkpRigidBody", "material"), 128u);
    EXPECT_EQ(Offset("Havok-6.5.0-r1", "hkpRigidBody", "material"), 136u);
    EXPECT_EQ(Offset("Havok-7.1.0-r1", "hkpRigidBody", "material"), 140u);
    EXPECT_EQ(Offset("Havok-4.5.0-r1", "hkRigidBody", "motion"), 160u);
    EXPECT_EQ(Offset("Havok-5.1.0-r1", "hkpRigidBody", "motion"), 208u);
    EXPECT_EQ(Offset("Havok-7.1.0-r1", "hkpRigidBody", "motion"), 224u);
    EXPECT_EQ(Reg("Havok-4.5.0-r1").Find("hkRigidBody")->size, 512u);
    EXPECT_EQ(Reg("Havok-7.1.0-r1").Find("hkpRigidBody")->size, 544u);

    // hkpMoppBvTreeShape: child container and code pointer swap places after 4.5.
    EXPECT_EQ(Offset("Havok-4.5.0-r1", "hkMoppBvTreeShape", "child.childShape"), 20u);
    EXPECT_EQ(Offset("Havok-4.5.0-r1", "hkMoppBvTreeShape", "code"), 24u);
    EXPECT_EQ(Offset("Havok-5.1.0-r1", "hkpMoppBvTreeShape", "code"), 16u);
    EXPECT_EQ(Offset("Havok-7.1.0-r1", "hkpMoppBvTreeShape", "code"), 20u);
    EXPECT_EQ(Offset("Havok-7.1.0-r1", "hkpMoppBvTreeShape", "child.childShape"), 52u);

    // hkx scene classes became hkReferencedObjects (vtable + refcount) in 7.0.
    EXPECT_EQ(Offset("Havok-6.5.0-r1", "hkxNode", "name"), 8u);
    EXPECT_EQ(Offset("Havok-7.0.0-r1", "hkxNode", "name"), 20u);

    // hkRootLevelContainer: SimpleArray of 16-byte variants until 6.5, hkArray of 12 from 7.0.
    const auto& r65 = Reg("Havok-6.5.0-r1");
    auto nv65 = r65.FindMember("hkRootLevelContainer", "namedVariants");
    ASSERT_TRUE(nv65);
    EXPECT_EQ(nv65.member->type, HkType::SimpleArray);
    EXPECT_EQ(r65.ElementSize(*nv65.member), 16u);
    const auto& r71 = Reg("Havok-7.1.0-r1");
    auto nv71 = r71.FindMember("hkRootLevelContainer", "namedVariants");
    ASSERT_TRUE(nv71);
    EXPECT_EQ(nv71.member->type, HkType::Array);
    EXPECT_EQ(r71.ElementSize(*nv71.member), 12u);
}

TEST(HkClasses, DottedPathsWalkEmbeddedStructs) {
    const auto& r = Reg("Havok-7.1.0-r1");
    auto f = r.FindMember("hkpRigidBody", "motion.motionState.sweptTransform.rotation1");
    ASSERT_TRUE(f);
    EXPECT_EQ(f.offset, 224u + 16u + 64u + 48u);
    EXPECT_EQ(f.member->type, HkType::Quaternion);
    EXPECT_STREQ(f.owner->name, "hkSweptTransform");
    EXPECT_FALSE(r.FindMember("hkpRigidBody", "motion.nonexistent"));
    EXPECT_FALSE(r.FindMember("hkpRigidBody", "name.too.deep")); // name is not a struct
}

TEST(HkClasses, EnumsResolve) {
    const auto& r = Reg("Havok-7.1.0-r1");
    auto f = r.FindMember("hkpMoppCode", "buildType");
    ASSERT_TRUE(f);
    ASSERT_NE(f.member->enum_def, nullptr);
    EXPECT_STREQ(f.member->enum_def->NameOf(1), "BUILT_WITHOUT_CHUNK_SUBDIVISION");
    // 4.5 keeps enum storage in the flags (ENUM_8) with no subtype.
    auto it = Reg("Havok-4.5.0-r1").FindMember("hkxIndexBuffer", "indexType");
    ASSERT_TRUE(it);
    EXPECT_EQ(it.member->subtype, HkType::Void);
    EXPECT_EQ(it.member->size, 1u);
}

// The writer and older code use the hand-written 7.1 offsets in
// hkx_binary_offsets.h; hold them to the client's 7.1 layout.
TEST(HkClasses, WriterOffsetsMatch71) {
    const char* v = "Havok-7.1.0-r1";
    namespace O = Hkx::Off;
    EXPECT_EQ(O::Shape_UserData, Offset(v, "hkpShape", "userData"));
    EXPECT_EQ(O::Shape_Type, Offset(v, "hkpShape", "type"));
    EXPECT_EQ(O::ConvexShape_Radius, Offset(v, "hkpConvexShape", "radius"));
    EXPECT_EQ(O::BoxShape_HalfExtents, Offset(v, "hkpBoxShape", "halfExtents"));
    EXPECT_EQ(O::CapsuleShape_VertexA, Offset(v, "hkpCapsuleShape", "vertexA"));
    EXPECT_EQ(O::CapsuleShape_VertexB, Offset(v, "hkpCapsuleShape", "vertexB"));
    EXPECT_EQ(O::CylinderShape_CylRadius, Offset(v, "hkpCylinderShape", "cylRadius"));
    EXPECT_EQ(O::CylinderShape_CylBaseFactor, Offset(v, "hkpCylinderShape", "cylBaseRadiusFactorForHeightFieldCollisions"));
    EXPECT_EQ(O::CylinderShape_VertexA, Offset(v, "hkpCylinderShape", "vertexA"));
    EXPECT_EQ(O::CylinderShape_VertexB, Offset(v, "hkpCylinderShape", "vertexB"));
    EXPECT_EQ(O::CylinderShape_Perp1, Offset(v, "hkpCylinderShape", "perpendicular1"));
    EXPECT_EQ(O::CylinderShape_Perp2, Offset(v, "hkpCylinderShape", "perpendicular2"));
    EXPECT_EQ(O::CVS_AabbHalfExtents, Offset(v, "hkpConvexVerticesShape", "aabbHalfExtents"));
    EXPECT_EQ(O::CVS_AabbCenter, Offset(v, "hkpConvexVerticesShape", "aabbCenter"));
    EXPECT_EQ(O::CVS_RotatedVertices, Offset(v, "hkpConvexVerticesShape", "rotatedVertices"));
    EXPECT_EQ(O::CVS_NumVertices, Offset(v, "hkpConvexVerticesShape", "numVertices"));
    EXPECT_EQ(O::CVS_PlaneEquations(7), Offset(v, "hkpConvexVerticesShape", "planeEquations"));
    EXPECT_EQ(O::CVS_Connectivity(7), Offset(v, "hkpConvexVerticesShape", "connectivity"));
    EXPECT_EQ(O::CTSB_ChildShape, Offset(v, "hkpConvexTransformShape", "childShape.childShape"));
    EXPECT_EQ(O::CTS_Transform, Offset(v, "hkpConvexTransformShape", "transform"));
    EXPECT_EQ(O::CTrS_Translation, Offset(v, "hkpConvexTranslateShape", "translation"));
    EXPECT_EQ(O::BvTree_BvTreeType, Offset(v, "hkpMoppBvTreeShape", "bvTreeType"));
    EXPECT_EQ(O::Mopp_Code, Offset(v, "hkpMoppBvTreeShape", "code"));
    EXPECT_EQ(O::Mopp_Child, Offset(v, "hkpMoppBvTreeShape", "child.childShape"));
    EXPECT_EQ(O::ShapeCollection_DisableWelding, Offset(v, "hkpShapeCollection", "disableWelding"));
    EXPECT_EQ(O::ShapeCollection_CollectionType, Offset(v, "hkpShapeCollection", "collectionType"));
    EXPECT_EQ(O::List_ChildInfo, Offset(v, "hkpListShape", "childInfo"));
    EXPECT_EQ(O::List_Flags, Offset(v, "hkpListShape", "flags"));
    EXPECT_EQ(O::List_NumDisabledChildren, Offset(v, "hkpListShape", "numDisabledChildren"));
    EXPECT_EQ(O::List_AabbHalfExtents, Offset(v, "hkpListShape", "aabbHalfExtents"));
    EXPECT_EQ(O::List_AabbCenter, Offset(v, "hkpListShape", "aabbCenter"));
    EXPECT_EQ(O::TransformShape_Child, Offset(v, "hkpTransformShape", "childShape.childShape"));
    EXPECT_EQ(O::TransformShape_Transform, Offset(v, "hkpTransformShape", "transform"));
    EXPECT_EQ(O::SimpleMesh_Vertices, Offset(v, "hkpSimpleMeshShape", "vertices"));
    EXPECT_EQ(O::SimpleMesh_Triangles, Offset(v, "hkpSimpleMeshShape", "triangles"));
    EXPECT_EQ(O::SimpleMesh_MaterialIndices, Offset(v, "hkpSimpleMeshShape", "materialIndices"));
    EXPECT_EQ(O::SimpleMesh_Radius, Offset(v, "hkpSimpleMeshShape", "radius"));
    EXPECT_EQ(O::SimpleMesh_WeldingType, Offset(v, "hkpSimpleMeshShape", "weldingType"));
    EXPECT_EQ(O::PhysData_WorldCinfo, Offset(v, "hkpPhysicsData", "worldCinfo"));
    EXPECT_EQ(O::PhysData_Systems, Offset(v, "hkpPhysicsData", "systems"));
    EXPECT_EQ(O::PhysSys_RigidBodies, Offset(v, "hkpPhysicsSystem", "rigidBodies"));
    EXPECT_EQ(O::PhysSys_Constraints, Offset(v, "hkpPhysicsSystem", "constraints"));
    EXPECT_EQ(O::PhysSys_Actions, Offset(v, "hkpPhysicsSystem", "actions"));
    EXPECT_EQ(O::PhysSys_Phantoms, Offset(v, "hkpPhysicsSystem", "phantoms"));
    EXPECT_EQ(O::PhysSys_Name, Offset(v, "hkpPhysicsSystem", "name"));
    EXPECT_EQ(O::PhysSys_UserData, Offset(v, "hkpPhysicsSystem", "userData"));
    EXPECT_EQ(O::PhysSys_Active, Offset(v, "hkpPhysicsSystem", "active"));
    EXPECT_EQ(O::CMS_BitsPerIndex, Offset(v, "hkpCompressedMeshShape", "bitsPerIndex"));
    EXPECT_EQ(O::CMS_Radius, Offset(v, "hkpCompressedMeshShape", "radius"));
    EXPECT_EQ(O::CMS_Materials16, Offset(v, "hkpCompressedMeshShape", "materials16"));
    EXPECT_EQ(O::CMS_Transforms, Offset(v, "hkpCompressedMeshShape", "transforms"));
    EXPECT_EQ(O::CMS_Chunks, Offset(v, "hkpCompressedMeshShape", "chunks"));
    EXPECT_EQ(O::CMS_ConvexPieces, Offset(v, "hkpCompressedMeshShape", "convexPieces"));
    EXPECT_EQ(O::CMS_Error, Offset(v, "hkpCompressedMeshShape", "error"));
    EXPECT_EQ(O::CMS_Bounds, Offset(v, "hkpCompressedMeshShape", "bounds"));
    EXPECT_EQ(O::CMS_NumMaterials, Offset(v, "hkpCompressedMeshShape", "numMaterials"));
    EXPECT_EQ(O::CMS_NamedMaterials, Offset(v, "hkpCompressedMeshShape", "namedMaterials"));

    EXPECT_EQ(O::RB_UserData, Offset(v, "hkpRigidBody", "userData"));
    EXPECT_EQ(O::RB_Shape, Offset(v, "hkpRigidBody", "collidable.shape"));
    EXPECT_EQ(O::RB_ShapeKey, Offset(v, "hkpRigidBody", "collidable.shapeKey"));
    EXPECT_EQ(O::RB_ForceCollideOnPpu, Offset(v, "hkpRigidBody", "collidable.forceCollideOntoPpu"));
    EXPECT_EQ(O::RB_BPH_Type, Offset(v, "hkpRigidBody", "collidable.broadPhaseHandle.type"));
    EXPECT_EQ(O::RB_QualityType, Offset(v, "hkpRigidBody", "collidable.broadPhaseHandle.objectQualityType"));
    EXPECT_EQ(O::RB_CollFilterInfo, Offset(v, "hkpRigidBody", "collidable.broadPhaseHandle.collisionFilterInfo"));
    EXPECT_EQ(O::RB_AllowedPenDepth, Offset(v, "hkpRigidBody", "collidable.allowedPenetrationDepth"));
    EXPECT_EQ(O::RB_Name, Offset(v, "hkpRigidBody", "name"));
    EXPECT_EQ(O::RB_Properties, Offset(v, "hkpRigidBody", "properties"));
    EXPECT_EQ(O::RB_ResponseType, Offset(v, "hkpRigidBody", "material.responseType"));
    EXPECT_EQ(O::RB_Friction, Offset(v, "hkpRigidBody", "material.friction"));
    EXPECT_EQ(O::RB_Restitution, Offset(v, "hkpRigidBody", "material.restitution"));
    EXPECT_EQ(O::RB_DamageMultiplier, Offset(v, "hkpRigidBody", "damageMultiplier"));
    EXPECT_EQ(O::RB_StorageIndex, Offset(v, "hkpRigidBody", "storageIndex"));
    EXPECT_EQ(O::RB_ContactCBDelay, Offset(v, "hkpRigidBody", "contactPointCallbackDelay"));
    EXPECT_EQ(O::RB_AutoRemoveLevel, Offset(v, "hkpRigidBody", "autoRemoveLevel"));
    EXPECT_EQ(O::RB_NumShapeKeysCPP, Offset(v, "hkpRigidBody", "numShapeKeysInContactPointProperties"));
    EXPECT_EQ(O::RB_RespModFlags, Offset(v, "hkpRigidBody", "responseModifierFlags"));
    EXPECT_EQ(O::RB_UID, Offset(v, "hkpRigidBody", "uid"));
    EXPECT_EQ(O::RB_SpuCollCB, Offset(v, "hkpRigidBody", "spuCollisionCallback"));
    EXPECT_EQ(O::RB_Motion, Offset(v, "hkpRigidBody", "motion"));
    EXPECT_EQ(O::RB_MotionType, Offset(v, "hkpRigidBody", "motion.type"));
    EXPECT_EQ(O::RB_DeactIntCounter, Offset(v, "hkpRigidBody", "motion.deactivationIntegrateCounter"));
    EXPECT_EQ(O::RB_DeactNumFrames, Offset(v, "hkpRigidBody", "motion.deactivationNumInactiveFrames"));
    EXPECT_EQ(O::RB_Transform, Offset(v, "hkpRigidBody", "motion.motionState.transform"));
    EXPECT_EQ(O::RB_CenterOfMass0, Offset(v, "hkpRigidBody", "motion.motionState.sweptTransform.centerOfMass0"));
    EXPECT_EQ(O::RB_Rotation1, Offset(v, "hkpRigidBody", "motion.motionState.sweptTransform.rotation1"));
    EXPECT_EQ(O::RB_COMLocal, Offset(v, "hkpRigidBody", "motion.motionState.sweptTransform.centerOfMassLocal"));
    EXPECT_EQ(O::RB_DeltaAngle, Offset(v, "hkpRigidBody", "motion.motionState.deltaAngle"));
    EXPECT_EQ(O::RB_ObjectRadius, Offset(v, "hkpRigidBody", "motion.motionState.objectRadius"));
    EXPECT_EQ(O::RB_LinearDamping, Offset(v, "hkpRigidBody", "motion.motionState.linearDamping"));
    EXPECT_EQ(O::RB_AngularDamping, Offset(v, "hkpRigidBody", "motion.motionState.angularDamping"));
    EXPECT_EQ(O::RB_MaxLinVel, Offset(v, "hkpRigidBody", "motion.motionState.maxLinearVelocity"));
    EXPECT_EQ(O::RB_MaxAngVel, Offset(v, "hkpRigidBody", "motion.motionState.maxAngularVelocity"));
    EXPECT_EQ(O::RB_DeactClass, Offset(v, "hkpRigidBody", "motion.motionState.deactivationClass"));
    EXPECT_EQ(O::RB_InertiaInvMass, Offset(v, "hkpRigidBody", "motion.inertiaAndMassInv"));
    EXPECT_EQ(O::RB_LinearVelocity, Offset(v, "hkpRigidBody", "motion.linearVelocity"));
    EXPECT_EQ(O::RB_AngularVelocity, Offset(v, "hkpRigidBody", "motion.angularVelocity"));
    EXPECT_EQ(O::RB_DeactRefPos, Offset(v, "hkpRigidBody", "motion.deactivationRefPosition"));
    EXPECT_EQ(O::RB_DeactRefOrient, Offset(v, "hkpRigidBody", "motion.deactivationRefOrientation"));
    EXPECT_EQ(O::RB_SavedMotion, Offset(v, "hkpRigidBody", "motion.savedMotion"));
    EXPECT_EQ(O::RB_SavedQualityIdx, Offset(v, "hkpRigidBody", "motion.savedQualityTypeIndex"));
    EXPECT_EQ(O::RB_GravityFactor, Offset(v, "hkpRigidBody", "motion.gravityFactor"));
    EXPECT_EQ(O::RB_LocalFrame, Offset(v, "hkpRigidBody", "localFrame"));
    EXPECT_EQ(O::RB_TotalSize, Reg(v).Find("hkpRigidBody")->size);
}
