#pragma once

#include "havok/types/hkx_types.h"
#include "havok/reader/hkx_binary_offsets.h"
#include <filesystem>
#include <vector>
#include <string>
#include <unordered_map>

namespace Hkx {

// Only Havok-7.1.0-r1 / file version 7 / 4-byte pointers can be written; Write
// fails with GetError() set for anything else.
struct WriteOptions {
    std::string havokVersion = "Havok-7.1.0-r1";
    uint32_t fileVersion = 7;
    uint8_t pointerSize = 4;
    // The writer knows rigid bodies and shapes only. A file read with anything else in it
    // is refused, unless this is set: then the rest is left out. To change a file and keep
    // all of it, use unified/ (hkx_parse, hkx_write).
    bool leaveOutTheRest = false;
};

class HkxWriter {
public:
    // In-memory packfile. Empty on failure, with details in GetError().
    std::vector<uint8_t> Encode(const ParseResult& result, const WriteOptions& options = {});

    // Write a ParseResult back to an HKX binary packfile
    bool Write(const std::filesystem::path& outputPath,
               const ParseResult& result,
               const WriteOptions& options = {});

    // Write from individual components
    bool Write(const std::filesystem::path& outputPath,
               const std::vector<RigidBodyInfo>& rigidBodies,
               const WriteOptions& options = {});

    const std::string& GetError() const { return m_Error; }

private:
    void Reset();

    // Serialization helpers — append to end of data section
    void WriteU8(uint8_t v);
    void WriteU16(uint16_t v);
    void WriteU32(uint32_t v);
    void WriteFloat(float v);
    void WriteVector4(const Vector4& v);
    void WriteQuaternion(const Quaternion& q);
    void WriteTransform(const Transform& t);
    void WriteBytes(const void* data, size_t size);
    void Pad(size_t alignment);
    void PadTo(size_t target);
    uint32_t Pos() const;

    // Random-access writers — write at a specific position in the data section.
    // The position must already be allocated (i.e. within m_DataSection.size()).
    void WriteU8At(uint32_t pos, uint8_t v);
    void WriteU16At(uint32_t pos, uint16_t v);
    void WriteU32At(uint32_t pos, uint32_t v);
    void WriteI8At(uint32_t pos, int8_t v);
    void WriteFloatAt(uint32_t pos, float v);
    void WriteVector4At(uint32_t pos, const Vector4& v);
    void WriteQuaternionAt(uint32_t pos, const Quaternion& q);
    void WriteTransformAt(uint32_t pos, const Transform& t);

    // Register a class for the classnames section
    uint32_t RegisterClass(const std::string& name);

    // Track fixups
    void AddLocalFixup(uint32_t srcOffset, uint32_t dstOffset);
    void AddGlobalFixup(uint32_t srcOffset, uint32_t dstSectionIndex, uint32_t dstOffset);
    void AddVirtualFixup(uint32_t dataOffset, const std::string& className);

    // Object serializers - return the data offset where the object was written
    uint32_t WriteShape(const ShapeInfo& shape);
    uint32_t WriteExtendedMesh(const ShapeInfo& shape);
    uint32_t WriteRigidBody(const RigidBodyInfo& rb);
    uint32_t WritePhysicsSystem(const PhysicsSystemInfo& sys);
    uint32_t WritePhysicsData(const PhysicsDataInfo& data);
    uint32_t WriteRootLevelContainer(const std::vector<NamedVariant>& variants,
                                     std::vector<uint32_t>& objectSlots);

    // Write an hkArray: pointer + size + capacityAndFlags
    // Returns the offset of the pointer field (for fixup registration)
    uint32_t WriteArray(uint32_t count);

    // Build the final file from all accumulated data
    std::vector<uint8_t> BuildFile(const WriteOptions& options);

    // Data section buffer
    std::vector<uint8_t> m_DataSection;

    // Classnames
    struct ClassInfo {
        uint32_t signature;
        uint32_t nameOffset; // offset within classnames section (of the string, after signature+tab)
    };
    std::vector<uint8_t> m_ClassnamesSection;
    std::unordered_map<std::string, ClassInfo> m_RegisteredClasses;

    // Fixup tracking
    struct LocalFixupEntry { uint32_t src, dst; };
    struct GlobalFixupEntry { uint32_t src, dstSection, dst; };
    struct VirtualFixupEntry { uint32_t dataOffset; std::string className; };
    std::vector<LocalFixupEntry> m_LocalFixups;
    std::vector<GlobalFixupEntry> m_GlobalFixups;
    std::vector<VirtualFixupEntry> m_VirtualFixups;

    // Map from ShapeInfo pointer to written data offset (for dedup)
    std::unordered_map<uint32_t, uint32_t> m_WrittenShapes;

    // File version (5 = Havok 5.x, 7 = Havok 7.x) — affects field offsets
    uint32_t m_FileVersion = 7;
    uint32_t m_ContentsOffset = 0; // data-section offset of the hkRootLevelContainer

    std::string m_Error;

    // Known Havok 7.1.0 class signatures (from LU client)
};

} // namespace Hkx
