# FEV (FMOD Event) Format

**Extension:** `.fev`
**Used by:** The LEGO Universe client (42 files in audio/) to define FMOD sound events, categories, parameters, and music data

## Overview

FEV files are the FMOD Designer event project binary format. They contain a complete audio event hierarchy: banks, event categories, event groups, events (simple and complex), layers, sound instances, effect envelopes, parameters, sound definitions, waveform references, reverb definitions, and music data.

Two container formats exist, both round-tripped byte-for-byte by `fev_parse()`/`fev_write()`:

- **FEV1** (magic `"FEV1"`): flat binary, inline strings, version `0x00400000`. All 42 files in the shipped client's `audio/` tree are this variant.
- **RIFF-wrapped** (magic `"RIFF"`, form `"FEV "`): a RIFF chunk container, FMT version `0x00450000`, written by FMOD Designer 4.36 and later. The 1.11 files come from FMOD 4.36.04. Used by a leaked pre-release client dump (31 real files). See "RIFF-wrapped FEV" below.

`fev_parse()` dispatches on the leading magic and sets `FevFile::is_riff`; `fev_write()` re-emits the same container the file came from. Both directions are byte-perfect for their own origin: 42/42 FEV1 + 31/31 RIFF verified against real files, plus the 11 FEV1 files that also ship in the pre-release dump.

Two music-data structures were corrected while building the writer (both had desynced the reader on `music_global.fev`, silently corrupting its music data):

- **`cond` is a container, not an empty leaf.** It wraps zero or more nested condition items (`cprm`/`cms`). An empty `cond` is just an 8-byte item (length + tag); a non-empty one holds a `[length][cprm|cms]` sub-item. Treating it as an empty leaf left the nested item's length prefix to be misread as a garbage chunk tag.
- **`smpm` (sample map) is a `u32` count followed by count × three `u32` entries**, not a single `u32`. Each entry is (segment id, file number within the segment, index into the `str` list of music file names). Modeling it as one `u32` desynced the chunk loop on any file with a populated sample map.
- **Music fields identified** (FMOD 4.44 loaders in `fmod_eventplayer.exe`, confirmed with single-setting Designer 4.32 builds):
  - `sgmd` is segment id, theme id, timeline id (0x350000 and up), beats per bar, beat value, bpm, length in seconds, step sequence (u32), then the nested `smps`. The second and seventh fields had been read as "segment length" and "tempo", and the step sequence as four "sync beat" bytes.
  - `lnkd` is link id, end segment id, then (0x3b0000 and up) a u32 of transition flags: 4 at segment end, 2 on bar, 1 on beat. The first field had been read as a start segment; a link's start segment is the `lfsd` that lists it.
  - `cprm` begins with a u8 test and a u8 negated flag, which had been read as one u16.
  - A chunk type the runtime does not know now fails the music parse (keeping the data verbatim in `FevMusicData::unparsed`) instead of being skipped.

## Binary Layout

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       magic — 0x31564546 ("FEV1")
0x04    4     u32       version — 0x00400000
0x08    8     u32[2]    name pool sizes (memory to reserve, see fev_types.h)

--- Manifest ---
+0x00   4     u32       manifest_count
  Per entry (manifest_count times):
  +0x00  4    u32       type (FevManifestType enum, 0x00-0x20)
  +0x04  4    u32       value — object counts and name pool sizes

--- Project Name ---
  u32-prefixed string

--- Banks ---
  Per bank:
  +0x00  4    u32       load_mode (0x80=stream, 0x100=decompress, 0x200=load)
  +0x04  4    s32       max_streams
  +0x08  8    u32[2]    fsb_checksum — the paired FSB's bank checksum: the MD5 of its sample
                        names, first 8 bytes (fsb_bank_checksum; fmod/fsb/README.md)
  +0x10  var  u32+str   name

--- Event Categories (recursive tree) ---
  Per category:
  +0x00  var  u32+str   name
  +var   4    f32       volume (linear, 1.0 = unity)
  +var   4    f32       pitch
  +var   4    s32       max_streams
  +var   4    u32       max_playback_behavior (0-4)
  +var   4    u32       subcategory_count
  ... subcategories (recursive)

--- Event Groups (recursive tree) ---
  Per group:
  +0x00  var  u32+str   name
  +var   var  u32+props user_properties
  +var   var            subgroups (recursive)
  +var   var            events

--- Events ---
  Per event:
  +0x00  4    u32       event_type (8=complex, 16=simple)
  +var   var  u32+str   name
  +var   16   u8[16]    guid
  +var   4    f32       volume (linear)
  +var   4    f32       pitch
  +var   4    f32       pitch_randomization
  +var   4    f32       volume_randomization
  +var   2    u16       priority
  +var   2    u16       max_instances
  +var   4    u32       max_playbacks
  +var   4    u32       steal_priority
  +var   4    u32       3d_flags (FMOD_MODE bitfield)
  +var   8    f32[2]    3d_min/max_distance
  +var   4    u32       event_flags
  +var   32   f32[8]    speaker_levels (L,R,C,LFE,LR,RR,LS,RS)
  +var   12   f32[3]    3d_cone (inside_angle, outside_angle, outside_volume)
  +var   4    u32       max_playbacks_behavior (1-5, 1-based)
  +var   ...            doppler, reverb, spread, fade, spawn, pan, layers, params...
```

### Manifest Types (selection)

```
Type  ID    Description
----  --    -----------
0x01        Bank count
0x02        Event category count
0x03        Event group count
0x0A        Simple event count
0x0B        Complex event count
0x11        Sound definition count
0x12        Sustain point count, over all event parameters
0x13        Project name size
```

## RIFF-wrapped FEV (version 0x00450000)

FMOD Designer 4.36 and later write FEV version `0x00450000` as a RIFF container (1.11 used FMOD 4.36.04; Designer 4.44.64 writes the same version). It is **not** a different format: the FMOD 4.44 runtime reads FEV1 bodies and RIFF `LGCY` chunks with one loader (EventSystemI, `fmod_eventplayer.exe` 4.44.64 @ `004f7290`) that gates fields on the version. The two containers differ only in where the header lives and in the fields that loader gates between 1.10.64's `0x00400000` and `0x00450000`.

### Container

```
RIFF "FEV " {
  FMT   — u32 version
  LIST "PROJ" {
    OBCT — manifest: count + (type, value) pairs, as in FEV1
    PROP — project name (u32-length-prefixed string)
    LGCY — two name-pool sizes, then the FEV1 body that follows the manifest
    EPRP — envelope-point table: count + count x (position f32, value f32, curve u32)
    STRR — string table: count + offsets[count] + NUL-terminated pool
    LANG — language list: count + count u32-prefixed names, padded
  }
}
```

Chunks are word-aligned (an odd-sized payload gets one pad byte not counted in its size).

### Version gates between 0x00400000 and 0x00450000

| From | Field | Change |
|------|-------|--------|
| 0x410000 | event-group, event, parameter, sound-definition names | u32 index into STRR instead of an inline string |
| 0x410000 | envelope points | u32 indices into EPRP instead of inline (position, value, curve) records |
| 0x410000 | wavetable bank | u32 index into the bank list instead of the bank name |
| 0x410000 | banks | a language count after the bank count; per bank, per language: checksum (8 bytes) + u32 STRR index of what is appended to the bank's file name for that language (0, nothing, in every file) |
| 0x410000 | sound-definition play mode | stored as a packed playlist word (`fev_play_mode_to_v41`) |
| 0x440000 | event | `position_randomization_min` (u32) before the position randomization |
| 0x440000 | sound-definition config | `position_randomization_min` (f32) before the position randomization |
| 0x450000 | event | `auto_distance_filtering` (u32) and `distance_filter_centre_freq` (f32) before `event_flags` |

Everything else, including the envelope header (name, DSP index, flags, flags2, mapping, enabled), categories, sound instances, layers, parameters, reverbs and music data, is identical. `fev_parse` decodes every field and throws if LGCY is not consumed exactly; `fev_write` rebuilds every chunk from the model. All 31 RIFF files of the pre-release dump and all 42 FEV1 files of 1.10.64 round-trip byte-for-byte through the model.

### Downgrading to 1.10.64

`fev_downgrade_to_v40` (`fev_convert.h`) turns a `0x00410000`-`0x00450000` file into a `0x00400000` FEV1 that 1.10.64's FMOD Ex 4.32.06 loads. It resolves STRR names, EPRP points and bank indices, maps the play mode back, picks one language's bank checksums, and recomputes the header name-pool sizes and manifest entries `0x1a`/`0x1f` the way Designer 4.32 does (`Project::writeBinary`, `fmod_designercl.exe` 4.32.09 @ `0044f32b`). Settings `0x00400000` has no field for (the 4.44 play modes, the global play modes of music segments from Designer 4.35, position randomization minimums, auto distance filtering, per-language checksum differences) make it throw unless `allow_lossy` is set, in which case each is listed in the report.

Verified: Designer 4.44.64 and Designer 4.32.09 builds of the same project (the Designer `examples` project) differ as RIFF/FEV1; downgrading the 4.44 build gives a file byte-identical to the 4.32 build. Of the 31 RIFF files of the pre-release dump, 30 downgrade with nothing lost. `Music_Global` needs `allow_lossy`: its segments 394 and 406 play "Shuffled (global)", which FMOD 4.32 does not know and leaves silent, and become "Shuffled". All 31 load in the 1.10.64 client's own `fmod_event.dll`/`fmodex.dll` (4.32.06, run under Wine), and every one of their 3,107 events instantiates with its sample data from the dump's FSBs.

## Creating and moving objects

`fev_edit.h` creates, deletes, moves and renames events, layers, parameters, sounds, effects, sound definitions, categories and bank entries, and `fev_finish_edit` then brings the counts, name pool sizes, shared settings and (RIFF) string and point tables in line. How Designer lays out a file, read off the 84 `.fev` files of 1.10.64 and the 1.11 pre-release:

- Sound definitions are in folder order: a folder's folders by name (byte order), then its own definitions, oldest first. Only `emotes.fev` has its folders in another order.
- Sound definition settings are stored once for each distinct set, numbered in the order of first use.
- An event with one sound over its whole length and no parameter, curve or user property is stored as a simple one.
- The two floats after a sound's volume are how much of it fades in and out against the sounds it overlaps with, as a share of its length (-1: not at all, 0 in simple events). They follow from the places of the sounds, computed in double precision from the 6-digit numbers of the project; that gives every stored value to the bit.
- The manifest counts what is in the file. Four 1.11 files count some more: things that are switched off. RIFF files count Designer's name of every envelope in `0x1A` and nothing in `0x1F`, and their name pool sizes leave the names out.

**Effects.** `fev_effect_types()` lists all that FMOD 4.32 has for a layer, with the unit and range of each curve. Every curve is an envelope of its own; its values go from 0 to 1 over the range. Mapping 1 makes them equal steps of octaves, but only for the cutoff and center frequencies and the HF reference. Time offset goes from 0 to 60 seconds in a curve of its own, slow at first; Spawn Intensity from 0 to 4 times. Of the two curves of Reverb Balance the first is the level into the reverb and the second that of the sound itself, whatever Designer calls them. Three kinds are told apart by different fields:

| Effect | The file has |
|---|---|
| Built into the event system: Volume, Pitch, Pan, Reverb Level and so on | A bit in `envelope_flags`, no name. `dsp_effect_index` numbers the curves of one effect |
| FMOD's units: echo, flange, distortion and so on | The unit's name on the first envelope. `dsp_effect_index` is the unit's parameter |
| Channel Mix, Speaker Level | The name too, and per envelope the channels as bits from `0x10000` in `envelope_flags`, or the speakers as bits from `0x100` in `envelope_flags2` |

Designer leaves Pan out of the file when an event is 3D, and 3D Pan Level, 3D Speaker spread and Occlusion when it is 2D.

**Waveforms without a file.** An oscillator is a tone that FMOD makes: a shape and a frequency. A programmer sound comes from the game while it runs, and the file only says that there is one. An event with such a sound is never stored as a simple one.

**Reverb definitions** are in the order of the project. Designer 4.32 has no settings for the environment's size and diffusion, echo, modulation, air absorption and flags, and always writes the same values. It writes 0 for the room rolloff, whatever the project has.

A project with every effect, oscillator, programmer sound and reverb preset, made with these functions, is the same file byte for byte as Designer 4.32's build of its `.fdp`.

The test `RealFevEdit` takes every project apart and builds it again from new objects with the same settings: all 12,601 events and 10,821 sound definitions come out byte for byte.

## How the client finds events

By GUID only. When it starts, it loads a fixed list of `.fev` files (all of `NDAudio`, but only the audio language's `VO.fev`) and keeps a table from GUID to event. An event can be renamed and moved as long as its GUID stays the same. A `.fev` that is not on the list is never loaded.

One mistake in one file turns off all of the game's audio: an event directly in the category `master`, two events with the same GUID in any of the loaded files, or a listed file that is missing or broken. `fev_game_check` finds these. It finds nothing in the 42 files of 1.10.64 and the 42 of the 1.11 pre-release: 238 GUIDs are repeated there, but only between the `VO.fev` files of different languages.

`fev_guid_text` writes a GUID as the client's database has it. Of the 501 GUIDs in `BehaviorEffect` of 1.10.64, 484 are those of events.

Unlike events, categories, music cues and event parameters are found by name. Upper and lower case count for categories and cues.

## Version

LU client FEV1 files use version `0x00400000` (stored at offset 0x04). The version field controls which fields are present during deserialization:

| Version threshold | Feature |
|-------------------|---------|
| >= 0x001A0000 | Envelope `enabled` field present |
| >= 0x00260000 | Envelope DSP target type bitfield present |
| >= 0x002E0000 | `sound_def_names_pool_size` field present (header bytes 8-11) |
| >= 0x00320000 | `waveform_names_pool_size` field present (header bytes 12-15) |
| >= 0x00390000 | Extended envelope flags present |

LU's version (0x00400000) exceeds all known thresholds, so all conditional fields are present.

## Key Details

- Little-endian byte order
- Magic: `0x31564546` ("FEV1"); version: `0x00400000`
- Also accepts RIFF-wrapped FEV (magic `0x46464952`)
- Events are either simple (single layer) or complex (multiple layers with parameters)
- Effect envelopes control DSP properties (volume, pitch, pan) over parameter ranges
- FSB bank checksums in the FEV match the paired FSB file's by construction (both are the MD5 of the same sample names; the runtime does not compare them)
- Waveform file names come in three forms: relative to `Audio/Source`, `../../source/...` relative to the project, and absolute `Z:\lwo\3_working\Audio\Source\...`; `fev_source_path` gives the path below `Audio/Source` for all three
- Category volume is linear (1.0 = 0 dB); event volume is also linear
- 3D flags use FMOD_MODE bitfield encoding

## References

- lcdr/lu_formats fev.ksy (github.com/lcdr/lu_formats) — complete FEV binary spec
- FMOD Designer 4.44.64 documentation
- Ghidra RE of fmod_event.dll
