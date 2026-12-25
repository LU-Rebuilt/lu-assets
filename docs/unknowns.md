# Open questions and their answers

Every place in this library that once called something unknown, unverified, reserved or kept as
raw bytes, and what became of it. "Solved" says how it is known. "Cannot be known" says what was
looked at and why that does not settle it.

Counts are of distinct files over all clients at hand (pre-release 2010 builds to 1.10.64, the
unreleased 1.11 files and development builds). Addresses are of `legouniverse.exe` 1.10.64
unless another program is named; the READMEs of the formats have the details.

## Solved

### Bricks

| What | Where | Status |
|------|-------|--------|
| `.g` block 0x08, geometry that depends on connections | `lego/brick_geometry/brick_connectivity.h` | Every field is known, from the client's walk over it (`0x00945480`, `0x0098e120`) and from all 28,186 files, which decode to the last byte. All indices are in range |
| Its `kind` values | `BrickPartKind` | 1 stud, 2 body, 4 underside, 8 tube; no others occur. A mask of kinds the client draws with; the game passes all four |
| Two extra words per index after a replacement mesh | `BrickReplacementMesh` | The average-normal and round-edge index of each corner. Never read, as no file has both, and 0 in all 14,497 meshes that have them |
| Attached bricks that are turned | `BRICK_ATTACHED_ASKEW` | An underside shows its replacement mesh instead of nothing when the other brick is in another rigid body or more than 1 degree off a quarter turn |
| Sections of the pre-BG01 `.g` files | `brick_geometry_types.h` | The arrays hold the last section first. Read so, every section is self-contained: the first is the body, the third the underside's tubes, pins and ribs |

### Zones

| What | Where | Status |
|------|-------|--------|
| `.luz` scene `type` | `netdevil/zone/luz` | A layer number. No meaning beyond "layer 0 must exist and owns the triggers file". 1 is always sound and 2 always effects, by the designers' habit |
| `.luz` boundaries | `netdevil/zone/luz` | Read, stored, never used. No file has one: the level editor writes the count as a constant 0 |
| Three bytes after a scene's name | `netdevil/zone/luz` | The scene's colour in the level editor, from its zone saver. The order of the three is below |
| `.luz` files of 1.7.45 and 1.9.76 that "cannot be read" | `netdevil/archive/sd0` | SD0 as cut from a pack: the compressed file, cut out with its uncompressed size, so the divider and the next records follow. Nothing is lost. `sd0_unwrap` opens all 615 files of the two dumps, and no file there is anything else |
| `.lvl` chunk versions, format version | `netdevil/zone/lvl` | Read and never checked. Only an old-layout file above 48 is refused |
| `.lvl` 0xCD filler | `netdevil/zone/lvl` | Unwritten memory of a debug build; chunks and payloads start at multiples of 16 |
| `.lvl` u16 after a particle's names, before version 46 | `LvlParticle::unused_u16` | The names' terminating NUL: the editor of a 2010 development client writes length + 1 characters |
| `.lvl` render attributes: 4 or 16 floats | `LvlRenderAttr` | The editor writes 4, the game reads 16 (a count of bytes taken for floats). No file has any |
| `.aud` `boredomTime` | `netdevil/zone/aud` | Sent with the music cue (`0x01074b90`): seconds until it stops itself, negative for never |

### Sound

| What | Where | Status |
|------|-------|--------|
| `.seq` kinds 0 and 2 | `netdevil/audio/seq` | From the editor's own code: 0 a free slot, 1 a sound, 2 a sound with a place in the world, 3 a music script |
| FEV manifest entry 0x12, "always 0" | `FevManifestType::SUSTAIN_POINT_COUNT` | The number of sustain points; equal to a count of them in all 176 files, and 1 in 13 of them |
| FEV third word per bank and language | `FevBank::LangChecksum::suffix_index` | The STRR index of what is appended to the bank's file name for the language (event player 4.36). 0 in every file |
| FEV reverb `diffusion`, `density` | `FevReverbDefinition` | Exactly that: the object holds FMOD's `FMOD_REVERB_PROPERTIES` member by member. No LU file has a reverb definition |
| FEV layer flags and the word of simple events | `FevLayer::layer_flags`, `FevEvent::simple_event_word` | "The layer's sounds play" (`fmod_event.dll` 4.32) |
| FSB: 16 zeros after the sample headers of some files | `FsbFile::sample_header_padding` | Aligns the audio to 32 bytes: with an even number of samples it takes 16 |
| FSB header `mode` | `fmod/fsb` | Options of the bank builder, not `FMOD_MODE` |
| FSB header bytes 0x18-0x2F ("reserved") | `fmod/fsb` | MD5s of the sample names and of the headers |
| Why `Ambience_Ninjago` does not build back identically | `fmod/fdp` | Its project had four more envelope points than the build kept, like the other three. The sample order was not the reason |

### Particles

| What | Where | Status |
|------|-------|--------|
| Effect tags `DS` and `CR` | `forkparticle/effect` | No effect: stored in the emitter, and nothing in the particle code reads them |
| Blend mode 2 "Subtractive" | `forkparticle/psb` | Overlay blending: its batch has a shader of its own (`0x0109e430`, `particles.fxo`) |
| Batch tables 0x42/0x43 and 2/0x10 | `forkparticle/psb` | Shader number and render phase of each batch |
| Types of custom data chunks | `forkparticle/psb` | The kind of plugin, 0 to 8 (`GetPluginType` of each plugin); 3 is the custom data plugin |
| Size in a `.peb` header | `PebFile::header` | The editor adds up its writes wrongly, so it is wrong in nearly every file; nothing checks it |
| Media FX's own settings in a `.peb`: 0x1f9 bytes per emitter, force slots, lights, canvas, render output | `PebEditorSettings`, `PebForceSlot`, `PebScene` | Named by reading Media FX's save and load code and its dialogs: slider ranges, scene lights, and every box of the "Render Output" window |

### Models, physics, pictures, interface

| What | Where | Status |
|------|-------|--------|
| `.kfm` transition types above 5 | `gamebryo/kfm` | 6 marks "invalid" in Gamebryo; higher numbers load like 0-3 and then do nothing |
| HKX packfile: 0xFF after the fixup tables | `havok/packfile` | Fills each table to 16 bytes, in all 19,200 sections |
| HKX packfile: last byte of the name fields | `havok/packfile` | Headers are filled with 0xFF first; the same reason the unset fields are -1 |
| HKX tagged files: string 1 instead of 0 | `havok/tagged` | 0 is the empty text, 1 is "no string" (`0x0061f2d0`) |
| HKX tagged files: a "second encoding" of `resourceHandles` | `havok/tagged` | Never existed. Read by the client's rules, every file ends where its root object does |
| HKX fourth word of 32-bit triangles | `havok/reader` | 0 in all 6,570,532 of them |
| `.dds` shorter than its header says | `microsoft/dds` | The client loads it and shows random memory. `dds_decode` and `dds_require_complete` refuse it |
| `.dds` `reserved1` | `microsoft/dds` | Signatures of NVIDIA Texture Tools, GIMP and ImageMagick; nothing reads them |
| `.gfx` external pictures | `scaleform/gfx` | DDS and TGA (JPEG where built in). The movies name DDS only |
| `.gfx` tags from 1000 | `scaleform/gfx` | Three occur, 1000, 1001 and 1003, and all are read |
| `.gfx` tag 71, two bytes after the address | `GfxAssets::reserved` | Fixed by SWF: 1 and 0 |
| The bank checksum of FMOD Designer 4.28 | `fsb_bank_checksum_428` | MD5 of each file name with its extension and four bytes of the sample's mode; found by building banks with it |
| The last digits of numbers in LXFML | `lego/lxfml/crt_number` | The rounding of Microsoft's older C runtimes, reproduced |
| `.scm`: lines without `/` | `scm_run_steps` | The rules of a development client's `/runmacro` |

## Bytes that hold nothing

Kept so that files come back unchanged. They are leftover memory of the program that wrote the
file, so they differ from file to file without meaning anything, and no reader looks at them.

| What | Where |
|------|-------|
| Padding words and the upper bytes of `is_compressed` | `netdevil/archive/pk`, `pki` |
| Padding after texts and names | `FdbRow::text_padding`, `FdbTable::name_padding` |
| Bytes after a name's NUL | `NdFixedString`, `SeqSound::name_raw`, `.fcb`, `.pkg`, `.peb` names, `.psb` asset keys, `.lvl` sound names |
| Addresses of the saving program | `.seq` +0x04 and +0x48, `.psb` 0x128 and 0x178, `.psb` data pointers |
| `.psb` emission assets of type 255, 4, 256 and 65535 | `forkparticle/psb`; an unset buffer of the exporter |
| Bytes after the End tag of a movie | `GfxFile`, the exporter's buffer |
| The end of an older, longer save | `SettingsFile::stale_tail` |
| `.gfx`, `.fev` and `.hkx` data kept "raw" beside typed fields | Not unknown: the typed fields are the same data, the bytes are there to write an unedited file back exactly |

## Cannot be known

| What | Where | Looked at, and why it stays open |
|------|-------|----------------------------------|
| Which of a scene's three colour bytes is red, green and blue | `LuzScene::color_r` | The game skips them. The editor in a development client only copies them and sets white. No program that lets them be chosen or draws them is left, and most of the colours are greys |
| The 16 bytes per scene in version 33 `.luz` files | `LuzScene::scene_position` | The client skips 12 and 4 bytes. The fourth number is infinite in all 9 files. No program of that time is at hand |
| What the empty section of pre-BG01 `.g` files was for | `BrickGeometry::section_counts` | It is empty in all 1,036 files, and no program that reads them is known. Studs would fit: nothing else in the files has them |
| `.psb` custom data of type 10: one float | `forkparticle/psb` | 2 files. The type is the kind of editor plugin that wrote it. The Media FX at hand (2007) has kinds 0 to 8 and none of its plugins is kind 10; LU's artists had a later one. The game does not read custom data |
| The last 0x84 bytes of the emitter settings and the scene of a version 114 `.peb` | `PebEditorSettings::v114_raw`, `PebFile::v114_scene` | 3 files, all in a fan-made update. The Media FX at hand writes version 109, and Fork's 2017 SDK only covers the emitters. The game does not read projects |
| What wrote "DDSX" into 4 `.dds` files | `microsoft/dds` | The mark is in none of the clients' programs or libraries. Nothing reads it |
| Why 96 `.settings` files have a zero debug scale and time step | `gamebryo/settings` | The tool reads and writes the numbers as they are; the files do not say who set them |
| The bank checksum in 27 banks of the 0.179 client (header mode 0x20, not 0), and the header MD5 of two pre-release FSBs | `fmod/fsb` | From an FMOD Designer between 4.08 and 4.28, of which no copy was found. Tried without a match: MD5 and SHA-1 of the names, sample headers, file header and audio in some 900 combinations, and the name with every 32-bit number before or after it |
| The length of a file in a `.pkg` | `forkparticle/pkg` | Only the length padded to 32 is stored, so up to 31 zeros at the end cannot be told from data |
