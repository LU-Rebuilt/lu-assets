// HKX file parser — reads Havok binary packfile, tagged binary, and XML formats.
//
// Dispatches to the correct reader based on file magic bytes:
//   0x57E0E057 / 0x10C0C010 → binary packfile (Havok 4.5, 5.1, 6.5, 7.0 and 7.1
//                             in LU's files; each object is read with the
//                             layout of its class in the version that saved
//                             it, from havok/classes)
//   0xCAB00D1E / 0xD011FACE → tagged binary (Havok 2010+)
//   "<?xml" / "<hkpackfile"  → Havok XML format
//
// Usage:
//   Hkx::HkxFile hkx;
//   auto result = hkx.Parse("path/to/file.hkx");
//   if (result.success) {
//       // result.rigidBodies, result.shapes, result.scenes, etc.
//   }
//
// The input data is NOT copied — callers must keep the buffer alive for the
// duration of parsing. The returned ParseResult owns all extracted data.
//
// References:
//   - HKXDocs (github.com/SimonNitzsche/HKXDocs) — HKX format documentation
//   - Ghidra RE of legouniverse.exe — binary offsets and class identification
#pragma once

#include "havok/classes/hk_classes.h"
#include "havok/types/hkx_types.h"

#include <memory>
#include <string_view>
#include <filesystem>

namespace Hkx {

// Parse any HKX file (binary, tagged, or XML). Auto-detects format from magic bytes.
// Returns ParseResult with success=true on success, or error message on failure.
class HkxFile {
public:
    // Parse from a file on disk. Reads the entire file into memory.
    ParseResult Parse(const std::filesystem::path& filePath);

    // Parse from an in-memory buffer. The data must remain valid during parsing.
    ParseResult Parse(const uint8_t* data, size_t size);

private:
    // Implementation details in hkx_reader.cpp and hkx_binary_reader.cpp.
    // Not part of the public API — see source files for internals.
    struct Impl;
    friend struct Impl;

    bool ParseHeader();
    bool ParseTaggedFormat();
    bool ParseSections();
    bool ParseClassnames();
    bool ParseFixups();
    bool ExtractPhysicsObjects();

    ShapeInfo ReadShape(uint32_t offset, int depth = 0);
    RigidBodyInfo ReadRigidBody(uint32_t offset);
    PhysicsSystemInfo ReadPhysicsSystem(uint32_t offset);
    PhysicsDataInfo ReadPhysicsData(uint32_t offset);
    RootLevelContainerInfo ReadRootLevelContainer(uint32_t offset);
    SceneMesh ReadSceneMesh(uint32_t meshSectionOffset);
    SceneInfo ReadScene(uint32_t sceneOffset);
    SceneNode ReadSceneNode(uint32_t nodeOffset, SceneInfo& scene, int depth);
    void ReadShapeCommon(ShapeInfo& info, uint32_t offset);
    void ReadCompressedMeshShape(ShapeInfo& info, uint32_t offset);
    void ReadExtendedMeshShape(ShapeInfo& info, uint32_t offset);

    // --- Member access through the file version's class layouts ---
    // A member located in the data section: `at` is its data-section offset.
    struct FieldRef {
        uint32_t at = 0;
        const lu::assets::havok::HkMember* member = nullptr;
        explicit operator bool() const { return member != nullptr; }
    };
    // An array member's contents: `data` is the data-section offset of the
    // first element (0xFFFFFFFF if none), `stride` the element size.
    struct ArrayRef {
        uint32_t data = 0xFFFFFFFF;
        uint32_t count = 0;
        uint32_t stride = 0;
        const lu::assets::havok::HkClass* elementClass = nullptr;
    };
    const lu::assets::havok::HkClass* ClassAt(uint32_t objectOffset) const;
    // Member `path` of the object at `objectOffset` (class from its virtual fixup).
    FieldRef Field(uint32_t objectOffset, std::string_view path) const;
    // Member `path` of a `cls` instance at `base` (array elements, embedded structs).
    FieldRef FieldOf(const lu::assets::havok::HkClass* cls, uint32_t base, std::string_view path) const;
    bool Fits(const FieldRef& f) const;
    int64_t ReadInt(const FieldRef& f, int64_t fallback = 0) const;
    float ReadReal(const FieldRef& f, float fallback = 0.0f) const;
    Vector4 ReadVec(const FieldRef& f, uint32_t index = 0) const;
    Quaternion ReadQuatField(const FieldRef& f) const;
    Transform ReadTransformField(const FieldRef& f) const;
    uint32_t ReadPtr(const FieldRef& f) const;
    std::string ReadStr(const FieldRef& f) const;
    ArrayRef ReadArray(const FieldRef& f) const;
    std::vector<uint16_t> ReadU16Array(const FieldRef& f) const;
    std::vector<uint8_t> ReadU8Array(const FieldRef& f) const;

    uint32_t ReadU32(const uint8_t* ptr) const;
    uint16_t ReadU16(const uint8_t* ptr) const;
    int8_t ReadI8(const uint8_t* ptr) const;
    uint8_t ReadU8(const uint8_t* ptr) const;
    float ReadFloat(const uint8_t* ptr) const;
    Vector4 ReadVector4(const uint8_t* ptr) const;
    Quaternion ReadQuat(const uint8_t* ptr) const;
    Transform ReadTransform(const uint8_t* ptr) const;

    uint32_t ResolveLocalPointer(uint32_t srcOffset) const;
    uint32_t ResolveGlobalPointer(uint32_t srcOffset) const;
    uint32_t ResolvePointer(uint32_t srcOffset) const;
    std::string ResolveString(uint32_t ptrOffset) const;
    std::vector<std::pair<uint32_t, uint32_t>> GetFixupsInRange(uint32_t start, uint32_t end) const;
    ShapeType ClassifyShape(const std::string& className) const;

    // Binary packfile internal state
    const uint8_t* m_Data = nullptr;
    size_t m_Size = 0;
    bool m_LittleEndian = true;
    uint8_t m_PointerSize = 4;

    // Packfile header (64 bytes)
    struct PackfileHeader {
        uint32_t magic[2];
        uint32_t userTag;
        uint32_t fileVersion;
        uint8_t pointerSize;
        uint8_t littleEndian;
        uint8_t reusePaddingOptimization;
        uint8_t emptyBaseClassOptimization;
        uint32_t numSections;
        uint32_t contentsSectionIndex;
        uint32_t contentsSectionOffset;
        uint32_t contentsClassNameSectionIndex;
        uint32_t contentsClassNameSectionOffset;
        char contentsVersion[16];
        uint32_t flags;
        int16_t maxPredicate;
        int16_t predicateArraySizePlusPadding;
    };
    static_assert(sizeof(PackfileHeader) == 64);

    // Section header (48 bytes)
    struct SectionHeader {
        char sectionTag[20];
        uint32_t absoluteDataStart;
        uint32_t localFixupsOffset;
        uint32_t globalFixupsOffset;
        uint32_t virtualFixupsOffset;
        uint32_t exportsOffset;
        uint32_t importsOffset;
        uint32_t endOffset;
    };
    static_assert(sizeof(SectionHeader) == 48);

    struct VirtualFixup { uint32_t dataOffset, classSectionIndex, classnameOffset; };
    struct GlobalFixup { uint32_t srcOffset, dstSectionIndex, dstOffset; };
    struct LocalFixup { uint32_t srcOffset, dstOffset; };

    PackfileHeader m_Header{};
    std::vector<SectionHeader> m_Sections;
    std::unordered_map<uint32_t, std::string> m_ClassnamesByOffset;
    std::vector<VirtualFixup> m_VirtualFixups;
    std::vector<LocalFixup> m_LocalFixups;
    std::vector<GlobalFixup> m_GlobalFixups;
    std::vector<LocalFixup> m_SortedLocalFixups;
    std::vector<GlobalFixup> m_SortedGlobalFixups;

    int m_DataSectionIndex = -1;
    uint32_t m_DataSectionStart = 0;
    const uint8_t* m_DataSection = nullptr;
    size_t m_DataSectionSize = 0;
    uint32_t m_ClassnamesSectionStart = 0;
    const uint8_t* m_ClassnamesSection = nullptr;

    // Class layouts of the file's Havok version (set by ParseHeader).
    const lu::assets::havok::HkClassRegistry* m_Registry = nullptr;
    // Data-section offset -> class, for every object with a virtual fixup.
    std::unordered_map<uint32_t, const lu::assets::havok::HkClass*> m_ObjectClassDefs;
    std::unordered_map<uint32_t, std::string> m_ObjectClasses; // canonical names
    std::map<uint32_t, uint32_t> m_ObjectSizes;
    ParseResult m_Result;
};

} // namespace Hkx
