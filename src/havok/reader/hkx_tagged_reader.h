// Internal implementation detail of HkxFile — not part of the public API.
// This is included only by HkxFile.cpp to handle tagged binary format files.
// External code should use HkxFile::Parse() which dispatches to this automatically.
#pragma once

#include "havok/types/hkx_types.h"
#include <vector>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>

namespace lu::assets::havok { struct HkClassRegistry; }

namespace Hkx {

// Member types of the tagged binary format (hkDataObject::Type): a base type
// in the low four bits, plus the array and tuple flags.
enum TaggedBaseType : uint8_t {
    TB_Void = 0,
    TB_Byte = 1,
    TB_Int = 2,
    TB_Real = 3,
    TB_Vec4 = 4,
    TB_Vec8 = 5,
    TB_Vec12 = 6,
    TB_Vec16 = 7,
    TB_Object = 8,
    TB_Struct = 9,
    TB_CString = 10,
};

constexpr uint8_t TB_ArrayFlag = 16;
constexpr uint8_t TB_TupleFlag = 32;

struct TaggedMember {
    std::string name;
    uint8_t type = 0;        // base type | flags
    int tupleSize = 0;       // for TupleFlag
    std::string className;   // for Object/Struct types; empty when the file gives none
};

struct TaggedType {
    std::string name;
    int version = 0;         // the class's own version number
    int parentIndex = 0;     // 0 = no parent, else 1-based index in the type table
    std::vector<TaggedMember> members;

    // Members including inherited ones, parents' first: the order of the
    // member bitfield in every object of this type.
    std::vector<const TaggedMember*> allMembers;
};

// Generic value container for tagged object fields
struct TaggedValue;
using TaggedArray = std::vector<TaggedValue>;
struct TaggedObject;

// A member's value. Bytes and ints are int64_t, reals double, vectors a
// float list (an hkVector4 always has 4 floats: components the file leaves
// out are 0), objects and structs the id of a TaggedObject (0 = null).
// Arrays and tuples are a TaggedArray, except byte arrays and tuples, which
// are kept as raw bytes.
struct TaggedValue {
    std::variant<
        std::monostate,           // member not in the object
        int64_t,                  // byte / int
        double,                   // real
        std::string,              // cstring
        std::vector<float>,       // vec4/vec8/vec12/vec16
        std::vector<uint8_t>,     // byte array / byte tuple
        TaggedArray,              // array / tuple
        int                       // object reference (TaggedObject id, 0 = null)
    > data;
};

// An object of the stream, or one element of a struct array (which the
// format stores member by member, so its elements have no tag of their own).
// Members whose bit is clear in the stream are absent from `fields`; Havok
// leaves out exactly the members that are zero (no LU file has a present
// member whose value is 0), so an absent member reads as zero.
struct TaggedObject {
    int typeIndex = 0;
    std::string typeName;
    std::unordered_map<std::string, TaggedValue> fields;
    int id = 0; // 1-based index in Objects()
};

class HkxTaggedReader {
public:
    // Parse a tagged binary format HKX file and populate a ParseResult.
    // Returns false (with result.error set) if the stream is malformed or
    // uses an encoding the client cannot read.
    bool Parse(const uint8_t* data, size_t size, ParseResult& result);

    const std::vector<TaggedObject>& Objects() const { return m_Objects; }
    const std::vector<TaggedType>& Types() const { return m_Types; }
    const TaggedObject* ResolveObjectPublic(int refId) const { return ResolveObject(refId); }
    // Bytes of the file the object stream used (the root object ends there).
    size_t ConsumedBytes() const { return m_Pos; }

private:
    // Stream reading. Each sets m_Error and returns a zero value on failure.
    bool Fail(std::string message);
    int32_t ReadVarInt();
    std::string ReadString();
    float ReadFloat();
    uint8_t ReadByte();
    bool Need(size_t bytes);

    bool ReadClass();
    void FlattenType(int index, std::vector<const TaggedMember*>& out, int depth);

    // The client's Reader::readObject (0x006200b2 region, 0x0061fdb0 and
    // 0x0061f6b0 for values and array items).
    int ReadObject(int tag);
    TaggedValue ReadValue(const TaggedMember& member);
    TaggedValue ReadItems(uint8_t baseType, const std::string& className, int count);
    TaggedValue ReadStructItems(int typeIndex, int count);
    int TypeIndexOf(const std::string& className) const;

    // Convert parsed tagged objects into ParseResult
    void ConvertToParseResult(ParseResult& result);
    ShapeInfo ConvertShape(const TaggedObject& obj, int depth = 0);
    void ConvertExtendedMesh(ShapeInfo& shape, const TaggedObject& obj);
    RigidBodyInfo ConvertRigidBody(const TaggedObject& obj);
    PhysicsSystemInfo ConvertPhysicsSystem(const TaggedObject& obj);
    PhysicsDataInfo ConvertPhysicsData(const TaggedObject& obj);
    RootLevelContainerInfo ConvertRootLevelContainer(const TaggedObject& obj);
    SceneInfo ConvertScene(const TaggedObject& obj);
    SceneMesh ConvertMeshSection(const TaggedObject& meshSectionObj);
    SceneNode ConvertNode(const TaggedObject& nodeObj, SceneInfo& scene, int depth);

    const TaggedObject* ResolveObject(int refId) const;

    // Member access. `path` may walk into struct and object members with
    // dots ("motion.motionState.transform"). Absent members read as zero.
    const TaggedValue* Find(const TaggedObject& obj, std::string_view path) const;
    float GetReal(const TaggedObject& obj, std::string_view path) const;
    int64_t GetInt(const TaggedObject& obj, std::string_view path) const;
    std::string GetString(const TaggedObject& obj, std::string_view path) const;
    Vector4 GetVec4(const TaggedObject& obj, std::string_view path) const;
    std::vector<float> GetFloats(const TaggedObject& obj, std::string_view path) const;
    Transform GetTransform(const TaggedObject& obj, std::string_view path) const;
    const TaggedObject* GetObject(const TaggedObject& obj, std::string_view path) const;
    const TaggedArray* GetArray(const TaggedObject& obj, std::string_view path) const;
    std::vector<const TaggedObject*> GetObjects(const TaggedObject& obj, std::string_view path) const;
    std::vector<int64_t> GetInts(const TaggedObject& obj, std::string_view path) const;
    std::vector<uint8_t> GetBytes(const TaggedObject& obj, std::string_view path) const;
    // Name of an enum member's value, from the client's class table.
    std::string_view EnumName(const TaggedObject& obj, std::string_view member, int64_t value) const;

    // Reader state
    const uint8_t* m_Data = nullptr;
    size_t m_Size = 0;
    size_t m_Pos = 0;
    std::string m_Error;
    int m_Depth = 0;

    std::vector<std::string> m_StringPool;
    std::vector<TaggedType> m_Types;
    std::unordered_map<std::string, int> m_TypeByName; // name -> 1-based index

    // Object table (object with id=N is at m_Objects[N-1])
    std::vector<TaggedObject> m_Objects;
    // Objects saved with tag 4, in order: tag 5 back-references index this
    // list (0-based), not the object table. An object is added before its
    // members are read, so it comes before the objects nested in it.
    std::vector<int> m_RememberedObjects;

    // The client class table whose member lists match this file's types
    // exactly (Havok 7.1 for almost every LU file), or nullptr.
    const lu::assets::havok::HkClassRegistry* m_Registry = nullptr;
};

} // namespace Hkx
