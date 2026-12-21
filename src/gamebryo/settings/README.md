# Settings (Gamebryo Animation Tool project file)

**Extension:** `.settings`
**Written by:** the Gamebryo Animation Tool, next to an actor's `.kfm` (`<kfm base name>.settings`)
**Read by:** the Animation Tool only. The game client has no reader for it.

## Overview

The Animation Tool keeps its own project state for an actor in this file: how the
actor's sequences and sequence groups are sorted into folders in its project tree,
keyboard bindings for the interactive preview, a few view settings, and its PhysX
preview settings. The animation data itself (sequence IDs, `.kf` files, transitions,
groups) is in the `.kfm`. Gamebryo's Controller Extractor plugin treats the file as one
of the KFM's companion files (`.kfm`, `.set`, `.map`, `.settings`, `_Anim.h`) and
deletes it together with them when it re-exports an actor.

The layout below comes from the Animation Tool's C# source in the Gamebryo 2.6 SDK
(`ProjectData._Save` / `_Load`, `ProjectTreeNode.Write` / `Read`). Every LU file
parses with it, with no bytes left over except the stale tails described below.

## Encoding

The tool writes with .NET's `BinaryWriter`, little-endian:

- **string**: a 7-bit-encoded length (one byte below 128, more bytes for longer
  strings), then that many UTF-8 bytes. No LU string is longer than 127 bytes.
- **bool**: one byte. **int32/uint32**: 4 bytes. **int64**: 8 bytes. **double**: 8 bytes.

The tool holds its settings as `float` and widens them to `double` when saving, so
every double in a file is exactly a float value.

## Layout (version 2.2.2 and later)

```
string  version              "2.3.0" or "2.2.2" (the tool's Gamebryo version)
int32   up_axis              0 = Z up, 1 = Y up
string  background_filename  "" = the tool's default background
double  background_height
uint32  idle_sequence_id     0xFFFFFFFF = none chosen
string  image_subfolder
node    sequence folder root          type 1, text "Sequences"
node    sequence group folder root    type 4, text "Sequence Groups"
int32   binding count
  int32   sequence_id
  bool    sync
  int64   key code                    System.Windows.Forms.Keys; 0 = none
  string  key text
  string  modifier text
int32   group binding count
  int32   group_id
  (a binding table as above: count + bindings)
-- written only when the tool ran with PhysX present:
bool    debug_enabled
double  debug_scale
double  timestep
double  gravity_x, gravity_y, gravity_z
double  ground_friction
double  ground_bounce
double  force_power
int32   physical sequence count
  uint32  sequence_id
double  force_exponent
```

A **node** is `int32 type`, `string text`, then:

| Type | Name | Followed by |
|---|---|---|
| 0 | CharacterModelRoot | nothing |
| 1 | SequenceFolderRoot | int32 child count, children |
| 2 | SequenceFolder | int32 child count, children |
| 3 | Sequence | uint32 sequence ID |
| 4 | SequenceGroupFolderRoot | int32 child count, children |
| 5 | SequenceGroupFolder | int32 child count, children |
| 6 | SequenceGroup | uint32 group ID |
| 7-10 | overview / preview roots | nothing |

Only the two roots (types 1 and 4) and their subtrees are saved. A folder's text is
its name; a sequence or group node's text is the name the tool showed when it saved,
and the tool replaces it with the name from the `.kfm` on load.

Older versions differ (the tool's loader handles them): before 2.2.1 four more doubles
follow `background_height` (animation rate and background colour), 2.2.1 lacks
`idle_sequence_id` and `image_subfolder`, 2.2 has transition colours, and 2.0 and older
have no group binding table. LU has none of these; lu-assets reads and writes 2.2.2 and
later only.

## Stale tails

The tool opens the file with `File.OpenWrite`, which does not truncate. When a save is
shorter than the file already on disk, the end of the older file stays behind it. The
reader keeps those bytes in `SettingsFile::stale_tail` so the file writes back byte for
byte; clear it to get the file a truncating save would have written.

The tool, when it runs with PhysX, reads a physics block from whatever follows the
group bindings, stale or not. lu-assets does the same: it takes a physics block when a
complete one fits, and puts the rest in `stale_tail`. So a stale tail that is long
enough is read as a physics block, exactly as the tool would read it. Two files look
like this: their "physics" values are the default block shifted by 40 bytes (friction
1.0, bounce 0.01).

Several files prove the stale-tail reading: a later version of `mech_gonk.settings`,
`mf_mythirian.settings`, `dragon_test_object1.settings` and `celebrate_newitem.settings`
has the same length as an earlier one, and the bytes after its own data are exactly the
earlier version's bytes at the same offsets.

## Corpus results

`tests/gamebryo/settings_corpus_check` over the 670 distinct `.settings` files in LU's
client history: all 670 parse and write back byte-identical, and each still parses to
the same fields after its stale tail is removed.

- Versions: 653 are 2.3.0, 17 are 2.2.2.
- `up_axis`: 630 Y up, 40 Z up.
- `background_filename` and `image_subfolder` are empty in every file.
- `background_height` is 0 in 565 files and between -14.93 and 13.30 in the other 105.
- `idle_sequence_id` is unset in 606 files, one of the file's own sequences in 49, and
  another ID in 15 (an ID the tool kept from a different actor).
- Project tree: 29,429 sequence nodes, 1,613 sequence folders and one sequence group
  node (`Lookat_01`, in one file shipped as both `mf_main_low_hardware.settings` and
  `mf_main_low_software.settings`).
- Every file has exactly one binding per sequence in its tree (29,429 in all), and none
  sets `sync`, a key code or a key/modifier text. One file has a group binding table
  (the `Lookat_01` group, 5 bindings).
- Each of the 651 files with a `.kfm` beside it lists the same sequence IDs as that
  `.kfm`, and the same group IDs.
- 397 files have a physics block, none with physical sequences. 59 files have a stale
  tail; in 27 of them no physics block precedes it.

Physics values in the 365 files whose physics block is the last thing in the file:

| Files | debug | scale | step | gravity | friction | bounce | force | exponent |
|---|---|---|---|---|---|---|---|---|
| 259 | 0 | 1 | 0.01 | (0, 0, -9.8) | 0.3 | 0.3 | 1 | 1 |
| 96 | 0 | 0 | 0 | (0, 0, -9.8) | 0.3 | 0.3 | 1 | 1 |
| 4 | 0 | 0 | 0 | (0, 0, 0) | 0 | 0 | 0 | 0 |
| 2 | 0 | 0 | 0 | (0, 0, 0) | 1 | 0.01 | -0 | -0 |
| 1 | 0 | 0 | 0 | (0, 0, 0) | 0.3 | 0.3 | 1 | 1 |
| 1 | 1 | 0 | 0 | (0, 0, -9.8) | 0.3 | 0.3 | 1 | 1 |
| 1 | 1 | 0 | 0 | (0, 0, 0) | 0 | 0 | 0 | 0 |
| 1 | 1 | 1 | 0 | (-0, 0, 0) | 0 | 0 | 1 | 1 |

The first row is the 2.6 tool's defaults (debug scale 1, timestep 0.01, gravity
-9.8 on Z, friction 0.3, bounce 0.3, force power 1, force exponent 1). The tool's
source does not say why 96 files have a zero debug scale and timestep. The rows with
zeros at the start and shifted values look like stale bytes that the tool also
reads as physics.

## References

- Gamebryo 2.6 SDK, Animation Tool source: `ProjectData.cs` (`_Save`, `_Load`,
  `_SavePhysics`, `_LoadPhysics`, the SeqInputInfo tables) and `ProjectTreeNode.cs`
  (`NodeType`, `Write`, `Read`)
- Gamebryo 2.3 SDK, `NiControllerExtractorPlugin.cpp` (the KFM companion files)
