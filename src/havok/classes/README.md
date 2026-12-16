# Havok class layouts (per version)

LU's binary packfiles were saved by five Havok versions: 4.5.0-r1 (17 distinct
files), 5.1.0-r1 (102), 6.5.0-r1 (435), 7.0.0-r1 (2,667) and 7.1.0-r1 (3,122).
In a packfile each object is stored in the memory layout of its class in the
version that saved it, and that layout changes from version to version. A
reader that uses one set of offsets reads the other versions wrong. This
module gives the layout of every class LU's files use, in each of those versions.

## Where the layouts come from

The 1.10.64 client (legouniverse.exe) links Havok 7.1 and keeps a class
registry for each older version, so it can load and convert old files:

| Version | Registry classes array | Classes | Kind |
|---|---|---|---|
| Havok-4.5.0-r1 | 0x014d1148 | 403 | hkCompat |
| Havok-5.1.0-r1 | 0x014beb58 | 474 | hkCompat |
| Havok-6.5.0-r1 | 0x0149d828 | 705 | hkCompat |
| Havok-7.0.0-r1 | 0x01486dc8 | 795 | hkCompat |
| Havok-7.1.0-r1 | 0x01514628 | 451 | native |

Each registry is set up by a dynamic initializer that calls the registry
constructor (0x00a53880). Each class is an `hkClass` in .bss built by
`hkClass::hkClass` (0x00ad4f90) from static member and enum tables.
`hk_classes.tsv` is a trimmed dump of those tables. It was made with a Ghidra
script that walked every call to the constructor. It keeps the classes named in
any LU file's `__classnames__`, plus the shape, physics and scene classes the
semantic reader handles, and their parents, embedded structs and enum owners:
543 classes in all.

The compat tables store no offsets: the client computes them when a registry
is first used. `gen_hk_classes.py` repeats that computation and writes
`hk_class_table.cpp`.

- **Layout** is `hkStructureLayout::computeMemberOffsetsInplace` (0x00a58140), using
  the member alignment (0x00a57e80) and size (0x00a57f90) helpers and the
  `s_typeProperties` table (0x017f0470). The rules are MsvcWin32, the same
  rules every LU packfile header declares: 4-byte pointers, little endian, no
  padding reuse, empty base class optimisation. The offset and the maximum
  alignment carry through the whole class chain, root first:
  1. each declared interface adds a 4-byte vtable pointer;
  2. each member is aligned and placed;
  3. each class ends padded to the alignment so far, and the next class starts
     there.

  Per-member details:
  - a struct aligns to its largest member alignment, over its parents'
    members too (`hkClass::getNumMembers` 0x00ad4ef0 counts the whole chain);
  - an enum or flags member is sized and aligned by its subtype
    (`hkClassMember::getSizeInBytes` 0x00ad1550, `getAlignment` 0x00ad1710);
  - the ALIGN_8/ALIGN_16 flags raise a member's alignment;
  - pointers, arrays, simple/homogeneous arrays and variants take their size
    from the layout rules' pointer size (4), not from `s_typeProperties`; an
    in-place array takes 0 bytes;
  - a ZERO (never saved) member is laid out as its subtype.

  For the 5.1, 6.5, 7.0 and 7.1 tables these rules give exactly what the
  client computes: a literal re-implementation of 0x00a58140 and its two
  helpers gives the same offset for every member and the same size for every
  class.

  The 4.5 tables are the exception. Their enum members have no subtype (0,
  VOID) and carry the old ENUM_8/16/32 flags (8/16/32) instead, and their ZERO
  members have basic subtypes. The 7.1 helpers send both cases to
  `getSizeInBytes`/`getAlignment`, which look the type up as VOID or ZERO and
  return -1, so the client's own pass would give 54 of the 4.5 classes
  negative or shifted offsets. lu-assets uses the 4.5 rules instead: ENUM_N
  flags give the storage size, and a ZERO member takes its subtype's size and
  alignment. Those layouts match every 4.5 signature, and every 4.5 object in
  the corpus check below fits them.
- **Signature** is `hkClass::getSignature` (0x00ad54f0): a CRC-32 over
  `writeSignature` (0x00ad52f0) of the class and then each parent, with enum
  signatures from 0x01217330. This is the value files store next to each class
  name in `__classnames__`.

The generator refuses to write output unless every check passes:
- the 303 (version, class) signatures LU files carry all match;
- the 486 member offsets of the native 7.1 classes, which the client
  compiled in, all match.

One value is taken from code rather than from the static tables: the native
7.1 `hkpMoppCode::buildType` member's enum pointer is null in static data. A
dynamic initializer at 0x0140e250 sets it to the class's `BuildType` enum, and
the file signature only matches with that enum.

## Checks against LU's files

`tests/havok/hkx_corpus_check` runs over `hkx-corpus.tsv`, every distinct
packfile LU has shipped: 6,343 files and 2,272,252 objects. It checks:
- every `__classnames__` signature matches the registry;
- every object fits its computed class size before the next object;
- every pointer fixup inside an object lands on a pointer member of the
  computed layout;
- the semantic reader parses each file, and every triangle index it extracts
  is in range.

There are 0 failures in any version. The unit tests (`test_hk_classes.cpp`):
- recompute every stored signature in C++;
- check known file signatures and the version-to-version layout differences;
- hold the hand-written 7.1 offsets the writer uses (`hkx_binary_offsets.h`)
  to this table. This found three wrong constants:
  - `hkpShapeCollection` `disableWelding`/`collectionType` are at +20/+21, not
    +16/+17;
  - `hkpCompressedMeshShape` `materialStriding`/`numMaterials` were swapped.

## API

```cpp
#include "havok/classes/hk_classes.h"
using namespace lu::assets::havok;

const HkClassRegistry* reg = FindHkClassRegistry("Havok-6.5.0-r1");
const HkClass* rb = reg->Find("hkpRigidBody");      // also finds 4.5's hkRigidBody
HkMemberRef f = reg->FindMember(*rb, "motion.motionState.transform");
// f.offset: from the object start; f.member->type, ->size, ->enum_def ...
```

- `HkClass` has the saved name and a canonical name. 4.5's un-prefixed physics
  classes map to their `hkp*` names.
- Each class records its parent, size, alignment and signature, and whether
  LU files confirm the signature.
- Members are listed per declaring class, with absolute offsets.
- `ElementSize` gives the element size of an array member.
- `PointerSlots` lists every fixup-able pointer in an object.
- `ComputeSignature` recomputes a class signature from the table.

## hkUFloat8

`hk_ufloat8.h` packs and unpacks the one-byte hkUFloat8. From Havok 5.1,
`hkMotionState::maxLinearVelocity` and `maxAngularVelocity` are saved this way.
The byte is an index into the client's 256-entry table `hkUFloat8_intToReal`
(`0x014ecba0`), which runs from 0 through 0.01 up to 1e6. Packing follows
`hkUFloat8::operator=` (`0x00ad3670`):
- values below 0.01 give 0;
- any other value gives the first entry that is not smaller than it.

LU's 5.1 to 7.1 bodies all hold 127, which is 202.8.

## Regenerating

`python3 gen_hk_classes.py` rewrites `hk_class_table.cpp` from
`hk_classes.tsv`. To add a class, extend the dump script's class list and
re-dump from the client. The generator's checks then cover the new class like
the others.

`python3 gen_hk_classes.py --py hk_layouts.py` also writes the same layouts as
a Python module. blender-lu-physics keeps a copy as `hkx/hk_layouts.py`; copy
it again whenever the table changes.
