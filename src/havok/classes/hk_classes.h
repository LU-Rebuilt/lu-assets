// Havok class definitions for every Havok version LU's .hkx files use.
//
// LU ships packfiles saved by Havok 4.5.0-r1, 5.1.0-r1, 6.5.0-r1, 7.0.0-r1 and
// 7.1.0-r1. An object's bytes in a packfile follow the layout of its class in
// the version that saved it, and that layout changes between versions (members
// are added, removed and moved; 4.5 has no "hkp" prefix on physics classes).
// The 1.10.64 client links Havok 7.1 and keeps an hkCompat class registry for
// each older version, from which it computes the older layouts at load time.
//
// This module carries those registries (only the classes LU uses), with the
// member offsets and class signatures computed the way the client computes
// them. The table is generated: see gen_hk_classes.py and README.md.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace lu::assets::havok {

// hkClassMember::Type.
enum class HkType : uint8_t {
    Void, Bool, Char, Int8, UInt8, Int16, UInt16, Int32, UInt32, Int64, UInt64, Real,
    Vector4, Quaternion, Matrix3, Rotation, QsTransform, Matrix4, Transform,
    Zero, Pointer, FunctionPointer, Array, InplaceArray, Enum, Struct, SimpleArray,
    HomogeneousArray, Variant, CString, ULong, Flags, Half, StringPtr,
};

const char* HkTypeName(HkType type);

// hkClassMember::Flags bits that matter to readers.
inline constexpr uint16_t kHkMemberAlign8 = 0x80;
inline constexpr uint16_t kHkMemberAlign16 = 0x100;
inline constexpr uint16_t kHkMemberNotOwned = 0x200;
inline constexpr uint16_t kHkMemberSerializeIgnored = 0x400;

struct HkEnumItem {
    int32_t value;
    const char* name;
};

struct HkEnum {
    const char* name;
    const HkEnumItem* items;
    uint32_t num_items;

    std::span<const HkEnumItem> Items() const { return {items, num_items}; }
    // Name of a value, or nullptr if the enum has no item with that value.
    const char* NameOf(int32_t value) const;
};

struct HkMember {
    const char* name;
    HkType type;
    HkType subtype;          // element type of arrays/pointers, storage of enums
    uint16_t c_array_size;   // 0 for a scalar
    uint16_t flags;
    uint16_t offset;         // from the start of the object (not of the declaring class)
    uint16_t size;           // bytes the member occupies in the object
    uint16_t alignment;
    int16_t class_index;     // index of `class_name` in the same registry, or -1
    const char* class_name;  // struct / pointer / array element class, or nullptr
    const HkEnum* enum_def;  // enum / flags definition, or nullptr

    // The member is in the object but its contents are never saved (zeroed).
    bool IsSerializeIgnored() const { return (flags & kHkMemberSerializeIgnored) != 0; }
};

struct HkClass {
    const char* name;           // name as saved in this version's files
    const char* canonical_name; // 4.5 physics classes mapped to their hkp* names
    int16_t parent;             // index in the registry, or -1
    uint16_t size;              // object size, padded to `alignment`
    uint16_t alignment;
    uint32_t signature;         // hkClass::getSignature, as __classnames__ stores it
    bool seen_in_lu_files;      // signature also confirmed against LU's own files
    uint32_t num_interfaces;
    uint32_t flags;
    int32_t described_version;
    const HkMember* members;    // declared members only; parents' come first in memory
    uint32_t num_members;
    const HkEnum* enums;
    uint32_t num_enums;

    std::span<const HkMember> DeclaredMembers() const { return {members, num_members}; }
    std::span<const HkEnum> DeclaredEnums() const { return {enums, num_enums}; }
};

// A member found by name, with its absolute offset inside the object it was
// looked up from (this adds the offsets of any structs walked through).
struct HkMemberRef {
    const HkMember* member = nullptr;
    const HkClass* owner = nullptr; // class that declares the member
    uint32_t offset = 0;

    explicit operator bool() const { return member != nullptr; }
};

struct HkClassRegistry {
    const char* contents_version; // e.g. "Havok-7.1.0-r1"
    const HkClass* classes;
    uint32_t num_classes;

    std::span<const HkClass> Classes() const { return {classes, num_classes}; }
    // Looks a class up by its saved name, then by its canonical name.
    const HkClass* Find(std::string_view name) const;
    const HkClass* Parent(const HkClass& cls) const;
    const HkClass* MemberClass(const HkMember& member) const;
    // True if `cls` is `base` or derives from it (saved or canonical names).
    bool IsA(const HkClass& cls, std::string_view base) const;
    // Finds a member of `cls` or of one of its parents. `path` may walk into
    // embedded structs with dots, e.g. "motion.motionState.transform".
    HkMemberRef FindMember(const HkClass& cls, std::string_view path) const;
    HkMemberRef FindMember(std::string_view cls, std::string_view path) const;
    // Bytes per element of an array member (Array, SimpleArray, InplaceArray):
    // 4 for pointers, the class size for structs, the type size for the rest.
    // 0 when the element type does not say (HomogeneousArray, Void).
    uint32_t ElementSize(const HkMember& member) const;
    // hkClass::getSignature (0x00ad54f0) over this table's definition of `cls`:
    // equals cls.signature when the table is consistent.
    uint32_t ComputeSignature(const HkClass& cls) const;
    // Offsets of every pointer a packfile may fix up inside a `cls` object:
    // pointers, strings, array data pointers, homogeneous-array and variant
    // class/data pairs, including those in embedded structs. Ascending.
    std::vector<uint32_t> PointerSlots(const HkClass& cls) const;
};

// Size of a fixed-size member type on Win32 (s_typeProperties, 0x017f0470), or
// of a pointer-sized one; 0 for the variable/compound types.
uint32_t HkTypeSize(HkType type);

std::span<const HkClassRegistry> AllHkClassRegistries();

// The registry for a packfile's contents version string, or nullptr if LU's
// client has none for it.
const HkClassRegistry* FindHkClassRegistry(std::string_view contents_version);

} // namespace lu::assets::havok
