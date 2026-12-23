#include "havok/writer/hkx_writer.h"
#include "havok/classes/hk_classes.h"
#include "havok/classes/hk_ufloat8.h"

#include <cmath>
#include <fstream>
#include <cstring>
#include <map>
#include <algorithm>
#include <iostream>
#include <filesystem>

namespace Hkx {


// --- Primitive write helpers ---

void HkxWriter::Reset() {
    m_DataSection.clear();
    m_ClassnamesSection.clear();
    m_RegisteredClasses.clear();
    m_LocalFixups.clear();
    m_GlobalFixups.clear();
    m_VirtualFixups.clear();
    m_WrittenShapes.clear();
    m_ContentsOffset = 0;
    m_Error.clear();
}

void HkxWriter::WriteU8(uint8_t v) { m_DataSection.push_back(v); }
void HkxWriter::WriteU16(uint16_t v) { WriteBytes(&v, 2); }
void HkxWriter::WriteU32(uint32_t v) { WriteBytes(&v, 4); }
void HkxWriter::WriteFloat(float v) { WriteBytes(&v, 4); }

void HkxWriter::WriteVector4(const Vector4& v) {
    WriteFloat(v.x); WriteFloat(v.y); WriteFloat(v.z); WriteFloat(v.w);
}

void HkxWriter::WriteQuaternion(const Quaternion& q) {
    WriteFloat(q.x); WriteFloat(q.y); WriteFloat(q.z); WriteFloat(q.w);
}

void HkxWriter::WriteTransform(const Transform& t) {
    WriteVector4(t.col0);
    WriteVector4(t.col1);
    WriteVector4(t.col2);
    WriteVector4(t.translation);
}

void HkxWriter::WriteBytes(const void* data, size_t size) {
    auto* p = static_cast<const uint8_t*>(data);
    m_DataSection.insert(m_DataSection.end(), p, p + size);
}

// --- Random-access writers ---

void HkxWriter::WriteU8At(uint32_t pos, uint8_t v) {
    m_DataSection[pos] = v;
}

void HkxWriter::WriteU16At(uint32_t pos, uint16_t v) {
    std::memcpy(&m_DataSection[pos], &v, 2);
}

void HkxWriter::WriteU32At(uint32_t pos, uint32_t v) {
    std::memcpy(&m_DataSection[pos], &v, 4);
}

void HkxWriter::WriteI8At(uint32_t pos, int8_t v) {
    m_DataSection[pos] = static_cast<uint8_t>(v);
}

void HkxWriter::WriteFloatAt(uint32_t pos, float v) {
    std::memcpy(&m_DataSection[pos], &v, 4);
}

void HkxWriter::WriteVector4At(uint32_t pos, const Vector4& v) {
    WriteFloatAt(pos, v.x);
    WriteFloatAt(pos + 4, v.y);
    WriteFloatAt(pos + 8, v.z);
    WriteFloatAt(pos + 12, v.w);
}

void HkxWriter::WriteQuaternionAt(uint32_t pos, const Quaternion& q) {
    WriteFloatAt(pos, q.x);
    WriteFloatAt(pos + 4, q.y);
    WriteFloatAt(pos + 8, q.z);
    WriteFloatAt(pos + 12, q.w);
}

void HkxWriter::WriteTransformAt(uint32_t pos, const Transform& t) {
    WriteVector4At(pos, t.col0);
    WriteVector4At(pos + 16, t.col1);
    WriteVector4At(pos + 32, t.col2);
    WriteVector4At(pos + 48, t.translation);
}

void HkxWriter::Pad(size_t alignment) {
    while (m_DataSection.size() % alignment != 0) m_DataSection.push_back(0);
}

void HkxWriter::PadTo(size_t target) {
    while (m_DataSection.size() < target) m_DataSection.push_back(0);
}

uint32_t HkxWriter::Pos() const {
    return static_cast<uint32_t>(m_DataSection.size());
}

uint32_t HkxWriter::WriteArray(uint32_t count) {
    uint32_t ptrOffset = Pos();
    WriteU32(0);     // pointer (will be resolved via local fixup)
    WriteU32(count); // size
    WriteU32(count | 0x80000000); // capacityAndFlags (DONT_DEALLOCATE flag)
    return ptrOffset;
}

// --- Class registration ---

uint32_t HkxWriter::RegisterClass(const std::string& name) {
    auto it = m_RegisteredClasses.find(name);
    if (it != m_RegisteredClasses.end()) return it->second.nameOffset;

    // The signature the 1.10.64 client computes for the 7.1 class (hkClass::getSignature).
    uint32_t sig = 0;
    if (const auto* reg = lu::assets::havok::FindHkClassRegistry("Havok-7.1.0-r1")) {
        if (const auto* cls = reg->Find(name)) sig = cls->signature;
    }

    // Write to classnames section: [u32 signature][u8 0x09][null-terminated name]
    auto& cs = m_ClassnamesSection;
    auto writeCsU32 = [&](uint32_t v) {
        cs.push_back(v & 0xFF); cs.push_back((v >> 8) & 0xFF);
        cs.push_back((v >> 16) & 0xFF); cs.push_back((v >> 24) & 0xFF);
    };
    writeCsU32(sig);
    cs.push_back(0x09);
    uint32_t nameOffset = static_cast<uint32_t>(cs.size());
    for (char c : name) cs.push_back(static_cast<uint8_t>(c));
    cs.push_back(0);

    m_RegisteredClasses[name] = {sig, nameOffset};
    return nameOffset;
}

// --- Fixup tracking ---

void HkxWriter::AddLocalFixup(uint32_t srcOffset, uint32_t dstOffset) {
    m_LocalFixups.push_back({srcOffset, dstOffset});
}

void HkxWriter::AddGlobalFixup(uint32_t srcOffset, uint32_t dstSectionIndex, uint32_t dstOffset) {
    m_GlobalFixups.push_back({srcOffset, dstSectionIndex, dstOffset});
}

void HkxWriter::AddVirtualFixup(uint32_t dataOffset, const std::string& className) {
    RegisterClass(className);
    m_VirtualFixups.push_back({dataOffset, className});
}

// The rotation part of a Transform (columns col0..col2) as a quaternion
// (x, y, z, w), w >= 0 when the trace is positive.
static Quaternion QuaternionFromRotation(const Transform& t) {
    const float m00 = t.col0.x, m10 = t.col0.y, m20 = t.col0.z;
    const float m01 = t.col1.x, m11 = t.col1.y, m21 = t.col1.z;
    const float m02 = t.col2.x, m12 = t.col2.y, m22 = t.col2.z;
    Quaternion q;
    float trace = m00 + m11 + m22;
    if (trace > 0.0f) {
        float s = std::sqrt(trace + 1.0f) * 2.0f;
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q = {0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q = {(m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q = {(m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s};
    }
    return q;
}

// --- Shape serializers ---

uint32_t HkxWriter::WriteShape(const ShapeInfo& shape) {
    // Check if already written (dedup by original data offset)
    if (shape.dataOffset != 0) {
        auto it = m_WrittenShapes.find(shape.dataOffset);
        if (it != m_WrittenShapes.end()) return it->second;
    }

    Pad(16);
    uint32_t offset = Pos();

    if (shape.dataOffset != 0) {
        m_WrittenShapes[shape.dataOffset] = offset;
    }

    switch (shape.type) {
    case ShapeType::Box: {
        AddVirtualFixup(offset, "hkpBoxShape");
        WriteU32(0);              // +0x00 vtable
        WriteU16(0); WriteU16(0); // +0x04
        WriteU32(shape.userData);  // +0x08
        WriteU32(shape.shapeTypeEnum); // +0x0C
        WriteFloat(shape.radius);  // +0x10
        PadTo(offset + 32);        // pad to +0x20
        WriteVector4(shape.halfExtents); // +0x20
        PadTo(offset + 48);
        break;
    }

    case ShapeType::Sphere: {
        AddVirtualFixup(offset, "hkpSphereShape");
        WriteU32(0);
        WriteU16(0); WriteU16(0);
        WriteU32(shape.userData);
        WriteU32(shape.shapeTypeEnum);
        WriteFloat(shape.radius);
        Pad(16);
        break;
    }

    case ShapeType::Capsule: {
        AddVirtualFixup(offset, "hkpCapsuleShape");
        WriteU32(0);
        WriteU16(0); WriteU16(0);
        WriteU32(shape.userData);
        WriteU32(shape.shapeTypeEnum);
        WriteFloat(shape.radius);
        PadTo(offset + 32);
        WriteVector4(shape.vertexA);
        WriteVector4(shape.vertexB);
        Pad(16);
        break;
    }

    case ShapeType::Cylinder: {
        AddVirtualFixup(offset, "hkpCylinderShape");
        WriteU32(0);               // +0x00
        WriteU16(0); WriteU16(0);  // +0x04
        WriteU32(shape.userData);   // +0x08
        WriteU32(shape.shapeTypeEnum); // +0x0C
        WriteFloat(shape.radius);   // +0x10
        WriteFloat(shape.cylRadius); // +0x14
        WriteFloat(shape.cylBaseRadiusFactor); // +0x18
        PadTo(offset + 32);         // pad to +0x20
        WriteVector4(shape.vertexA);       // +0x20
        WriteVector4(shape.vertexB);       // +0x30
        WriteVector4(shape.perpendicular1); // +0x40
        WriteVector4(shape.perpendicular2); // +0x50
        Pad(16);
        break;
    }

    case ShapeType::ConvexVertices: {
        AddVirtualFixup(offset, "hkpConvexVerticesShape");
        WriteU32(0);              // +0x00 vtable
        WriteU16(0); WriteU16(0); // +0x04 memSizeAndFlags + refCount
        WriteU32(shape.userData);  // +0x08 userData
        WriteU32(shape.shapeTypeEnum); // +0x0C type
        WriteFloat(shape.radius);  // +0x10 radius
        PadTo(offset + Off::CVS_AabbHalfExtents); // pad to +0x20
        WriteVector4(shape.aabbHalfExtents);       // +0x20
        WriteVector4(shape.aabbCenter);             // +0x30
        // Rotated vertices array at +0x40
        uint32_t vertArrayPtrOff = WriteArray(static_cast<uint32_t>(shape.rotatedVertices.size()));
        // numVertices at +0x4C
        WriteU32(static_cast<uint32_t>(shape.numVertices));
        // Plane equations offset differs by version:
        //   v5/v6: +0x50 (immediately after numVertices)
        //   v7:    +0x54 (4 bytes padding after numVertices)
        PadTo(offset + Off::CVS_PlaneEquations(m_FileVersion));
        uint32_t planeArrayPtrOff = WriteArray(static_cast<uint32_t>(shape.planeEquations.size()));
        // Connectivity pointer
        PadTo(offset + Off::CVS_Connectivity(m_FileVersion));
        WriteU32(0);
        Pad(16);

        // Write rotated vertices data
        if (!shape.rotatedVertices.empty()) {
            Pad(16);
            uint32_t vertDataOff = Pos();
            AddLocalFixup(vertArrayPtrOff, vertDataOff);
            for (const auto& ftp : shape.rotatedVertices) {
                WriteVector4(ftp.xs);
                WriteVector4(ftp.ys);
                WriteVector4(ftp.zs);
            }
        }

        // Write plane equations data
        if (!shape.planeEquations.empty()) {
            Pad(16);
            uint32_t planeDataOff = Pos();
            AddLocalFixup(planeArrayPtrOff, planeDataOff);
            for (const auto& p : shape.planeEquations) {
                WriteVector4(p);
            }
        }
        break;
    }

    case ShapeType::Transform: {
        AddVirtualFixup(offset, "hkpTransformShape");
        WriteU32(0);               // +0x00
        WriteU16(0); WriteU16(0);  // +0x04
        WriteU32(shape.userData);   // +0x08
        WriteU32(shape.shapeTypeEnum); // +0x0C
        WriteU32(0);               // +0x10 padding
        uint32_t childPtrOff = Pos(); // +0x14
        WriteU32(0);               // child shape ptr
        PadTo(offset + 32);
        // +0x20 rotation: the transform's rotation as a quaternion, which LU's
        // files carry alongside the matrix
        WriteQuaternion(QuaternionFromRotation(shape.childTransform));
        WriteTransform(shape.childTransform); // +0x30 (64 bytes)
        Pad(16);

        // Write child shape and create global fixup
        if (!shape.children.empty()) {
            uint32_t childOff = WriteShape(shape.children[0]);
            AddGlobalFixup(childPtrOff, 2, childOff); // section 2 = data
        }
        break;
    }

    case ShapeType::ConvexTransform: {
        AddVirtualFixup(offset, "hkpConvexTransformShape");
        WriteU32(0);               // +0x00
        WriteU16(0); WriteU16(0);  // +0x04
        WriteU32(shape.userData);   // +0x08
        WriteU32(shape.shapeTypeEnum); // +0x0C
        WriteFloat(shape.radius);   // +0x10
        PadTo(offset + 24);        // pad to +0x18
        uint32_t childPtrOff = Pos(); // +0x18
        WriteU32(0);               // child ptr
        PadTo(offset + 32);        // pad to +0x20 for transform
        WriteTransform(shape.childTransform); // +0x20 (64 bytes)
        Pad(16);

        if (!shape.children.empty()) {
            uint32_t childOff = WriteShape(shape.children[0]);
            AddGlobalFixup(childPtrOff, 2, childOff);
        }
        break;
    }

    case ShapeType::ConvexTranslate: {
        AddVirtualFixup(offset, "hkpConvexTranslateShape");
        WriteU32(0);               // +0x00
        WriteU16(0); WriteU16(0);  // +0x04
        WriteU32(shape.userData);   // +0x08
        WriteU32(shape.shapeTypeEnum); // +0x0C
        WriteFloat(shape.radius);   // +0x10
        PadTo(offset + 24);        // pad to +0x18
        uint32_t childPtrOff = Pos(); // +0x18
        WriteU32(0);               // child ptr
        PadTo(offset + 32);        // pad to +0x20
        WriteVector4(shape.translation); // +0x20
        Pad(16);

        if (!shape.children.empty()) {
            uint32_t childOff = WriteShape(shape.children[0]);
            AddGlobalFixup(childPtrOff, 2, childOff);
        }
        break;
    }

    case ShapeType::List: {
        // hkpListShape (7.1, 112 bytes): hkpShapeCollection puts the
        // hkpShapeContainer interface vtable at +0x10, disableWelding at +0x14,
        // collectionType at +0x15.
        AddVirtualFixup(offset, "hkpListShape");
        WriteU32(0);               // +0x00
        WriteU16(0); WriteU16(0);  // +0x04
        WriteU32(shape.userData);   // +0x08
        WriteU32(shape.shapeTypeEnum); // +0x0C
        WriteU32(0);               // +0x10 hkpShapeContainer vtable
        WriteU8(shape.disableWelding ? 1 : 0); // +0x14
        WriteU8(shape.collectionType);          // +0x15 (COLLECTION_LIST = 0)
        PadTo(offset + 24);
        // ChildInfo array at +0x18
        uint32_t childArrayPtrOff = WriteArray(static_cast<uint32_t>(shape.children.size()));
        WriteU16(shape.listFlags);       // +0x24
        WriteU16(shape.numDisabledChildren); // +0x26
        PadTo(offset + 48);        // pad to +0x30 for Vector4 alignment
        WriteVector4(shape.listAabbHalfExtents); // +0x30
        WriteVector4(shape.listAabbCenter);       // +0x40
        // +0x50 enabledChildren[8]: every child enabled, as in LU's files
        for (int i = 0; i < 8; i++) WriteU32(0xFFFFFFFFu);

        // First write all child shapes so we have their offsets
        std::vector<uint32_t> childShapeOffsets;
        for (const auto& child : shape.children) {
            childShapeOffsets.push_back(WriteShape(child));
        }

        // Now write the ChildInfo array data
        Pad(16);
        uint32_t childInfoDataOff = Pos();
        AddLocalFixup(childArrayPtrOff, childInfoDataOff);
        for (size_t i = 0; i < shape.children.size(); i++) {
            // ChildInfo {shape*, collisionFilterInfo, shapeSize, numChildShapes}
            uint32_t entryOff = Pos();
            WriteU32(0); // shape ptr (global fixup)
            uint32_t filterInfo = (i < shape.childCollisionFilterInfos.size()) ?
                shape.childCollisionFilterInfos[i] : 0;
            WriteU32(filterInfo);
            WriteU32(0); // shapeSize (runtime)
            WriteU32(0); // numChildShapes (runtime)
            AddGlobalFixup(entryOff, 2, childShapeOffsets[i]);
        }
        break;
    }

    case ShapeType::SimpleContainer: {
        // The reader hands storage extended meshes back as SimpleContainer
        // (vertices + triangles); write them as what they were.
        if (shape.className == "hkpStorageExtendedMeshShape") {
            offset = WriteExtendedMesh(shape);
            break;
        }
        // hkpSimpleMeshShape (7.1, 68 bytes): container vtable at +0x10,
        // disableWelding +0x14, collectionType +0x15 (COLLECTION_SIMPLE_MESH = 4).
        AddVirtualFixup(offset, "hkpSimpleMeshShape");
        WriteU32(0);               // +0x00
        WriteU16(0); WriteU16(0);  // +0x04
        WriteU32(shape.userData);   // +0x08
        WriteU32(shape.shapeTypeEnum); // +0x0C
        WriteU32(0);               // +0x10 hkpShapeContainer vtable
        WriteU8(shape.disableWelding ? 1 : 0); // +0x14
        WriteU8(shape.collectionType);          // +0x15
        PadTo(offset + 24);
        // Vertices array at +0x18
        uint32_t vertArrayPtrOff = WriteArray(static_cast<uint32_t>(shape.planeEquations.size()));
        // Triangles array at +0x24
        uint32_t triArrayPtrOff = WriteArray(static_cast<uint32_t>(shape.triangles.size()));
        // MaterialIndices array at +0x30 (empty)
        WriteArray(0);
        // Radius at +0x3C
        WriteFloat(shape.meshRadius);
        // WeldingType at +0x40
        WriteU8(shape.weldingType);
        Pad(16);

        if (!shape.planeEquations.empty()) {
            Pad(16);
            uint32_t vertDataOff = Pos();
            AddLocalFixup(vertArrayPtrOff, vertDataOff);
            for (const auto& v : shape.planeEquations) {
                WriteVector4(v);
            }
        }
        // hkpSimpleMeshShape::Triangle {int a, b, c; uint16 weldingInfo} (16 bytes)
        if (!shape.triangles.empty()) {
            Pad(16);
            uint32_t triDataOff = Pos();
            AddLocalFixup(triArrayPtrOff, triDataOff);
            for (const auto& t : shape.triangles) {
                WriteU32(t.a); WriteU32(t.b); WriteU32(t.c);
                WriteU16(0); WriteU16(0);
            }
        }
        break;
    }

    case ShapeType::Mopp: {
        // A MOPP tree is only usable with its byte code, which this writer
        // cannot build. Without code, write the child in the tree's place:
        // Havok collides against the bare shape collection, only slower.
        if (!shape.moppCode || shape.moppCode->data.empty()) {
            m_DataSection.resize(offset);
            if (shape.dataOffset != 0) m_WrittenShapes.erase(shape.dataOffset);
            if (shape.children.empty()) {
                m_Error = "hkpMoppBvTreeShape without MOPP code or child";
                return offset;
            }
            uint32_t childOff = WriteShape(shape.children[0]);
            if (shape.dataOffset != 0) m_WrittenShapes[shape.dataOffset] = childOff;
            return childOff;
        }
        // hkpMoppBvTreeShape (7.1, 64 bytes) and its hkpMoppCode (48 bytes),
        // laid out from the client's 7.1 class table. LU's files leave the
        // runtime copies (moppData, moppDataSize, codeInfoCopy) zero.
        const auto* reg = lu::assets::havok::FindHkClassRegistry("Havok-7.1.0-r1");
        const auto* treeClass = reg->Find("hkpMoppBvTreeShape");
        const auto* codeClass = reg->Find("hkpMoppCode");
        auto at = [&](const lu::assets::havok::HkClass* c, uint32_t base, const char* path) {
            return base + reg->FindMember(*c, path).offset;
        };
        AddVirtualFixup(offset, "hkpMoppBvTreeShape");
        PadTo(offset + treeClass->size);
        WriteU32At(offset + 0x08, shape.userData);
        WriteU32At(offset + 0x0C, shape.shapeTypeEnum);
        WriteU8At(at(treeClass, offset, "bvTreeType"), 0); // BVTREE_MOPP
        uint32_t codePtrOff = at(treeClass, offset, "code");
        uint32_t childPtrOff = at(treeClass, offset, "child.childShape");

        Pad(16);
        uint32_t codeOff = Pos();
        AddVirtualFixup(codeOff, "hkpMoppCode");
        PadTo(codeOff + codeClass->size);
        const auto& mc = *shape.moppCode;
        WriteVector4At(at(codeClass, codeOff, "info.offset"), mc.offset);
        uint32_t dataArr = at(codeClass, codeOff, "data");
        auto n = static_cast<uint32_t>(mc.data.size());
        WriteU32At(dataArr + 4, n);
        WriteU32At(dataArr + 8, n | 0x80000000u);
        WriteU8At(at(codeClass, codeOff, "buildType"), static_cast<uint8_t>(mc.buildType));
        Pad(16);
        AddLocalFixup(dataArr, Pos());
        WriteBytes(mc.data.data(), mc.data.size());
        Pad(16);
        AddGlobalFixup(codePtrOff, 2, codeOff);

        if (!shape.children.empty()) {
            uint32_t childOff = WriteShape(shape.children[0]);
            AddGlobalFixup(childPtrOff, 2, childOff);
        }
        break;
    }

    case ShapeType::ExtendedMesh:
        offset = WriteExtendedMesh(shape);
        break;

    default:
        // Unknown shape type - write minimal stub
        AddVirtualFixup(offset, shape.className.empty() ? "hkpShape" : shape.className);
        WriteU32(0);
        WriteU16(0); WriteU16(0);
        WriteU32(shape.userData);
        WriteU32(shape.shapeTypeEnum);
        Pad(16);
        break;
    }

    // ExtendedMesh moves `offset` past its storage object to the shape itself
    if (shape.dataOffset != 0) m_WrittenShapes[shape.dataOffset] = offset;
    return offset;
}

// hkpStorageExtendedMeshShape (7.1, 272 bytes), laid out from the client's 7.1
// class table and filled the way LU's own files are:
// - triangles: one hkpStorageExtendedMeshShapeMeshSubpartStorage with the
//   vertices and 32-bit indices 16 bytes apart (a, b, c, 0), one triangles
//   subpart (also copied into embeddedTrianglesSubpart), per-triangle
//   weldingInfo;
// - convex children: one shapes subpart listing them, identity rotation and
//   zero translation, and an empty hkpStorageExtendedMeshShapeShapeSubpartStorage.
// The children are written first, then the storage objects, then the shape.
uint32_t HkxWriter::WriteExtendedMesh(const ShapeInfo& shape) {
    using lu::assets::havok::HkClass;
    const auto* reg = lu::assets::havok::FindHkClassRegistry("Havok-7.1.0-r1");
    const HkClass* emsClass = reg->Find("hkpStorageExtendedMeshShape");
    const HkClass* triClass = reg->Find("hkpExtendedMeshShapeTrianglesSubpart");
    const HkClass* shpClass = reg->Find("hkpExtendedMeshShapeShapesSubpart");
    const HkClass* meshStore = reg->Find("hkpStorageExtendedMeshShapeMeshSubpartStorage");
    const HkClass* shapeStore = reg->Find("hkpStorageExtendedMeshShapeShapeSubpartStorage");
    auto at = [&](const HkClass* c, uint32_t base, const char* path) {
        return base + reg->FindMember(*c, path).offset;
    };
    auto writeArrayAt = [&](uint32_t field, uint32_t count) {
        WriteU32At(field, 0);
        WriteU32At(field + 4, count);
        WriteU32At(field + 8, count | 0x80000000u);
    };
    auto emptyArrays = [&](const HkClass* c, uint32_t base) {
        for (const HkClass* k = c; k; k = reg->Parent(*k)) {
            for (const auto& m : k->DeclaredMembers()) {
                if (m.type == lu::assets::havok::HkType::Array) writeArrayAt(base + m.offset, 0);
            }
        }
    };

    const auto numTris = static_cast<uint32_t>(shape.triangles.size());
    const auto numVerts = static_cast<uint32_t>(shape.planeEquations.size());
    const auto numChildren = static_cast<uint32_t>(shape.children.size());

    std::vector<uint32_t> childOffsets;
    for (const auto& c : shape.children) childOffsets.push_back(WriteShape(c));

    uint32_t meshStoreOff = 0;
    if (numTris) {
        Pad(16);
        meshStoreOff = Pos();
        AddVirtualFixup(meshStoreOff, "hkpStorageExtendedMeshShapeMeshSubpartStorage");
        PadTo(meshStoreOff + meshStore->size);
        emptyArrays(meshStore, meshStoreOff);
        uint32_t vArr = at(meshStore, meshStoreOff, "vertices");
        uint32_t iArr = at(meshStore, meshStoreOff, "indices32");
        writeArrayAt(vArr, numVerts);
        writeArrayAt(iArr, numTris * 4);
        Pad(16);
        AddLocalFixup(vArr, Pos());
        for (const auto& v : shape.planeEquations) WriteVector4(v);
        Pad(16);
        AddLocalFixup(iArr, Pos());
        for (const auto& t : shape.triangles) { WriteU32(t.a); WriteU32(t.b); WriteU32(t.c); WriteU32(0); }
    }
    uint32_t shapeStoreOff = 0;
    if (numChildren) {
        Pad(16);
        shapeStoreOff = Pos();
        AddVirtualFixup(shapeStoreOff, "hkpStorageExtendedMeshShapeShapeSubpartStorage");
        PadTo(shapeStoreOff + shapeStore->size);
        emptyArrays(shapeStore, shapeStoreOff);
    }

    Pad(16);
    uint32_t offset = Pos();
    AddVirtualFixup(offset, "hkpStorageExtendedMeshShape");
    PadTo(offset + emsClass->size);
    emptyArrays(emsClass, offset);
    WriteU32At(at(emsClass, offset, "userData"), shape.userData);
    WriteU32At(offset + 0x0C, shape.shapeTypeEnum); // hkpShape::type (runtime)
    WriteU8At(at(emsClass, offset, "disableWelding"), shape.disableWelding ? 1 : 0);
    WriteU8At(at(emsClass, offset, "collectionType"), 1); // COLLECTION_EXTENDED_MESH
    auto writeTriSubpart = [&](uint32_t base) {
        WriteU8At(at(triClass, base, "type"), 0);                      // SUBPART_TRIANGLES
        WriteU8At(at(triClass, base, "materialIndexStridingType"), 1); // MATERIAL_INDICES_INT8
        WriteU16At(at(triClass, base, "numMaterials"), 1);
        WriteU32At(at(triClass, base, "numTriangleShapes"), numTris);
        WriteU32At(at(triClass, base, "vertexStriding"), 16);
        WriteU32At(at(triClass, base, "numVertices"), numVerts);
        WriteU32At(at(triClass, base, "indexStriding"), 16);
        WriteU8At(at(triClass, base, "stridingType"), 3);              // INDICES_INT32 (7.1 values)
    };
    if (numTris) writeTriSubpart(at(emsClass, offset, "embeddedTrianglesSubpart"));
    WriteVector4At(at(emsClass, offset, "scaling"), {1, 1, 1, 1});

    // AABB of the vertices and of the children's own extents.
    float bmin[3] = {1e30f, 1e30f, 1e30f}, bmax[3] = {-1e30f, -1e30f, -1e30f};
    auto grow = [&](float x, float y, float z, float hx, float hy, float hz) {
        bmin[0] = std::min(bmin[0], x - hx); bmin[1] = std::min(bmin[1], y - hy); bmin[2] = std::min(bmin[2], z - hz);
        bmax[0] = std::max(bmax[0], x + hx); bmax[1] = std::max(bmax[1], y + hy); bmax[2] = std::max(bmax[2], z + hz);
    };
    for (const auto& v : shape.planeEquations) grow(v.x, v.y, v.z, 0, 0, 0);
    for (const auto& c : shape.children) {
        const auto& h = c.type == ShapeType::ConvexVertices ? c.aabbHalfExtents : c.halfExtents;
        const auto& m = c.type == ShapeType::ConvexVertices ? c.aabbCenter : Vector4{};
        grow(m.x, m.y, m.z, h.x + c.radius, h.y + c.radius, h.z + c.radius);
    }
    if (bmin[0] > bmax[0]) { for (int i = 0; i < 3; i++) bmin[i] = bmax[i] = 0; }
    WriteVector4At(at(emsClass, offset, "aabbHalfExtents"),
        {(bmax[0]-bmin[0])*0.5f, (bmax[1]-bmin[1])*0.5f, (bmax[2]-bmin[2])*0.5f, 0});
    WriteVector4At(at(emsClass, offset, "aabbCenter"),
        {(bmin[0]+bmax[0])*0.5f, (bmin[1]+bmax[1])*0.5f, (bmin[2]+bmax[2])*0.5f, 1});
    WriteU32At(at(emsClass, offset, "numBitsForSubpartIndex"), 12);
    WriteU8At(at(emsClass, offset, "weldingType"), shape.weldingType);
    WriteU32At(at(emsClass, offset, "cachedNumChildShapes"), numTris + numChildren);
    WriteFloatAt(at(emsClass, offset, "triangleRadius"), shape.meshRadius);

    uint32_t triArr = at(emsClass, offset, "trianglesSubparts");
    uint32_t shpArr = at(emsClass, offset, "shapesSubparts");
    uint32_t weldArr = at(emsClass, offset, "weldingInfo");
    uint32_t msArr = at(emsClass, offset, "meshstorage");
    uint32_t ssArr = at(emsClass, offset, "shapestorage");
    writeArrayAt(triArr, numTris ? 1 : 0);
    writeArrayAt(shpArr, numChildren ? 1 : 0);
    writeArrayAt(weldArr, numTris);
    writeArrayAt(msArr, numTris ? 1 : 0);
    writeArrayAt(ssArr, numChildren ? 1 : 0);

    if (numTris) {
        Pad(16);
        uint32_t sub = Pos();
        PadTo(sub + triClass->size);
        writeTriSubpart(sub);
        AddLocalFixup(triArr, sub);
        Pad(16);
        AddLocalFixup(weldArr, Pos());
        for (uint32_t i = 0; i < numTris; i++) WriteU16(0);
    }
    if (numChildren) {
        Pad(16);
        uint32_t sub = Pos();
        PadTo(sub + shpClass->size);
        AddLocalFixup(shpArr, sub);
        WriteU8At(at(shpClass, sub, "type"), 1);                      // SUBPART_SHAPE
        WriteU8At(at(shpClass, sub, "materialIndexStridingType"), 1); // MATERIAL_INDICES_INT8
        WriteU16At(at(shpClass, sub, "numMaterials"), 1);
        WriteVector4At(at(shpClass, sub, "rotation"), {0, 0, 0, 1});
        uint32_t cArr = at(shpClass, sub, "childShapes");
        writeArrayAt(cArr, numChildren);
        Pad(16);
        AddLocalFixup(cArr, Pos());
        for (uint32_t c : childOffsets) {
            AddGlobalFixup(Pos(), 2, c);
            WriteU32(0);
        }
    }
    Pad(16);
    if (numTris) {
        AddLocalFixup(msArr, Pos());
        AddGlobalFixup(Pos(), 2, meshStoreOff);
        WriteU32(0);
    }
    if (numChildren) {
        AddLocalFixup(ssArr, Pos());
        AddGlobalFixup(Pos(), 2, shapeStoreOff);
        WriteU32(0);
    }
    return offset;
}

uint32_t HkxWriter::WriteRigidBody(const RigidBodyInfo& rb) {
    Pad(16);
    uint32_t base = Pos();
    AddVirtualFixup(base, "hkpRigidBody");

    // hkpRigidBody serialized layout (Havok 7.1, 32-bit):
    //
    // Binary packfiles store objects at their full runtime size (0x220 = 544 bytes)
    // with nosave fields zeroed. All offsets from hkx_binary_offsets.h, verified
    // via Ghidra RE of legouniverse.exe Havok reflection metadata.
    //
    // Pre-allocate the full object zeroed, then write fields at exact offsets.
    PadTo(base + Off::RB_TotalSize);

    // hkBaseObject + hkReferencedObject (vtable, memSizeAndFlags, refCount) — zeros

    // hkpWorldObject
    // +0x08: world ptr (nosave, serialized as 0) — already zero
    WriteU32At(base + Off::RB_UserData, rb.userData);

    // hkpCollidable (embedded at +0x10)
    uint32_t shapePtrOff = base + Off::RB_Shape;
    // shape ptr written as 0, patched via global fixup below
    WriteU32At(base + Off::RB_ShapeKey, rb.shapeKey);
    WriteU32At(base + Off::RB_CollFilterInfo, rb.collisionFilterInfo);
    WriteI8At(base + Off::RB_QualityType, rb.qualityType);
    WriteFloatAt(base + Off::RB_AllowedPenDepth, rb.allowedPenetrationDepth);

    // Saved members every LU 7.1 rigid body holds the same value in (the
    // entity's defaults): broad-phase handle type 1 (an entity), SPU
    // collision-callback filters 3 and 1, storageIndex 0xFFFF (none).
    {
        const auto* reg = lu::assets::havok::FindHkClassRegistry("Havok-7.1.0-r1");
        const auto* rbClass = reg->Find("hkpRigidBody");
        auto at = [&](const char* path) { return base + reg->FindMember(*rbClass, path).offset; };
        WriteI8At(at("collidable.broadPhaseHandle.type"), 1);
        WriteU8At(at("spuCollisionCallback.eventFilter"), 3);
        WriteU8At(at("spuCollisionCallback.userFilter"), 1);
        WriteU16At(at("storageIndex"), 0xFFFF);
    }

    // Name pointer at +0x74 — patched via local fixup below
    uint32_t namePtrOff = base + Off::RB_Name;

    // hkpMaterial (at +0x8C, 12 bytes)
    WriteI8At(base + Off::RB_ResponseType, rb.material.responseType);
    WriteFloatAt(base + Off::RB_Friction, rb.material.friction);
    WriteFloatAt(base + Off::RB_Restitution, rb.material.restitution);

    // hkpEntity fields
    WriteFloatAt(base + Off::RB_DamageMultiplier, rb.damageMultiplier);
    WriteU16At(base + Off::RB_ContactCBDelay, rb.contactPointCallbackDelay);
    WriteI8At(base + Off::RB_AutoRemoveLevel, rb.autoRemoveLevel);
    WriteU8At(base + Off::RB_NumShapeKeysCPP, rb.numShapeKeysInContactPointProperties);
    WriteU8At(base + Off::RB_RespModFlags, rb.responseModifierFlags);
    WriteU32At(base + Off::RB_UID, rb.uid);

    // hkpMotion (embedded at +0xE0, size 0x120)
    WriteU8At(base + Off::RB_MotionType, static_cast<uint8_t>(rb.motion.type));
    WriteU8At(base + Off::RB_DeactIntCounter, rb.motion.deactivationIntegrateCounter);
    WriteU16At(base + Off::RB_DeactNumFrames, rb.motion.deactivationNumInactiveFrames[0]);
    WriteU16At(base + Off::RB_DeactNumFrames + 2, rb.motion.deactivationNumInactiveFrames[1]);

    // hkMotionState transform (hkTransform at +0xF0, 64 bytes)
    WriteTransformAt(base + Off::RB_Transform, rb.motion.motionState.transform);

    // hkSweptTransform (at +0x130)
    WriteVector4At(base + Off::RB_CenterOfMass0, rb.motion.motionState.centerOfMass0);
    WriteVector4At(base + Off::RB_CenterOfMass1, rb.motion.motionState.centerOfMass1);
    WriteQuaternionAt(base + Off::RB_Rotation0, rb.motion.motionState.rotation0);
    WriteQuaternionAt(base + Off::RB_Rotation1, rb.motion.motionState.rotation1);
    WriteVector4At(base + Off::RB_COMLocal, rb.motion.motionState.centerOfMassLocal);

    // Remaining hkMotionState fields
    WriteVector4At(base + Off::RB_DeltaAngle, rb.motion.motionState.deltaAngle);
    WriteFloatAt(base + Off::RB_ObjectRadius, rb.motion.motionState.objectRadius);
    WriteFloatAt(base + Off::RB_LinearDamping, rb.motion.motionState.linearDamping);
    WriteFloatAt(base + Off::RB_AngularDamping, rb.motion.motionState.angularDamping);

    // maxLinearVelocity and maxAngularVelocity are hkUFloat8 codes
    WriteU8At(base + Off::RB_MaxLinVel,
              lu::assets::havok::HkUFloat8FromReal(rb.motion.motionState.maxLinearVelocity));
    WriteU8At(base + Off::RB_MaxAngVel,
              lu::assets::havok::HkUFloat8FromReal(rb.motion.motionState.maxAngularVelocity));
    WriteU8At(base + Off::RB_DeactClass, rb.motion.motionState.deactivationClass);

    // hkpMotion physics fields
    WriteVector4At(base + Off::RB_InertiaInvMass, rb.motion.inertiaAndMassInv);
    WriteVector4At(base + Off::RB_LinearVelocity, rb.motion.linearVelocity);
    WriteVector4At(base + Off::RB_AngularVelocity, rb.motion.angularVelocity);
    WriteVector4At(base + Off::RB_DeactRefPos, rb.motion.deactivationRefPosition[0]);
    WriteVector4At(base + Off::RB_DeactRefPos + 16, rb.motion.deactivationRefPosition[1]);

    // gravityFactor is an hkHalf: the top 16 bits of the float (1.0 = 0x3F80)
    uint32_t gravBits;
    std::memcpy(&gravBits, &rb.motion.gravityFactor, 4);
    WriteU16At(base + Off::RB_GravityFactor, static_cast<uint16_t>(gravBits >> 16));

    // Write shape and set up global fixup
    if (rb.shape.type != ShapeType::Unknown) {
        uint32_t shapeOff = WriteShape(rb.shape);
        AddGlobalFixup(shapePtrOff, 2, shapeOff);
    }

    // Write name string data (appended after the rigid body object)
    if (!rb.name.empty()) {
        uint32_t nameDataOff = Pos();
        for (char c : rb.name) WriteU8(static_cast<uint8_t>(c));
        WriteU8(0);
        AddLocalFixup(namePtrOff, nameDataOff);
        Pad(4);
    }

    return base;
}

uint32_t HkxWriter::WritePhysicsSystem(const PhysicsSystemInfo& sys) {
    Pad(16);
    uint32_t offset = Pos();
    AddVirtualFixup(offset, "hkpPhysicsSystem");

    // Write header with placeholder arrays first
    WriteU32(0);               // +0x00 vtable
    WriteU16(0); WriteU16(0);  // +0x04

    // RigidBodies array at +0x08
    uint32_t rbArrayPtrOff = WriteArray(static_cast<uint32_t>(sys.rigidBodies.size()));
    // Constraints array at +0x14
    WriteArray(0);
    // Actions array at +0x20
    WriteArray(0);
    // Phantoms array at +0x2C
    WriteArray(0);
    // Name at +0x38
    uint32_t namePtrOff = Pos();
    WriteU32(0);
    WriteU32(sys.userData);
    WriteU8(sys.active ? 1 : 0);
    Pad(16);

    // Now write rigid bodies (children) - header is done, data grows after it
    std::vector<uint32_t> rbOffsets;
    for (const auto& rb : sys.rigidBodies) {
        rbOffsets.push_back(WriteRigidBody(rb));
    }

    // Write RB pointer array data
    if (!rbOffsets.empty()) {
        Pad(4);
        uint32_t rbArrayDataOff = Pos();
        AddLocalFixup(rbArrayPtrOff, rbArrayDataOff);
        for (uint32_t rbOff : rbOffsets) {
            uint32_t ptrOff = Pos();
            WriteU32(0);
            AddGlobalFixup(ptrOff, 2, rbOff);
        }
    }

    // Write name string
    if (!sys.name.empty()) {
        uint32_t nameDataOff = Pos();
        for (char c : sys.name) WriteU8(static_cast<uint8_t>(c));
        WriteU8(0);
        AddLocalFixup(namePtrOff, nameDataOff);
        Pad(4);
    }

    return offset;
}

uint32_t HkxWriter::WritePhysicsData(const PhysicsDataInfo& data) {
    Pad(16);
    uint32_t offset = Pos();
    AddVirtualFixup(offset, "hkpPhysicsData");

    // hkReferencedObject (8 bytes)
    WriteU32(0);
    WriteU16(0); WriteU16(0);

    // worldCinfo ptr (null)
    WriteU32(0);
    // Systems array
    uint32_t sysArrayPtrOff = WriteArray(static_cast<uint32_t>(data.systems.size()));
    Pad(16);

    // Write systems
    std::vector<uint32_t> sysOffsets;
    for (const auto& sys : data.systems) {
        sysOffsets.push_back(WritePhysicsSystem(sys));
    }

    // Write system pointer array
    if (!sysOffsets.empty()) {
        Pad(4);
        uint32_t sysArrayDataOff = Pos();
        AddLocalFixup(sysArrayPtrOff, sysArrayDataOff);
        for (uint32_t sysOff : sysOffsets) {
            uint32_t ptrOff = Pos();
            WriteU32(0);
            AddGlobalFixup(ptrOff, 2, sysOff);
        }
    }

    return offset;
}

// hkRootLevelContainer (7.1): namedVariants is an hkArray of
// {name, className, variant*} (12 bytes); LU's files put the container first
// in the data section and name it in the header as the contents object.
// The variants' object pointers are left for the caller to fix up; their
// slots are returned in objectSlots.
uint32_t HkxWriter::WriteRootLevelContainer(const std::vector<NamedVariant>& variants,
                                           std::vector<uint32_t>& objectSlots) {
    const auto* reg = lu::assets::havok::FindHkClassRegistry("Havok-7.1.0-r1");
    const auto* rlc = reg->Find("hkRootLevelContainer");
    const auto* nvc = reg->Find("hkRootLevelContainerNamedVariant");
    auto at = [&](const lu::assets::havok::HkClass* c, uint32_t base, const char* path) {
        return base + reg->FindMember(*c, path).offset;
    };

    Pad(16);
    uint32_t offset = Pos();
    AddVirtualFixup(offset, "hkRootLevelContainer");
    PadTo(offset + rlc->size);
    uint32_t arr = at(rlc, offset, "namedVariants");
    auto n = static_cast<uint32_t>(variants.size());
    WriteU32At(arr + 4, n);
    WriteU32At(arr + 8, n | 0x80000000u);
    Pad(16);
    if (variants.empty()) return offset;

    uint32_t entries = Pos();
    AddLocalFixup(arr, entries);
    PadTo(entries + n * nvc->size);
    struct PendingStr { uint32_t ptrOff; std::string str; };
    std::vector<PendingStr> strings;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t e = entries + i * nvc->size;
        strings.push_back({at(nvc, e, "name"), variants[i].name});
        strings.push_back({at(nvc, e, "className"), variants[i].className});
        objectSlots.push_back(at(nvc, e, "variant"));
    }
    for (const auto& ps : strings) {
        if (ps.str.empty()) continue;
        AddLocalFixup(ps.ptrOff, Pos());
        for (char c : ps.str) WriteU8(static_cast<uint8_t>(c));
        WriteU8(0);
    }
    Pad(16);
    return offset;
}

// --- Main write functions ---

// What a parsed file has that Encode leaves out; empty when that is nothing.
static std::string NotWritten(const ParseResult& r) {
    std::string out;
    auto add = [&](size_t n, const std::string& what) {
        if (n) out += (out.empty() ? "" : ", ") + std::to_string(n) + " " + what;
    };
    size_t constraints = 0, actions = 0, phantoms = 0, motions = 0;
    std::map<std::string, size_t> shapes;
    auto look = [&](const auto& self, const ShapeInfo& s) -> void {
        for (const auto& what : s.notKept) ++shapes[what];
        for (const auto& c : s.children) self(self, c);
    };
    auto body = [&](const RigidBodyInfo& b) {
        motions += b.hasSavedMotion;
        look(look, b.shape);
    };
    if (r.physicsData.empty()) for (const auto& b : r.rigidBodies) body(b);
    for (const auto& d : r.physicsData)
        for (const auto& s : d.systems) {
            constraints += s.constraintOffsets.size();
            actions += s.actionOffsets.size();
            phantoms += s.phantomOffsets.size();
            for (const auto& b : s.rigidBodies) body(b);
        }
    add(constraints, "constraint(s)");
    add(actions, "action(s)");
    add(phantoms, "phantom(s)");
    add(motions, "saved motion(s) of keyframed or fixed bodies");
    for (const auto& [what, n] : shapes) add(n, "shape(s) with " + what);
    add(r.physicsData.size() > 1 ? r.physicsData.size() - 1 : 0, "further hkpPhysicsData");
    for (const auto& c : r.rootContainers)
        for (const auto& v : c.namedVariants)
            if (v.className != "hkpPhysicsData" && v.className != "hkPhysicsData") add(1, v.className);
    return out;
}

std::vector<uint8_t> HkxWriter::Encode(const ParseResult& result, const WriteOptions& options) {
    Reset();
    // Objects are laid out with the 7.1 class layouts (hkx_binary_offsets.h,
    // checked against havok/classes by the tests); other versions lay the same
    // classes out differently, so refuse them rather than write a file the
    // client would misread.
    if (options.havokVersion != "Havok-7.1.0-r1" || options.fileVersion != 7 || options.pointerSize != 4) {
        m_Error = "HkxWriter writes Havok-7.1.0-r1 packfiles (file version 7, 4-byte pointers) only; asked for '" +
                  options.havokVersion + "', file version " + std::to_string(options.fileVersion) +
                  ", pointer size " + std::to_string(options.pointerSize);
        return {};
    }
    m_FileVersion = options.fileVersion;

    if (result.physicsData.empty() && result.rigidBodies.empty()) {
        m_Error = "No physics objects to write";
        return {};
    }
    if (const std::string rest = NotWritten(result); !rest.empty() && !options.leaveOutTheRest) {
        m_Error = "HkxWriter writes rigid bodies and shapes only; this file also has " + rest;
        return {};
    }
    // hkRootLevelContainer first (the header's contents object), naming one
    // hkpPhysicsData "hkpPhysicsData", as LU's physics-only files do.
    NamedVariant nv;
    nv.name = "hkpPhysicsData";
    nv.className = "hkpPhysicsData";
    std::vector<uint32_t> slots;
    m_ContentsOffset = WriteRootLevelContainer({nv}, slots);

    uint32_t physDataOff;
    if (!result.physicsData.empty()) {
        physDataOff = WritePhysicsData(result.physicsData[0]);
    } else {
        // Loose rigid bodies: put them in one active system
        PhysicsSystemInfo sys;
        sys.active = true;
        sys.rigidBodies = result.rigidBodies;
        PhysicsDataInfo data;
        data.systems.push_back(sys);
        physDataOff = WritePhysicsData(data);
    }
    AddGlobalFixup(slots[0], 2, physDataOff);
    if (!m_Error.empty()) return {};

    return BuildFile(options);
}

bool HkxWriter::Write(const std::filesystem::path& outputPath,
                       const ParseResult& result,
                       const WriteOptions& options) {
    auto fileData = Encode(result, options);
    if (fileData.empty()) return false;

    std::ofstream file(outputPath, std::ios::binary);
    if (!file.is_open()) {
        m_Error = "Failed to open output file: " + outputPath.string();
        return false;
    }
    file.write(reinterpret_cast<const char*>(fileData.data()), fileData.size());
    return true;
}

bool HkxWriter::Write(const std::filesystem::path& outputPath,
                       const std::vector<RigidBodyInfo>& rigidBodies,
                       const WriteOptions& options) {
    ParseResult result;
    result.rigidBodies = rigidBodies;
    return Write(outputPath, result, options);
}

std::vector<uint8_t> HkxWriter::BuildFile(const WriteOptions& options) {
    // Pad classnames section
    while (m_ClassnamesSection.size() % 16 != 0) m_ClassnamesSection.push_back(0);
    uint32_t classnamesDataSize = static_cast<uint32_t>(m_ClassnamesSection.size());

    // Pad data section
    Pad(16);
    uint32_t dataSectionBodySize = Pos();

    // Build fixup sections
    std::vector<uint8_t> localFixupData;
    auto writeFixupU32 = [](std::vector<uint8_t>& buf, uint32_t v) {
        buf.push_back(v & 0xFF); buf.push_back((v >> 8) & 0xFF);
        buf.push_back((v >> 16) & 0xFF); buf.push_back((v >> 24) & 0xFF);
    };

    // Sort fixups by source offset
    std::sort(m_LocalFixups.begin(), m_LocalFixups.end(),
        [](const auto& a, const auto& b) { return a.src < b.src; });
    std::sort(m_GlobalFixups.begin(), m_GlobalFixups.end(),
        [](const auto& a, const auto& b) { return a.src < b.src; });

    for (const auto& f : m_LocalFixups) {
        writeFixupU32(localFixupData, f.src);
        writeFixupU32(localFixupData, f.dst);
    }
    // Sentinel
    writeFixupU32(localFixupData, 0xFFFFFFFF);
    writeFixupU32(localFixupData, 0xFFFFFFFF);

    std::vector<uint8_t> globalFixupData;
    for (const auto& f : m_GlobalFixups) {
        writeFixupU32(globalFixupData, f.src);
        writeFixupU32(globalFixupData, f.dstSection);
        writeFixupU32(globalFixupData, f.dst);
    }
    writeFixupU32(globalFixupData, 0xFFFFFFFF);
    writeFixupU32(globalFixupData, 0xFFFFFFFF);
    writeFixupU32(globalFixupData, 0xFFFFFFFF);

    std::vector<uint8_t> virtualFixupData;
    for (const auto& f : m_VirtualFixups) {
        auto it = m_RegisteredClasses.find(f.className);
        writeFixupU32(virtualFixupData, f.dataOffset);
        writeFixupU32(virtualFixupData, 0); // classnames section index
        writeFixupU32(virtualFixupData, it != m_RegisteredClasses.end() ? it->second.nameOffset : 0);
    }
    writeFixupU32(virtualFixupData, 0xFFFFFFFF);
    writeFixupU32(virtualFixupData, 0xFFFFFFFF);
    writeFixupU32(virtualFixupData, 0xFFFFFFFF);

    uint32_t localFixupsOffset = dataSectionBodySize;
    uint32_t globalFixupsOffset = localFixupsOffset + static_cast<uint32_t>(localFixupData.size());
    uint32_t virtualFixupsOffset = globalFixupsOffset + static_cast<uint32_t>(globalFixupData.size());
    uint32_t exportsOffset = virtualFixupsOffset + static_cast<uint32_t>(virtualFixupData.size());

    // Calculate absolute positions
    uint32_t headerSize = 64;
    uint32_t numSections = 3;
    uint32_t sectionHeadersSize = numSections * 48;
    uint32_t classnamesAbsStart = headerSize + sectionHeadersSize;
    uint32_t typesAbsStart = classnamesAbsStart + classnamesDataSize;
    uint32_t dataAbsStart = typesAbsStart; // types section is empty

    // Build final file
    std::vector<uint8_t> file;
    auto wU8 = [&](uint8_t v) { file.push_back(v); };
    auto wU16 = [&](uint16_t v) { writeFixupU32(file, v); file.resize(file.size() - 2); }; // hacky
    auto wU32 = [&](uint32_t v) { writeFixupU32(file, v); };
    auto wBytes = [&](const void* data, size_t n) {
        auto* p = static_cast<const uint8_t*>(data);
        file.insert(file.end(), p, p + n);
    };

    // Fix wU16
    auto writeU16 = [&](uint16_t v) {
        file.push_back(v & 0xFF);
        file.push_back((v >> 8) & 0xFF);
    };

    // Header (64 bytes)
    wU32(BINARY_MAGIC_0);
    wU32(BINARY_MAGIC_1);
    wU32(0);                    // userTag
    wU32(options.fileVersion);
    wU8(options.pointerSize);
    wU8(1);                     // littleEndian
    wU8(0);                     // reusePaddingOptimization
    wU8(1);                     // emptyBaseClassOptimization
    wU32(numSections);
    // The contents object and its class name. hkBinaryPackfileReader reads
    // the object from section [0x18] at [0x1C] (0x00abe390) and its class
    // name from section [0x20] at [0x24] (0x00abe370).
    auto rlcName = m_RegisteredClasses.find("hkRootLevelContainer");
    wU32(2);                    // contentsSectionIndex (data)
    wU32(m_ContentsOffset);     // contentsSectionOffset
    wU32(0);                    // contentsClassNameSectionIndex (classnames)
    wU32(rlcName != m_RegisteredClasses.end() ? rlcName->second.nameOffset : 0);
    {
        // NUL-padded, with 0xFF in the last byte, as in every LU packfile
        char ver[16] = {};
        strncpy(ver, options.havokVersion.c_str(), 15);
        ver[15] = static_cast<char>(0xFF);
        wBytes(ver, 16);
    }
    // flags, maxPredicate, predicateArraySizePlusPadding: all-ones in LU's files
    wU32(0xFFFFFFFF);
    writeU16(0xFFFF);
    writeU16(0xFFFF);

    // Section headers
    auto writeSecHeader = [&](const char* tag, uint32_t absStart,
        uint32_t localFix, uint32_t globalFix, uint32_t virtualFix,
        uint32_t exports, uint32_t imports, uint32_t end) {
        // 19 name bytes and a 0xFF terminator byte, as in LU's files
        char tagBuf[20] = {};
        strncpy(tagBuf, tag, 19);
        tagBuf[19] = static_cast<char>(0xFF);
        wBytes(tagBuf, 20);
        wU32(absStart);
        wU32(localFix);
        wU32(globalFix);
        wU32(virtualFix);
        wU32(exports);
        wU32(imports);
        wU32(end);
    };

    writeSecHeader("__classnames__", classnamesAbsStart,
        classnamesDataSize, classnamesDataSize, classnamesDataSize,
        classnamesDataSize, classnamesDataSize, classnamesDataSize);

    writeSecHeader("__types__", typesAbsStart, 0, 0, 0, 0, 0, 0);

    writeSecHeader("__data__", dataAbsStart,
        localFixupsOffset, globalFixupsOffset, virtualFixupsOffset,
        exportsOffset, exportsOffset, exportsOffset);

    // Section data
    file.insert(file.end(), m_ClassnamesSection.begin(), m_ClassnamesSection.end());
    file.insert(file.end(), m_DataSection.begin(), m_DataSection.end());
    file.insert(file.end(), localFixupData.begin(), localFixupData.end());
    file.insert(file.end(), globalFixupData.begin(), globalFixupData.end());
    file.insert(file.end(), virtualFixupData.begin(), virtualFixupData.end());

    return file;
}

} // namespace Hkx
