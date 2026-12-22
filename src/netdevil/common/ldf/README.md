# LDF (LEGO Data Format)

**Extension:** (embedded format, not a standalone file)
**Used by:** LVL object config strings, particle config_data, LUZ path waypoint configs, and network packets throughout the LU client

## Overview

LDF is a typed key-value configuration system used pervasively in LEGO Universe. It appears in two forms: text LDF (in LVL config strings and various embedded contexts) and binary LDF (in LUZ path waypoint data).

## Text LDF Layout

Each entry is one line with the format: `key=type_id:value`

Lines are separated by `\n` (LF). The text is UTF-16LE in the source file and UTF-8 here.

For text from client data files (.lvl configs) use `ldf_parse_name_value`, which follows
the client (LwoNameValue::FromString @ 010fa220): entries split at both `,` and `\n`, a
`\r` stays in the value, the text ends at the first U+0000, the type is `_wtoi` of the text
before the first `:` (so `o:x` is type 0), and an entry with no `:` has no type and an
empty value. `ldf_parse` is the older line-based parser (used for boot.cfg-style text).

```
Example:
  CheckPrecondition=0:          (wstring, empty value)
  create_physics=7:1            (bool, true)
  modelScale=3:1.5              (float, 1.5)
  objectLOT=1:6326              (s32, 6326)
```

### LdfType Enum

```
ID   Type      Storage       Description
--   ----      -------       -----------
0    WString   string        UTF-16 string (appears as ASCII after conversion)
1    S32       int32_t       Signed 32-bit integer
3    Float     float         Single-precision float
4    Double    double        Double-precision float
5    U32       uint32_t      Unsigned 32-bit integer
7    Bool      bool          Boolean: "1" is true. The client takes any other number as false
8    U64       uint64_t      Unsigned 64-bit integer
9    ObjId     int64_t       Signed 64-bit object ID (LWOOBJID)
13   Utf8      string        8-bit string: the client keeps the low byte of each UTF-16 unit
```

## Binary LDF Layout (LUZ paths)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       count — number of key-value pairs
  Per pair (count times):
  +0x00  1    u8        key_len
  +0x01  2N   wchar[N]  key — UTF-16LE encoded (N = key_len)
  +1+2N  1    u8        value_len
  +2+2N  2M   wchar[M]  value — UTF-16LE encoded (M = value_len)
```

## Version

No versioning -- both text and binary LDF use a single format with no version field. The type ID enum is fixed across all usage contexts.

## Key Details

- Text LDF: type IDs 2, 6, 10-12, 14+ are not used in practice
- Text LDF strings are encoded as UTF-16LE in the source file, decoded losslessly to UTF-8
- Binary LDF values carry the type too, as in `7:1`; the client gives them to the same type
  parser (0x108bfef). `ldf_parse_binary` returns them as text
- The format is used in LVL chunk 2001 (object config), LUZ path waypoints, and network replication
- `LdfEntry` holds both the value text as the file spelled it (`raw_value`, which writers
  emit) and the typed `value`. To edit an entry set both (`value = ldf_parse_value(type,
  raw_value)`); `ldf_write_text` throws `std::invalid_argument` for an entry whose two
  disagree, rather than write one and silently drop an edit to the other

## References

- DarkflameServer LDFFormat.h eLDFType enum (github.com/DarkflameUniverse/DarkflameServer)
- Ghidra RE of legouniverse.exe object config string parsing
