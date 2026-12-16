// Havok tagged binary format reader (magic 0xCAB00D1E 0xD011FACE).
//
// Reads the stream exactly as the 1.10.64 client's hkBinaryTagfileReader
// does (an anonymous-namespace Reader class in legouniverse.exe):
//   readObjectTree 0x00620681 region: tag loop. 1 = file info (version must
//                  be 0), 2 = class definition, 3/4/6 = the root object,
//                  after which the client stops reading; -1 = end.
//   readClass 0x00620370: name, version, parent index (1-based, 0 = none),
//                  member count, then per member name, type, tuple size
//                  (only with the tuple flag 0x20) and class name (only for
//                  object 8 / struct 9 members).
//   readObject 0x006200b2 region: tag 5 = back-reference (index into the
//                  tag-4 objects, 0-based), 6 = null, 3 = object, 4 = object
//                  that later back-references may name. Then the class
//                  index, a bitfield with one bit per member (parents'
//                  members first), and the value of every member whose bit
//                  is set. A tag-4 object is remembered before its members
//                  are read.
//   readBinaryValue 0x0061fdb0: byte = 1 raw byte; int = varint; real =
//                  4-byte float; vec4/vec12/vec16 = 4/12/16 floats; object
//                  and struct = a nested readObject (so a struct member has a
//                  tag and a class index too); cstring = pool string.
//                  Array flag: varint count, then the items. An array of
//                  structs whose member has no class name is preceded by the
//                  class index. Tuple flag: tupleSize items, no count.
//   _readArrayItems 0x0061f6b0: bytes and reals raw; ints, strings and
//                  objects one by one; vec4 items start with a varint
//                  component count (3 when every w is 0, else 4), then that
//                  many floats per item; vec12/vec16 have fixed sizes.
//                  Structs are stored member by member: one bitfield for the
//                  whole array, then for each set member the items of all
//                  elements together, read with the same rules (a tuple
//                  member per element).
// Neither switch has a case for vec8 (5), and _readArrayItems has none for
// an array member inside an array of structs; no LU file uses either, and
// this reader rejects them rather than guess.
//
// Read this way, every one of LU's 1,112 tagged files ends exactly where its
// root object does. (An earlier reader here read vec4 tuples as 4 floats
// without the component count and left bytes over in most files.)

#include "havok/reader/hkx_tagged_reader.h"
#include "havok/classes/hk_classes.h"

#include <cstring>
#include <algorithm>

namespace Hkx {

namespace {
// Bounds that no LU file comes near, so a corrupt count fails cleanly
// instead of allocating gigabytes.
constexpr int kMaxCount = 1 << 24;
constexpr int kMaxDepth = 512;
} // namespace

bool HkxTaggedReader::Fail(std::string message) {
    if (m_Error.empty()) m_Error = std::move(message) + " (at byte " + std::to_string(m_Pos) + ")";
    return false;
}

bool HkxTaggedReader::Need(size_t bytes) {
    if (!m_Error.empty()) return false;
    if (bytes > m_Size - m_Pos) return Fail("unexpected end of file");
    return true;
}

uint8_t HkxTaggedReader::ReadByte() {
    if (!Need(1)) return 0;
    return m_Data[m_Pos++];
}

float HkxTaggedReader::ReadFloat() {
    if (!Need(4)) return 0;
    float val;
    std::memcpy(&val, m_Data + m_Pos, 4);
    m_Pos += 4;
    return val;
}

// hkBinaryTagfileReader::readVarInt: bit 0 of the first byte is the sign,
// bits 1-6 the low value bits, bit 7 continues into 7 more bits per byte.
int32_t HkxTaggedReader::ReadVarInt() {
    uint8_t byte = ReadByte();
    bool negative = byte & 1;
    uint64_t value = (byte & 0x7E) >> 1;
    int shift = 6;
    while ((byte & 0x80) && m_Error.empty()) {
        byte = ReadByte();
        if (shift < 64) value |= static_cast<uint64_t>(byte & 0x7F) << shift;
        shift += 7;
    }
    if (value > 0x7FFFFFFF) {
        Fail("varint out of range");
        return 0;
    }
    return negative ? -static_cast<int32_t>(value) : static_cast<int32_t>(value);
}

// Strings: a positive length is a new string, added to the pool; zero or a
// negative value is an index into the pool, which starts with two empty
// strings.
std::string HkxTaggedReader::ReadString() {
    int32_t length = ReadVarInt();
    if (length > 0) {
        if (!Need(static_cast<size_t>(length))) return "";
        std::string s(reinterpret_cast<const char*>(m_Data + m_Pos), length);
        m_Pos += length;
        m_StringPool.push_back(s);
        return s;
    }
    size_t idx = static_cast<size_t>(-static_cast<int64_t>(length));
    if (idx >= m_StringPool.size()) {
        Fail("string index " + std::to_string(idx) + " not in the pool");
        return "";
    }
    return m_StringPool[idx];
}

void HkxTaggedReader::FlattenType(int index, std::vector<const TaggedMember*>& out, int depth) {
    if (index <= 0 || index > static_cast<int>(m_Types.size()) || depth > kMaxDepth) return;
    const auto& type = m_Types[index - 1];
    FlattenType(type.parentIndex, out, depth + 1);
    for (const auto& m : type.members) out.push_back(&m);
}

bool HkxTaggedReader::ReadClass() {
    TaggedType type;
    type.name = ReadString();
    type.version = ReadVarInt();
    type.parentIndex = ReadVarInt();
    if (type.parentIndex < 0 || type.parentIndex > static_cast<int>(m_Types.size()))
        return Fail("class " + type.name + " has parent index " + std::to_string(type.parentIndex) +
                    " outside the classes defined so far");
    int32_t memberCount = ReadVarInt();
    if (memberCount < 0 || memberCount > 4096)
        return Fail("class " + type.name + " has " + std::to_string(memberCount) + " members");
    type.members.resize(memberCount);
    for (auto& m : type.members) {
        m.name = ReadString();
        m.type = static_cast<uint8_t>(ReadVarInt());
        if (m.type & TB_TupleFlag) m.tupleSize = ReadVarInt();
        uint8_t baseType = m.type & 0x0F;
        if (baseType == TB_Object || baseType == TB_Struct) m.className = ReadString();
    }
    if (!m_Error.empty()) return false;
    m_Types.push_back(std::move(type));
    // allMembers point into m_Types' member vectors, which may move when the
    // type table grows: recompute every list.
    for (size_t i = 0; i < m_Types.size(); i++) {
        m_Types[i].allMembers.clear();
        FlattenType(static_cast<int>(i + 1), m_Types[i].allMembers, 0);
    }
    m_TypeByName[m_Types.back().name] = static_cast<int>(m_Types.size());
    return true;
}

int HkxTaggedReader::TypeIndexOf(const std::string& className) const {
    auto it = m_TypeByName.find(className);
    return it == m_TypeByName.end() ? 0 : it->second;
}

// Reads one object (tag first, unless the caller already did); returns its
// id, or 0 for null.
int HkxTaggedReader::ReadObject(int tag) {
    if (!m_Error.empty()) return 0;
    if (tag < 0) tag = ReadVarInt();
    if (tag == 5) {
        int32_t idx = ReadVarInt();
        if (idx < 0 || idx >= static_cast<int>(m_RememberedObjects.size())) {
            Fail("back-reference " + std::to_string(idx) + " to an object not yet read");
            return 0;
        }
        return m_RememberedObjects[idx];
    }
    if (tag == 6) return 0;
    if (tag != 3 && tag != 4) {
        // The client logs "corrupt file" here.
        Fail("object tag " + std::to_string(tag) + " (expected 3, 4, 5 or 6)");
        return 0;
    }
    int32_t typeIdx = ReadVarInt();
    if (typeIdx <= 0 || typeIdx > static_cast<int>(m_Types.size())) {
        Fail("object of undefined class " + std::to_string(typeIdx));
        return 0;
    }
    if (++m_Depth > kMaxDepth) {
        Fail("objects nested too deeply");
        return 0;
    }

    int objId = static_cast<int>(m_Objects.size()) + 1;
    {
        TaggedObject obj;
        obj.id = objId;
        obj.typeIndex = typeIdx;
        obj.typeName = m_Types[typeIdx - 1].name;
        m_Objects.push_back(std::move(obj));
    }
    if (tag == 4) m_RememberedObjects.push_back(objId);

    const auto& members = m_Types[typeIdx - 1].allMembers;
    std::vector<uint8_t> bits(members.size());
    for (size_t i = 0; i < (members.size() + 7) / 8; i++) {
        uint8_t b = ReadByte();
        for (size_t j = 0; j < 8 && i * 8 + j < members.size(); j++) bits[i * 8 + j] = (b >> j) & 1;
    }
    std::unordered_map<std::string, TaggedValue> fields;
    for (size_t i = 0; i < members.size() && m_Error.empty(); i++) {
        if (bits[i]) fields[members[i]->name] = ReadValue(*members[i]);
    }
    m_Objects[objId - 1].fields = std::move(fields);
    --m_Depth;
    return objId;
}

TaggedValue HkxTaggedReader::ReadValue(const TaggedMember& member) {
    uint8_t baseType = member.type & 0x0F;
    if (member.type & TB_TupleFlag) {
        if (member.tupleSize < 0 || member.tupleSize > kMaxCount) {
            Fail("tuple member " + member.name + " of size " + std::to_string(member.tupleSize));
            return {};
        }
        return ReadItems(baseType, member.className, member.tupleSize);
    }
    if (member.type & TB_ArrayFlag) {
        int32_t count = ReadVarInt();
        if (count < 0 || count > kMaxCount) {
            Fail("array member " + member.name + " of " + std::to_string(count) + " items");
            return {};
        }
        std::string className = member.className;
        if (baseType == TB_Struct && className.empty()) {
            // The member names no class: the array says which.
            int32_t typeIdx = ReadVarInt();
            if (typeIdx <= 0 || typeIdx > static_cast<int>(m_Types.size())) {
                Fail("struct array " + member.name + " of undefined class " + std::to_string(typeIdx));
                return {};
            }
            className = m_Types[typeIdx - 1].name;
        }
        return ReadItems(baseType, className, count);
    }

    TaggedValue val;
    switch (baseType) {
    case TB_Byte: val.data = static_cast<int64_t>(ReadByte()); break;
    case TB_Int: val.data = static_cast<int64_t>(ReadVarInt()); break;
    case TB_Real: val.data = static_cast<double>(ReadFloat()); break;
    case TB_Vec4: case TB_Vec12: case TB_Vec16: {
        std::vector<float> f(baseType * 4 - 12);
        for (auto& x : f) x = ReadFloat();
        val.data = std::move(f);
        break;
    }
    case TB_Object: case TB_Struct: val.data = ReadObject(-1); break;
    case TB_CString: val.data = ReadString(); break;
    case TB_Void: break; // the client reads nothing
    default:
        Fail("member " + member.name + " of type " + std::to_string(member.type) +
             ", which the client cannot read");
        break;
    }
    return val;
}

TaggedValue HkxTaggedReader::ReadItems(uint8_t baseType, const std::string& className, int count) {
    TaggedValue result;
    TaggedArray arr;
    switch (baseType) {
    case TB_Byte: {
        if (!Need(static_cast<size_t>(count))) return result;
        result.data = std::vector<uint8_t>(m_Data + m_Pos, m_Data + m_Pos + count);
        m_Pos += count;
        return result;
    }
    case TB_Int:
        for (int i = 0; i < count && m_Error.empty(); i++) arr.push_back({static_cast<int64_t>(ReadVarInt())});
        break;
    case TB_Real:
        if (!Need(static_cast<size_t>(count) * 4)) return result;
        for (int i = 0; i < count; i++) arr.push_back({static_cast<double>(ReadFloat())});
        break;
    case TB_Vec4: {
        int32_t comps = ReadVarInt();
        if (comps < 0 || comps > 4) {
            Fail("vector array with " + std::to_string(comps) + " components");
            return result;
        }
        if (!Need(static_cast<size_t>(count) * comps * 4)) return result;
        for (int i = 0; i < count; i++) {
            std::vector<float> f(4, 0.0f);
            for (int c = 0; c < comps; c++) f[c] = ReadFloat();
            arr.push_back({std::move(f)});
        }
        break;
    }
    case TB_Vec12: case TB_Vec16: {
        size_t n = static_cast<size_t>(baseType * 4 - 12);
        if (!Need(static_cast<size_t>(count) * n * 4)) return result;
        for (int i = 0; i < count; i++) {
            std::vector<float> f(n);
            for (auto& x : f) x = ReadFloat();
            arr.push_back({std::move(f)});
        }
        break;
    }
    case TB_Object:
        for (int i = 0; i < count && m_Error.empty(); i++) arr.push_back({ReadObject(-1)});
        break;
    case TB_Struct: {
        int typeIdx = TypeIndexOf(className);
        if (!typeIdx) {
            Fail("struct array of undefined class '" + className + "'");
            return result;
        }
        return ReadStructItems(typeIdx, count);
    }
    case TB_CString:
        for (int i = 0; i < count && m_Error.empty(); i++) arr.push_back({ReadString()});
        break;
    case TB_Void:
        break;
    default:
        Fail("array of type " + std::to_string(baseType) + ", which the client cannot read");
        return result;
    }
    result.data = std::move(arr);
    return result;
}

// An array of structs, stored member by member. Each element becomes a
// TaggedObject; the array holds their ids.
TaggedValue HkxTaggedReader::ReadStructItems(int typeIdx, int count) {
    TaggedValue result;
    const auto& members = m_Types[typeIdx - 1].allMembers;
    std::vector<uint8_t> bits(members.size());
    for (size_t i = 0; i < (members.size() + 7) / 8; i++) {
        uint8_t b = ReadByte();
        for (size_t j = 0; j < 8 && i * 8 + j < members.size(); j++) bits[i * 8 + j] = (b >> j) & 1;
    }
    if (!m_Error.empty()) return result;

    int firstId = static_cast<int>(m_Objects.size()) + 1;
    for (int e = 0; e < count; e++) {
        TaggedObject obj;
        obj.id = firstId + e;
        obj.typeIndex = typeIdx;
        obj.typeName = m_Types[typeIdx - 1].name;
        m_Objects.push_back(std::move(obj));
    }

    for (size_t f = 0; f < members.size() && m_Error.empty(); f++) {
        if (!bits[f]) continue;
        const TaggedMember& m = *members[f];
        uint8_t base = m.type & 0x0F;
        if (m.type & TB_TupleFlag) {
            for (int e = 0; e < count && m_Error.empty(); e++) {
                TaggedValue v = ReadItems(base, m.className, m.tupleSize);
                m_Objects[firstId + e - 1].fields[m.name] = std::move(v);
            }
            continue;
        }
        if (m.type & TB_ArrayFlag) {
            Fail("array member " + m.name + " inside an array of structs, which the client cannot read");
            break;
        }
        // One column: `count` items of the member's type.
        TaggedValue column = ReadItems(base, m.className, count);
        if (!m_Error.empty()) break;
        for (int e = 0; e < count; e++) {
            TaggedValue v;
            if (auto* bytes = std::get_if<std::vector<uint8_t>>(&column.data)) {
                v.data = static_cast<int64_t>((*bytes)[e]);
            } else if (auto* items = std::get_if<TaggedArray>(&column.data)) {
                if (e < static_cast<int>(items->size())) v = std::move((*items)[e]);
            }
            m_Objects[firstId + e - 1].fields[m.name] = std::move(v);
        }
    }

    TaggedArray arr;
    for (int e = 0; e < count; e++) arr.push_back({firstId + e});
    result.data = std::move(arr);
    return result;
}

bool HkxTaggedReader::Parse(const uint8_t* data, size_t size, ParseResult& result) {
    m_Data = data;
    m_Size = size;
    m_Pos = 0;
    m_Error.clear();
    m_Depth = 0;
    m_StringPool.assign(2, "");
    m_Types.clear();
    m_TypeByName.clear();
    m_Objects.clear();
    m_RememberedObjects.clear();
    m_Registry = nullptr;

    uint32_t magic0 = 0, magic1 = 0;
    if (size >= 8) {
        std::memcpy(&magic0, data, 4);
        std::memcpy(&magic1, data + 4, 4);
    }
    if (magic0 != TAGGED_MAGIC_0 || magic1 != TAGGED_MAGIC_1) {
        result.error = "Not a Havok tagged binary file (magic number mismatch)";
        return false;
    }
    m_Pos = 8;

    bool haveRoot = false;
    while (m_Error.empty() && !haveRoot) {
        if (m_Pos >= m_Size) {
            Fail("file ends before its root object");
            break;
        }
        int32_t tag = ReadVarInt();
        switch (tag) {
        case 1: {
            int32_t version = ReadVarInt();
            if (version != 0) Fail("unrecognised tagfile version " + std::to_string(version));
            break;
        }
        case 2:
            ReadClass();
            break;
        case 3: case 4: case 6:
            ReadObject(tag);
            haveRoot = true;
            break;
        case -1:
            Fail("file ends before its root object");
            break;
        default:
            Fail("unexpected tag " + std::to_string(tag) + " before the root object");
            break;
        }
    }
    if (!m_Error.empty()) {
        result.error = "Tagged HKX: " + m_Error;
        return false;
    }

    // The type table names the Havok version that saved the file: its
    // member lists equal one client class table's.
    for (const auto& reg : lu::assets::havok::AllHkClassRegistries()) {
        bool all = true, any = false;
        for (const auto& t : m_Types) {
            const auto* cls = reg.Find(t.name);
            if (!cls || std::string_view(cls->name) != t.name) continue;
            any = true;
            const auto* parent = reg.Parent(*cls);
            std::string_view parentName = parent ? parent->name : "";
            std::string_view fileParent = t.parentIndex ? std::string_view(m_Types[t.parentIndex - 1].name) : "";
            bool same = parentName == fileParent && cls->num_members == t.members.size();
            for (size_t i = 0; same && i < t.members.size(); i++)
                same = t.members[i].name == cls->members[i].name;
            if (!same) { all = false; break; }
        }
        if (all && any) m_Registry = &reg;
    }

    ConvertToParseResult(result);
    return true;
}

} // namespace Hkx
