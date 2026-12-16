#include "havok/classes/hk_classes.h"

#include <algorithm>
#include <iterator>
#include <string>

#include <zlib.h>

namespace lu::assets::havok {

const char* HkTypeName(HkType type) {
    static constexpr const char* kNames[] = {
        "void", "bool", "char", "int8", "uint8", "int16", "uint16", "int32", "uint32",
        "int64", "uint64", "real", "vector4", "quaternion", "matrix3", "rotation",
        "qstransform", "matrix4", "transform", "zero", "pointer", "functionpointer",
        "array", "inplacearray", "enum", "struct", "simplearray", "homogeneousarray",
        "variant", "cstring", "ulong", "flags", "half", "stringptr",
    };
    auto i = static_cast<size_t>(type);
    return i < std::size(kNames) ? kNames[i] : "?";
}

uint32_t HkTypeSize(HkType type) {
    switch (type) {
    case HkType::Bool: case HkType::Char: case HkType::Int8: case HkType::UInt8: return 1;
    case HkType::Int16: case HkType::UInt16: case HkType::Half: return 2;
    case HkType::Int32: case HkType::UInt32: case HkType::Real: return 4;
    case HkType::Int64: case HkType::UInt64: return 8;
    case HkType::Vector4: case HkType::Quaternion: return 16;
    case HkType::Matrix3: case HkType::Rotation: case HkType::QsTransform: return 48;
    case HkType::Matrix4: case HkType::Transform: return 64;
    case HkType::Pointer: case HkType::FunctionPointer: case HkType::CString:
    case HkType::ULong: case HkType::StringPtr: return 4;
    default: return 0;
    }
}

uint32_t HkClassRegistry::ElementSize(const HkMember& member) const {
    switch (member.type) {
    case HkType::Array: case HkType::SimpleArray: case HkType::InplaceArray:
        break;
    default:
        return 0;
    }
    if (member.subtype == HkType::Struct) {
        const HkClass* c = MemberClass(member);
        return c ? c->size : 0;
    }
    return HkTypeSize(member.subtype);
}

const char* HkEnum::NameOf(int32_t value) const {
    for (const auto& item : Items()) {
        if (item.value == value) return item.name;
    }
    return nullptr;
}

const HkClass* HkClassRegistry::Find(std::string_view name) const {
    for (const auto& c : Classes()) {
        if (name == c.name) return &c;
    }
    for (const auto& c : Classes()) {
        if (name == c.canonical_name) return &c;
    }
    return nullptr;
}

const HkClass* HkClassRegistry::Parent(const HkClass& cls) const {
    return cls.parent >= 0 ? &classes[cls.parent] : nullptr;
}

const HkClass* HkClassRegistry::MemberClass(const HkMember& member) const {
    return member.class_index >= 0 ? &classes[member.class_index] : nullptr;
}

bool HkClassRegistry::IsA(const HkClass& cls, std::string_view base) const {
    for (const HkClass* c = &cls; c; c = Parent(*c)) {
        if (base == c->name || base == c->canonical_name) return true;
    }
    return false;
}

HkMemberRef HkClassRegistry::FindMember(const HkClass& cls, std::string_view path) const {
    HkMemberRef ref;
    const HkClass* scope = &cls;
    uint32_t base = 0;
    while (scope) {
        auto dot = path.find('.');
        std::string_view head = path.substr(0, dot);
        ref = {};
        for (const HkClass* c = scope; c && !ref; c = Parent(*c)) {
            for (const auto& m : c->DeclaredMembers()) {
                if (head == m.name) {
                    ref = {&m, c, base + m.offset};
                    break;
                }
            }
        }
        if (!ref || dot == std::string_view::npos) return ref;
        if (ref.member->type != HkType::Struct) return {};
        scope = MemberClass(*ref.member);
        base = ref.offset;
        path.remove_prefix(dot + 1);
    }
    return {};
}

HkMemberRef HkClassRegistry::FindMember(std::string_view cls, std::string_view path) const {
    const HkClass* c = Find(cls);
    return c ? FindMember(*c, path) : HkMemberRef{};
}

namespace {

void Put32(std::string& b, int32_t v) { b.append(reinterpret_cast<const char*>(&v), 4); }
void Put16(std::string& b, uint16_t v) { b.append(reinterpret_cast<const char*>(&v), 2); }

// hkClassEnum signature bytes (0x01217330).
void EnumSig(std::string& b, const HkEnum& e) {
    b += e.name;
    for (const auto& item : e.Items()) {
        b += item.name;
        Put32(b, item.value);
    }
    Put32(b, static_cast<int32_t>(e.num_items));
}

} // namespace

// hkClass::writeSignature (0x00ad52f0) for one class of a chain.
static void ClassSig(const HkClassRegistry& reg, std::string& b, const HkClass& c) {
    Put32(b, static_cast<int32_t>(c.num_interfaces));
    for (const auto& e : c.DeclaredEnums()) EnumSig(b, e);
    Put32(b, static_cast<int32_t>(c.num_enums));
    for (const auto& m : c.DeclaredMembers()) {
        auto type = static_cast<uint16_t>(m.type);
        auto sub = static_cast<uint16_t>(m.subtype);
        uint16_t flags = m.flags;
        uint16_t extra = 0;
        if (m.type == HkType::Enum || m.type == HkType::Flags) {
            // The storage size is folded into the flags (ENUM_8/16/32); Havok
            // 4.5 tables already keep it there and leave the subtype 0.
            if (sub) flags ^= static_cast<uint16_t>(HkTypeSize(m.subtype) * 8);
            sub = 0;
        }
        if (flags & kHkMemberSerializeIgnored) {
            flags ^= kHkMemberSerializeIgnored;
            extra = sub;
            sub = type;
            type = static_cast<uint16_t>(HkType::Zero);
        }
        if (m.class_name && m.type != HkType::Pointer && m.subtype != HkType::Pointer) {
            for (const HkClass* p = reg.MemberClass(m); p; p = reg.Parent(*p)) ClassSig(reg, b, *p);
        }
        if (m.enum_def) EnumSig(b, *m.enum_def);
        b += m.name;
        Put16(b, type);
        Put16(b, sub);
        if (extra) Put16(b, extra);
        Put16(b, m.c_array_size);
        Put16(b, flags);
    }
    Put32(b, static_cast<int32_t>(c.num_members));
}

uint32_t HkClassRegistry::ComputeSignature(const HkClass& cls) const {
    std::string b;
    for (const HkClass* c = &cls; c; c = Parent(*c)) ClassSig(*this, b, *c);
    return static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(b.data()), static_cast<uInt>(b.size())));
}

static void CollectSlots(const HkClassRegistry& reg, const HkClass& cls, uint32_t base, std::vector<uint32_t>& out) {
    for (const HkClass* c = &cls; c; c = reg.Parent(*c)) {
        for (const auto& m : c->DeclaredMembers()) {
            uint32_t at = base + m.offset;
            uint32_t n = m.c_array_size ? m.c_array_size : 1;
            switch (m.type) {
            case HkType::Pointer: case HkType::FunctionPointer: case HkType::CString: case HkType::StringPtr:
                for (uint32_t i = 0; i < n; i++) out.push_back(at + i * 4);
                break;
            case HkType::Array: case HkType::SimpleArray:
                out.push_back(at);
                break;
            case HkType::HomogeneousArray: case HkType::Variant:
                out.push_back(at);
                out.push_back(at + 4);
                break;
            case HkType::Struct:
                if (const HkClass* sc = reg.MemberClass(m)) {
                    for (uint32_t i = 0; i < n; i++) CollectSlots(reg, *sc, at + i * sc->size, out);
                }
                break;
            default:
                break;
            }
        }
    }
}

std::vector<uint32_t> HkClassRegistry::PointerSlots(const HkClass& cls) const {
    std::vector<uint32_t> out;
    CollectSlots(*this, cls, 0, out);
    std::sort(out.begin(), out.end());
    return out;
}

const HkClassRegistry* FindHkClassRegistry(std::string_view contents_version) {
    for (const auto& r : AllHkClassRegistries()) {
        if (contents_version == r.contents_version) return &r;
    }
    return nullptr;
}

} // namespace lu::assets::havok
