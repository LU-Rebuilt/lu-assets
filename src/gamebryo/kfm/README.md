# KFM (Keyframe Manager) Format

**Extension:** `.kfm`
**Used by:** the LEGO Universe client's actor manager. A KFM ties an actor's .nif model to its animation sequences (in .kf files) and to the transitions between them.

## Version

Every LU file is **2.2.0.0b**, the highest version the client accepts. The client's
loader is NiKFMTool::LoadFile (legouniverse.exe 0x011a6188):

- the first line must start with `;Gamebryo KFM File Version `;
- versions above 2.2.0.0 are rejected;
- a trailing `b` selects the binary layout, which sub_011a4360 reads.

Older versions differ: C strings instead of length-prefixed strings, an extra path
prefix, an extra per-sequence string, and no default-transition block before 1.2.2.
lu-assets accepts and writes only 2.2.0.0b. `kfm_parse` rejects anything else with a
clear error, as well as non-KFM data and bytes after the last sequence group.

## Binary layout (2.2.0.0b)

Strings are a u32 length followed by that many characters (no terminator).

```
";Gamebryo KFM File Version 2.2.0.0b\n"   header line
u8     endian                           1 = little-endian (the only value accepted)
str    model_path                       actor .nif, backslashes, usually ".\"-prefixed
str    model_root                       name of the scene-graph root to animate
u32    default_sync_transition_type     transition type (below)
u32    default_non_sync_transition_type
f32    default_sync_transition_duration
f32    default_non_sync_transition_duration
u32    num_sequences
  u32    sequence id                    actor event code
  str    kf_filename
  u32    anim_index                     NiControllerSequence index inside the .kf
  u32    num_transitions
    u32    dest sequence id
    u32    type
    -- only when type is not 4 or 5 (the two "use the default" types):
    f32    duration
    u32    num_blend_pairs
      str    start text key
      str    target text key
    u32    num_chain_sequences
      u32    sequence id
      f32    duration
u32    num_sequence_groups
  u32    group id
  str    name
  u32    num_sequence_infos
    u32    sequence id
    i32    priority
    f32    weight
    f32    ease in time
    f32    ease out time
    u32    sync sequence id
```

Transition types are: 0 blend, 1 morph, 2 crossfade, 3 chain, 4 the file's default
sync transition, and 5 the file's default non-sync transition. 6 is Gamebryo's own mark for
"invalid" and has no place in a file. The client does not check the number when it loads: 6 and
above are read with the fields of 0 to 3, and then fit no case when the actor plays them.

## Corpus results

`tests/gamebryo/kfm_corpus_check` runs over all 949 distinct .kfm files in LU's client
history: all 949 parse and write back byte-identical, with 36,807 sequences, 17,084,210
transitions and 3 sequence groups. (An earlier copy of the history database also held
lup_ld_toytractor.kfm, a CHNK chunk file and not a KFM, which kfm_parse rejects; the
current database no longer has it.)

Transition types in use:

| Type | Count |
|---|---|
| 0 blend | 34,531 |
| 1 morph | 9,831 |
| 2 crossfade | 195,348 |
| 3 chain | 1,427 |
| 4 default sync | 2,420 |
| 5 default non-sync | 16,840,653 |

Every file's default sync transition is morph. The default non-sync transition is
crossfade in 947 files and blend in 2.

## References

- kfm.xml (github.com/niftools/kfmxml)
- Ghidra RE of legouniverse.exe (NiKFMTool::LoadFile 0x011a6188, binary reader 0x011a4360)
