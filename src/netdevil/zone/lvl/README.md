# LVL (Scene/Level) Format

**Extension:** `.lvl`
**Used by:** The LEGO Universe client for the scenes a zone's `.luz` lists: lighting and
sky, placed objects (with LDF configs) and particle effects

## Two layouts

LVL files come in two layouts, told apart by the first four bytes:

- **Old (flat) layout**, file versions 31 to 43: no chunks, every section in order
- **Chunked layout**, file versions 44 to 49: starts with `CHNK`; four chunks found
  through offsets

The 1.10.64 client reads both (`SceneLoader::LoadLvlFile` @ 01048a90).

## Versions in the client history

Distinct files per version (2,366 plain files, plus 90 more that the 1.7.45 and 1.9.76 dumps
keep as SD0 cut from a pack, which `sd0_unwrap` opens; 248 further SD0 copies inflate to one of the
2,366):

| Layout | Version | Files |
|--------|---------|-------|
| old | 31 | 2 |
| old | 32 | 1 |
| old | 33 | 8 |
| old | 34 | 1 |
| old | 35 | 4 |
| old | 36 | 47 |
| old | 37 | 2 |
| old | 38 | 20 |
| old | 39 | 216 |
| old | 40 | 151 |
| old | 41 | 209 |
| old | 42 | 389 |
| old | 43 | 28 |
| chunked | 44 | 197 |
| chunked | 45 | 264 |
| chunked | 46 | 194 |
| chunked | 47 | 200 |
| chunked | 48 | 458 |
| chunked | 49 | 65 |

0.179.12 to 1.2.33 ship only old-layout files (36 to 42). 1.4.49 is the first numbered
client with chunked files (44, 45). 1.10.64 ships chunked 44 to 48 plus 11 old-layout files
(40 to 43). Version 49 occurs only in two leaked builds.

## Chunked layout

### CHNK header (20 bytes)

```
Offset  Size  Type   Field
0x00    4     u32    magic 0x4B4E4843 ("CHNK")
0x04    4     u32    chunk id (1000, 2000, 2001 or 2002)
0x08    2     u16    header version
0x0A    2     u16    data version
0x0C    4     u32    total size, header included
0x10    4     u32    data offset: absolute file offset of the payload
```

In every file the payload starts 32 bytes into the chunk (the header, then 12 bytes of
0xCD) and the chunk ends in 1 to 16 bytes of 0xCD padding up to a multiple of 16. The
header version is 1 everywhere and so is the data version, except the environment
chunk's: 1 in version 44 files, 2 from 45. The field layouts are chosen by the file
version (in the FIB), not by these chunk versions: the client reads both of them and checks
neither. The chunks follow each other with no gap: FIB, environment, objects, particles.

The 0xCD bytes are unwritten memory of the editor, a debug build: it starts the payload and
the next chunk at a multiple of 16 and does not clear what lies between.

### Chunk 1000 — FIB (file info block), first in the file

```
u32 version, u32 revision,
u32 environment chunk offset, u32 object chunk offset, u32 particle chunk offset
```

An offset of 0 means the chunk is absent. The client follows these offsets; it neither scans
for chunks nor looks at the ids it finds there. (`lvl_parse` does check them: in every file
they are right.)

`version` only selects fields. In the chunked layout it is not checked against a maximum:
version 49 files load in 1.10.64, which itself writes 48. An old-layout file above 48 is
refused ("Level file ... is newer than the client understands") and its scene does not load.
Objects are only read from version 3 on.

### Chunk 2000 — environment

```
u32 lighting offset, u32 skydome offset, u32 editor settings offset   (absolute)
then the three parts the offsets point to (in this order in every file)
```

With a lighting offset of 0 the client reads none of the three parts, whatever the other two
offsets are (`has_lighting` false): 281 chunked files have an environment chunk with no lighting.

### Chunk 2001 — objects: `u32 count`, then that many objects

### Chunk 2002 — particles: `u32 count`, then that many particles

## Old layout

```
u16 version, u16 (equal to version in every file; not used)
version >= 32: u8 no_editor_settings (0 in every file)
version >= 37: u32 revision
lighting, skydome
version >= 37 and no_editor_settings == 0: editor settings
version >= 3:  u32 count, objects
version >= 5:  u32 count, sounds:
                 f32[3] position, then
                 version >= 35: config (u32 character count + UTF-16LE text);
                 before: a 520-byte (260 UTF-16 character) zero-padded name
version >= 5:  u32 count, particles (before version 44 the file may end before them)
```

Sounds exist only in the old layout: 51 files (versions 34 to 40) have them, 898 in all.

## Shared parts

### Lighting (SceneLoader::ReadLightingInfo @ 0102f8f0)

```
version >= 45: f32 blend time
f32[3] ambient, f32[3] specular, f32[3] upper hemisphere, f32[3] light position
version 31-38: f32 fog near, f32 fog far
version >= 39: min and max draw distances, 6 × f32 each: fog near, fog far,
               post-fog solid, post-fog fade, static object distance, dynamic object distance
version >= 40: u32 count, then count × (u32 group id, f32 min, f32 max)  (cull settings)
version >= 31: f32[3] fog colour
version >= 36: f32[3] directional light colour
version < 42:  f32[3] spawn position; version >= 33: f32[4] spawn rotation (W first)
```

### Skydome (ReadSkydomeInfo @ 0102f550)

```
u32-length string skydome .nif
version >= 34: u32-length string sky layer .nif, 4 × u32-length string ring layer .nif
```

### Editor settings (version >= 37; ReadEditorSettings @ 0101b090)

```
u32 block size (bytes after this field), u32 colour count, count × f32[3] (r, g, b)
```

### Object (ReadLvlObjectData @ 0103ba20)

```
u64 object id, u32 LOT
version >= 38: u32 node type
version >= 32: u32 glom id
f32[3] position, f32[4] rotation (W, X, Y, Z), f32 scale
u32 character count + UTF-16LE config text (LDF "key=type:value" entries)
version >= 7: u32 render attribute count; if not 0: char[64] technique name, then per
              attribute: char[64] name, u32, u8, f32[16]
```

No file in the history has a render technique (all 194,649 objects have count 0). It could not
work: the level editor of a development client writes 4 floats per attribute, the game reads 16.
The node types used are 1 (183,023 objects), 2 (11,178), 4, 6, 7, 8, 9 and 10; the
client uses a stored value only when it is 0 to 10 and treats others as 1.

### Particle (LoadParticles @ 01048320)

```
version >= 43: s16 priority
f32[3] position, f32[4] rotation (W first)
u32 character count + UTF-16LE effect names (';'-separated .psb paths)
version < 46:  u16, the NUL that ends the names (not counted in their length)
version >= 46: u32 character count + UTF-16LE config text
```

The client stops at the first particle whose effect names are empty; in no file does
that leave particles unread.
In all 20,715 particles of the history the priority is 0. The u16 before version 46 is the end of
the effect names: the level editor of a development client from July 2010 writes the length and
then the text with its terminating NUL. The game skips it.

## Config text

Object, particle and sound configs are UTF-16LE on disk and kept losslessly as UTF-8
(`config_text`, WTF-8 for unpaired surrogates), then split the client's way
(`ldf_parse_name_value`: entries at both `,` and `\n`, a `\r` stays in the value).
55 object configs contain a `\r`.

## Library notes

- `lvl_parse` throws `LvlError` on a short read and on any byte it would not reproduce:
  non-0xCD bytes in a chunk's filler or padding, environment bytes no part covers, an
  environment part outside its chunk, bytes outside every chunk, overlapping chunks, or
  trailing bytes. The one exception is an old-layout file that ends inside its object
  list (one version 43 file in the history): the objects before the end are kept and the
  partial one is kept as raw bytes (`objects_truncated`, `objects_truncated_tail`)
- `lvl_write` writes every field from the struct, so edits reach the file. A config is
  written as its `config_text` while that still parses to `config`, and rebuilt from
  `config` once `config` was edited; an LDF entry whose `value` and `raw_value`
  disagree (only one was edited) makes the writer throw instead of dropping the edit
- `lvl_write` throws rather than drop data the layout cannot hold: sounds in a chunked
  file, objects/sounds/particles in versions that have no such section
- The CHNK header and data versions are kept (`fib_chunk`, `env_header_version`,
  `env_data_version`, `objects_chunk`, `particles_chunk`); the writer always lays
  chunks out as above
- The JSON form (`lvl_json.h`) carries every field, the old layout's included, so
  JSON -> `lvl_write` reproduces the file. `config_text` is in the JSON only when the
  `config` entries do not give the text back exactly (never the case in 1.10.64). To edit
  a config, change either one; if both are there and disagree, loading throws `LvlError`

## Round trip

All 2,366 plain distinct `.lvl` files and the 90 from SD0 copies
round-trip byte for byte; the JSON round trip and an edit-every-field check (parse,
change, write, re-parse) also pass on all 2,456.

## References

- lcdr/lu_formats lvl.ksy (github.com/lcdr/lu_formats)
- DarkflameServer Zone.cpp LoadLevel() (github.com/DarkflameUniverse/DarkflameServer)
- legouniverse.exe 1.10.64: SceneLoader::LoadLvlFile @ 01048a90, ReadLvlHeader @ 010117d0,
  ReadLightingInfo @ 0102f8f0, ReadSkydomeInfo @ 0102f550, ReadEditorSettings @ 0101b090,
  ReadLvlGameObjects @ 0103c420, ReadLvlObjectData @ 0103ba20, LoadSounds @ 0103c110,
  LoadParticles @ 01048320, EnvironmentChunk::ReadLvlChunk2000 @ 01065720
