#!/usr/bin/env python3
"""Generate hk_class_table.cpp from hk_classes.tsv.

hk_classes.tsv holds, for every Havok version LEGO Universe's .hkx files use,
the hkClass reflection data the 1.10.64 client carries for it: the native 7.1
classes and the hkCompat registries for 4.5, 5.1, 6.5 and 7.0. Only the
classes LU files use are kept, plus their parents, the structs they embed, and
the shape/physics/scene classes the semantic reader handles (see README.md).

The client stores no member offsets for its compat classes: it computes them
at load time. This script does the same computation and also computes each
class signature, then checks every signature against the ones LU files carry
in their __classnames__ sections (the S lines), and the computed 7.1 offsets
and sizes against the compiled ones the client's native 7.1 tables carry. It
refuses to write output if any of them differ.

Usage: gen_hk_classes.py [hk_classes.tsv] [hk_class_table.cpp] [--py hk_layouts.py]

With --py it also writes the same tables as a Python module, for Python tools
(blender-lu-physics keeps a copy as hkx/hk_layouts.py).

Client functions ported here (legouniverse.exe 1.10.64):
  hkStructureLayout::computeMemberOffsetsInplace   0x00a58140
      member alignment                              0x00a57e80
      member size                                   0x00a57f90
      basic type sizes/alignments (s_typeProperties) 0x017f0470
  hkClass::getSignature                            0x00ad54f0
  hkClass::writeSignature                          0x00ad52f0
  hkClassEnum::writeSignature                      0x01217330
"""
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
_args = sys.argv[1:]
PY_OUT = None
if "--py" in _args:
    _i = _args.index("--py")
    PY_OUT = Path(_args[_i + 1])
    del _args[_i:_i + 2]
SRC = Path(_args[0]) if len(_args) > 0 else HERE / "hk_classes.tsv"
OUT = Path(_args[1]) if len(_args) > 1 else HERE / "hk_class_table.cpp"

# hkClassMember::Type values.
TYPE_NAMES = [
    "Void", "Bool", "Char", "Int8", "UInt8", "Int16", "UInt16", "Int32", "UInt32",
    "Int64", "UInt64", "Real", "Vector4", "Quaternion", "Matrix3", "Rotation",
    "QsTransform", "Matrix4", "Transform", "Zero", "Pointer", "FunctionPointer",
    "Array", "InplaceArray", "Enum", "Struct", "SimpleArray", "HomogeneousArray",
    "Variant", "CString", "ULong", "Flags", "Half", "StringPtr",
]
ZERO, POINTER, ARRAY, INPLACEARRAY, ENUM, STRUCT = 19, 20, 22, 23, 24, 25
SIMPLEARRAY, HOMOGENEOUSARRAY, VARIANT, FLAGS = 26, 27, 28, 31

# s_typeProperties (0x017f0470): (size, alignment) of the fixed-size types, Win32.
BASIC = {1: (1, 1), 2: (1, 1), 3: (1, 1), 4: (1, 1), 5: (2, 2), 6: (2, 2), 7: (4, 4),
         8: (4, 4), 9: (8, 8), 10: (8, 8), 11: (4, 4), 12: (16, 16), 13: (16, 16),
         14: (48, 16), 15: (48, 16), 16: (48, 16), 17: (64, 16), 18: (64, 16), 32: (2, 2)}
PTR = 4  # every LU packfile uses the MsvcWin32 layout rules: 4-byte pointers
POINTERLIKE = (20, 21, 29, 30, 33)
SIZE_OF = {ARRAY: 8 + PTR, SIMPLEARRAY: 4 + PTR, HOMOGENEOUSARRAY: 2 * PTR + 4,
           VARIANT: 2 * PTR, INPLACEARRAY: 0}

# hkClassMember flags.
FLAG_ALIGN_8, FLAG_ALIGN_16, FLAG_NOT_OWNED, FLAG_SERIALIZE_IGNORED = 0x80, 0x100, 0x200, 0x400
ENUM_FLAG_STORAGE = ((8, 1), (16, 2), (32, 4))  # Havok 4.5: ENUM_8 / ENUM_16 / ENUM_32


class Member:
    def __init__(self, f):
        self.name = f[1]
        self.type, self.sub, self.carr, self.flags = (int(x) for x in f[2:6])
        self.cls = None if f[6] == "-" else f[6]
        self.enum = None if f[7] == "-" else f[7]
        self.native_offset = None if f[8] == "-" else int(f[8])
        self.offset = self.size = self.align = None


class Class:
    def __init__(self, f):
        self.name = f[1]
        self.parent = None if f[2] == "-" else f[2]
        self.n_interfaces, self.flags, self.described_version = (int(x) for x in f[3:6])
        self.native_size = None if f[6] == "-" else int(f[6])
        self.enums = []    # (name, [(value, name)])
        self.members = []
        self.size = self.align = None
        self.signature = None
        self.file_signatures = []


def load(path):
    versions = {}
    cur = cls = None
    for line in path.read_text().splitlines():
        if not line or line.startswith("#"):
            continue
        f = line.split("\t")
        if f[0] == "V":
            cur = versions.setdefault(f[1], {})
        elif f[0] == "C":
            cls = Class(f)
            assert cls.name not in cur, cls.name
            cur[cls.name] = cls
        elif f[0] == "E":
            items = [(int(v), n) for v, n in (x.split("=", 1) for x in f[2].split(";") if x)]
            cls.enums.append((f[1], items))
        elif f[0] == "M":
            cls.members.append(Member(f))
        elif f[0] == "S":
            cur[f[1]].file_signatures.append(int(f[2], 16))
        else:
            raise SystemExit("bad line: " + line)
    return versions


class Version:
    def __init__(self, name, classes):
        self.name = name
        self.c = classes

    def chain(self, name):
        out = []
        while name:
            out.append(self.c[name])
            name = self.c[name].parent
        return out[::-1]

    def enum(self, ref):
        owner, name = ref.split("::")
        for n, items in self.c[owner].enums:
            if n == name:
                return n, items
        raise KeyError(ref)

    # --- layout (0x00a58140 and helpers) -------------------------------------

    @staticmethod
    def enum_storage(m):
        if m.type != ZERO and m.sub:
            return BASIC[m.sub]
        for bit, size in ENUM_FLAG_STORAGE:
            if m.flags & bit:
                return size, size
        raise ValueError("enum member %s has no storage size" % m.name)

    def member_align(self, m):
        t = m.sub if m.type == ZERO else m.type
        if t in (ENUM, FLAGS):
            a = self.enum_storage(m)[1]
        elif t in BASIC:
            a = BASIC[t][1]
        elif t in POINTERLIKE or t in SIZE_OF:
            a = PTR
        elif t == STRUCT:
            # The largest member alignment in the struct's chain; interface
            # pointers do not count here.
            a = 1
            for c in self.chain(m.cls):
                for sm in c.members:
                    a = max(a, self.member_align(sm))
        else:
            raise ValueError("type %d" % t)
        extra = m.flags & (FLAG_ALIGN_8 | FLAG_ALIGN_16)
        if extra:
            a = max(a, 16 if extra == FLAG_ALIGN_16 else 8)
        return a

    def member_size(self, m):
        t = m.sub if m.type == ZERO else m.type
        n = max(1, m.carr)
        if t in (ENUM, FLAGS):
            return self.enum_storage(m)[0] * n
        if t in BASIC:
            return BASIC[t][0] * n
        if t in POINTERLIKE:
            return PTR * n
        if t in SIZE_OF:
            return SIZE_OF[t]
        if t == STRUCT:
            self.layout(m.cls)
            return self.c[m.cls].size * n
        raise ValueError("type %d" % t)

    def layout(self, name):
        target = self.c[name]
        if target.size is not None:
            return
        off, align = 0, 1
        # The offset and the alignment carry across the whole chain: no padding
        # reuse (reusePaddingOptimization = 0), so each class starts at the
        # padded end of its parent.
        for c in self.chain(name):
            for _ in range(c.n_interfaces):
                off = (off + PTR - 1) // PTR * PTR + PTR
                align = max(align, PTR)
            for m in c.members:
                a = self.member_align(m)
                align = max(align, a)
                off = (off + a - 1) // a * a
                sz = self.member_size(m)
                if c.size is None:
                    m.offset, m.size, m.align = off, sz, a
                off += sz
            off = (off + align - 1) // align * align
            if c.size is None:
                c.size, c.align = off, align

    # --- signature (0x00ad52f0 / 0x00ad54f0 / 0x01217330) --------------------

    @staticmethod
    def enum_sig(name, items):
        b = name.encode()
        for v, n in items:
            b += n.encode() + struct.pack("<i", v)
        return b + struct.pack("<i", len(items))

    def class_sig_bytes(self, c):
        b = struct.pack("<i", c.n_interfaces)
        for n, items in c.enums:
            b += self.enum_sig(n, items)
        b += struct.pack("<i", len(c.enums))
        for m in c.members:
            t, sub, flags, extra = m.type, m.sub, m.flags, 0
            if t in (ENUM, FLAGS):
                # The storage size is folded into the flags; Havok 4.5 tables keep
                # it in the flags already and leave the subtype 0.
                if sub:
                    flags ^= BASIC[sub][0] * 8
                sub = 0
            if flags & FLAG_SERIALIZE_IGNORED:
                flags ^= FLAG_SERIALIZE_IGNORED
                extra, sub, t = sub, t, ZERO
            if m.cls and m.type != POINTER and m.sub != POINTER:
                for pc in reversed(self.chain(m.cls)):
                    b += self.class_sig_bytes(pc)
            if m.enum:
                b += self.enum_sig(*self.enum(m.enum))
            b += m.name.encode() + struct.pack("<HH", t, sub)
            if extra:
                b += struct.pack("<H", extra)
            b += struct.pack("<HH", m.carr & 0xFFFF, flags & 0xFFFF)
        return b + struct.pack("<i", len(c.members))

    def signature(self, name):
        return zlib.crc32(b"".join(self.class_sig_bytes(c) for c in reversed(self.chain(name))))


def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def ident(s):
    return "".join(ch if ch.isalnum() else "_" for ch in s)


def main():
    versions = {n: Version(n, c) for n, c in load(SRC).items()}
    pnames = set(versions["Havok-5.1.0-r1"].c)
    errors = []
    for v in versions.values():
        for c in v.c.values():
            v.layout(c.name)
            c.signature = v.signature(c.name)
            # Native 7.1 classes: the client's compiled offsets and sizes must match.
            for m in c.members:
                if m.native_offset is not None and m.native_offset != m.offset:
                    errors.append("%s %s.%s: computed offset %d, client has %d" % (v.name, c.name, m.name, m.offset, m.native_offset))
            # (an empty C++ class has sizeof 1; the reflection layout gives 0)
            if c.native_size is not None and c.native_size != c.size and not (c.size == 0 and c.native_size == 1):
                errors.append("%s %s: computed size %d, client has %d" % (v.name, c.name, c.size, c.native_size))
            for s in c.file_signatures:
                if s != c.signature:
                    errors.append("%s %s: computed 0x%08x, files carry 0x%08x" % (v.name, c.name, c.signature, s))
    if errors:
        raise SystemExit("layout/signature mismatch:\n" + "\n".join(errors))

    out = [
        "// GENERATED by gen_hk_classes.py from hk_classes.tsv. Do not edit.",
        "//",
        "// Havok class layouts and signatures for every Havok version LU's .hkx files",
        "// use, as the 1.10.64 client defines and lays them out (see README.md).",
        "",
        '#include "havok/classes/hk_classes.h"',
        "",
        "namespace lu::assets::havok {",
        "namespace {",
        "",
    ]
    regs = []
    for v in versions.values():
        vid = ident(v.name)
        names = list(v.c)
        index = {n: i for i, n in enumerate(names)}
        for c in v.c.values():
            cid = "%s_%s" % (vid, ident(c.name))
            for n, items in c.enums:
                out.append("constexpr HkEnumItem k%s_%s_items[] = {%s};" % (
                    cid, ident(n), ", ".join("{%d, %s}" % (val, cstr(nm)) for val, nm in items)))
            if c.enums:
                out.append("constexpr HkEnum k%s_enums[] = {%s};" % (cid, ", ".join(
                    "{%s, k%s_%s_items, %d}" % (cstr(n), cid, ident(n), len(items)) for n, items in c.enums)))
        for c in v.c.values():
            cid = "%s_%s" % (vid, ident(c.name))
            if not c.members:
                continue
            rows = []
            for m in c.members:
                if m.enum:
                    owner, en = m.enum.split("::")
                    k = [n for n, _ in v.c[owner].enums].index(en)
                    eref = "&k%s_%s_enums[%d]" % (vid, ident(owner), k)
                else:
                    eref = "nullptr"
                rows.append("    {%s, HkType::%s, HkType::%s, %d, 0x%04x, %d, %d, %d, %d, %s, %s}," % (
                    cstr(m.name), TYPE_NAMES[m.type], TYPE_NAMES[m.sub], m.carr, m.flags,
                    m.offset, m.size, m.align, index.get(m.cls, -1),
                    cstr(m.cls) if m.cls else "nullptr", eref))
            out.append("constexpr HkMember k%s_members[] = {" % cid)
            out += rows
            out.append("};")
        out.append("constexpr HkClass k%s_classes[] = {" % vid)
        for c in v.c.values():
            cid = "%s_%s" % (vid, ident(c.name))
            canonical = c.name
            if v.name == "Havok-4.5.0-r1" and c.name.startswith("hk") and "hkp" + c.name[2:] in pnames:
                canonical = "hkp" + c.name[2:]
            out.append("    {%s, %s, %d, %d, %d, 0x%08x, %s, %d, 0x%x, %d, %s, %d, %s, %d}," % (
                cstr(c.name), cstr(canonical), index[c.parent] if c.parent else -1,
                c.size, c.align, c.signature, "true" if c.file_signatures else "false",
                c.n_interfaces, c.flags, c.described_version,
                "k%s_members" % cid if c.members else "nullptr", len(c.members),
                "k%s_enums" % cid if c.enums else "nullptr", len(c.enums)))
        out.append("};")
        out.append("")
        regs.append("    {%s, k%s_classes, %d}," % (cstr(v.name), vid, len(v.c)))
    out.append("constexpr HkClassRegistry kRegistries[] = {")
    out += regs
    out.append("};")
    out.append("")
    out.append("} // namespace")
    out.append("")
    out.append("std::span<const HkClassRegistry> AllHkClassRegistries() { return kRegistries; }")
    out.append("")
    out.append("} // namespace lu::assets::havok")
    OUT.write_text("\n".join(out) + "\n")
    if PY_OUT:
        write_python(versions, pnames, PY_OUT)
    total = sum(len(v.c) for v in versions.values())
    checked = sum(len(c.file_signatures) for v in versions.values() for c in v.c.values())
    native = sum(1 for v in versions.values() for c in v.c.values() for m in c.members if m.native_offset is not None)
    print("wrote %s: %d classes in %d versions; %d file signatures and %d native 7.1 member offsets matched"
          % (OUT.name, total, len(versions), checked, native))


def write_python(versions, pnames, path):
    """The layouts as a Python module: LAYOUTS[version][class] = (parent,
    canonical name, size, signature, members), each member a tuple
    (name, type, subtype, c_array_size, flags, offset, size, class, enum),
    enum being {value: item name} or None. Offsets are from the start of the
    object; members are the class's own, parents' come through `parent`."""
    out = [
        "# GENERATED by lu-assets src/havok/classes/gen_hk_classes.py from hk_classes.tsv.",
        "# Do not edit: regenerate with gen_hk_classes.py --py.",
        "#",
        "# Havok class layouts and signatures for every Havok version LU's .hkx files",
        "# use, as the 1.10.64 client lays them out. LAYOUTS[version][class] =",
        "# (parent, canonical_name, size, signature, members); each member is",
        "# (name, type, subtype, c_array_size, flags, offset, size, class, enum)",
        "# with enum = {value: name} or None. Type numbers are hkClassMember::Type.",
        "",
        "TYPE_NAMES = %r" % (TYPE_NAMES,),
        "",
        "LAYOUTS = {",
    ]
    for v in versions.values():
        out.append("    %r: {" % v.name)
        for c in v.c.values():
            canonical = c.name
            if v.name == "Havok-4.5.0-r1" and c.name.startswith("hk") and "hkp" + c.name[2:] in pnames:
                canonical = "hkp" + c.name[2:]
            ms = []
            for m in c.members:
                e = dict(v.enum(m.enum)[1]) if m.enum else None
                ms.append((m.name, m.type, m.sub, m.carr, m.flags, m.offset, m.size, m.cls, e))
            out.append("        %r: (%r, %r, %d, 0x%08x, %r)," % (c.name, c.parent, canonical, c.size, c.signature, tuple(ms)))
        out.append("    },")
    out.append("}")
    path.write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
