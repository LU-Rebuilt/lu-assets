# FDP (FMOD Designer project) generation

**Output:** `.fdp`, the XML project file of FMOD Designer 4.32 (the Designer generation whose `fmod_designercl.exe` writes FEV version `0x00400000`, the version the LEGO Universe 1.10.64 client ships and loads).

`fdp_write(fev, options, report)` turns a FEV into a project that Designer 4.32.09 builds back into the same FEV. The acceptance test is byte identity: FEV → `fdp_write` → `fmod_designercl.exe -pc` → FEV must equal the original byte for byte.

Results:

- All 42 FEVs of the 1.10.64 client, including `music_global.fev` with its interactive music, and Designer's own `examples.fev` (music, reverbs, Channel Mix envelopes) build back byte-identical.
- With the audio decoded from the banks (audio-tools `fdp_export`), a full build of all 42 also writes every one of the 96 banks they use with sample headers identical to the originals: source lengths and loop regions are reconstructed by `fsb_source`, and waveforms of unused sound definitions (stale bank index, see `fsb_sample_built_from`) get placeholders. Only the re-encoded MPEG audio differs; the original banks are rebuilt byte-identically from their own samples instead (`fsb_write_samples`).
- The 1.11 pre-release RIFF FEVs (version `0x00450000`) were built with FMOD 4.36.04: 1.11 moved FMOD Ex from 4.32.06 to 4.36.04. Projects from this writer, built with Designer 4.36.04's `fmod_designercl.exe -pc -s 2`, give back 27 of the 31 RIFF FEVs byte-identical, including the two whose banks have no samples and `Dialog` with its 12 languages (`FdpWriteOptions::languages`, from the FEV's LANG chunk; the primary language is the index after the names). The other 4:
  - `Ambience`, `Interacts`, `Skills`: the originals' object counts (OBCT) are a few higher than their contents, so their projects held objects that are not in the FEV.
  - `Ambience_Ninjago`: same size, but its object counts name 4 more envelope points and 60 more bytes of envelope names than it contains, so its project held effect envelopes too that the build leaves out. One of their points, (0, 0.01), is in the shared point table 25 places before the first envelope in the file that uses it, which moves the point indices in between by one.
  Designer 4.44.64 writes the same version but gets only 21: it writes 0 as the checksum of a bank with no samples (`fmod_designercl.exe` 4.44.64, `FUN_0049a5c0` → `FUN_006dfe10`), and it differs in layer flags and pool sharing. The 11 FEV1 files of the pre-release (music front end and voice-over) build back byte-identical with 4.32.09.
- FEVs from older clients (versions `0x3a0000`–`0x3f0000`) and the pre-release RIFF files (via `fev_downgrade_to_v40`) build into `0x400000` FEVs with the same content. The exceptions are what Designer 4.32 cannot express; those are listed in the `FdpWriteReport`:
  - a 3D event's max distance below its min distance, which 4.32 refuses to build;
  - 3D flags without a relative or rolloff bit;
  - a sound-definition order that is not folder order;
  - bank sample indices, wherever the older Designer built a different set of samples or ordered them differently (see below).
- Across the 0.179.12 client, a pre-release client and the 1.11 pre-release RIFF files, 178 FEVs: every one builds, and every remaining difference is one of the reported cases above.
- Bank checksums are the MD5 of the bank's sample names, so they match whenever the bank's samples and their order do; they differ from an old FEV's only where that Designer computed them differently.

## How the mapping was found

Every FEV field is derived by Designer from some project setting. The mapping was established empirically with Designer itself:

1. **Single-setting builds.** Designer's `examples.fdp` was built repeatedly with `fmod_designercl.exe`, changing one XML setting per build, and the resulting FEVs were diffed field by field. That gives the FDP → FEV function for each setting (and shows which settings never reach the FEV).
2. **Round trips.** All 42 FEVs of the 1.10.64 client were turned into projects, built, and compared; every difference was traced to a setting and fixed.

## Notable mappings

| FEV | FDP |
|-----|-----|
| gains (event/category/sound-definition volume, cone outside volume, sound-definition volume randomization) | dB: gain = 10^(dB/20); the writer picks the shortest dB text that converts back to the exact stored float |
| event volume randomization | dB, stored as 1 − 10^(dB/20) |
| pitch and pitch randomization (event, category, sound definition) | octaves; stored as octaves / 4 |
| event 3D flags | `<mode>` x_2d 0x08 / x_3d 0x10; `<rolloff>` Logarithmic 0x100000, Linear 0x200000, Custom 0x4000000; `<headrelative>` World_relative 0x80000, Head_relative 0x40000; `<ignoregeometry>` Yes 0x40000000 |
| event flags | `<oneshot>` Yes 0x80000; `<pitch_randomization_units>` Semitones 0x40000000, Tones 0x80000000 (Octaves 0) |
| speaker levels l, r, c, lfe, lr, rr, ls, rs | `speaker_l`, `speaker_r`, `speaker_c`, `speaker_lfe`, `speaker_lb`, `speaker_rb`, `speaker_ls`, `speaker_rs` |
| sound-definition play mode | `<type>`: 0 `sequentialnoeventrestart`, 1 `random`, 2 `randomnorepeat`, 3 `sequential`, 4 `shuffle`, 5 `programmerselected`, 6 `shuffleglobal`, 7 `sequentialglobal` |
| sound-definition configs | one per distinct set of settings, numbered in sound-definition order (Designer shares identical ones) |
| sound instance loop word | `<loopmode>` in the low bits, `<autopitchparameter>` 1 = bit 0x200 |
| envelope target bits | `<dsp_name>`: Volume 0x8, Pitch 0x10, Pan 0x20, Time offset 0x40, Surround pan 0x80, 3D Speaker spread 0x100, Reverb Level 0x200, 3D Pan Level 0x400, Reverb Balance 0x800, Spawn Intensity 0x1000, Occlusion 0x2000, Channel Mix 0x30000 << 2k; a plugin effect's name is stored on its first envelope; bit 0x1 = `<mute>`, bit 0x4 always set |
| envelope parent index | `<parentname>` (the other parameters of one DSP effect, an Occlusion pair, a Channel Mix set) |
| envelope parameter index | `<controlparameter>` |
| envelope "enabled" word | `<mappingmethod>` |
| parameter flags | `<primary>` 0x1; `<loopmode>` 0 → 0x2, 1 → 0x4, 2 → 0x8; `<keyoffonsilence>` 0x40 |
| parameter envelope count | the number of the event's envelopes on that parameter **including ones disabled for PC** (`<_PC_enable>0`), which the build leaves out of the FEV; the writer adds disabled placeholder envelopes to keep the count |
| wavetable bank sample index | the waveform's place in its bank in file path order (byte order, `\` read as `/`; not the order of the bank's `<waveform>` list); files with identical audio share one sample; only waveforms of sound definitions some event uses are built |
| bank load mode | `<_PC_banktype>` Stream 0x80, DecompressedSample 0x100, Sample 0x200 |
| empty music data (one `comp` item, nothing in it) | `<_PC_buildinteractivemusic>No</_PC_buildinteractivemusic>` (Yes adds a default `sett`) |
| envelope `flags` high bits (Channel Mix channel, 0x30000 << 2k) | the envelope's `<flags>` |
| reverb definition | `<reverbdef>` with its `_PC_` settings (`_PC_environment`, `_PC_room` … `_PC_lf_reference`); the FEV's other reverb fields are constants Designer fills in |
| user properties | `<userproperty>`: `name`, `guid`, `description`, and `data_int` / `data_float` / `data_string` |

Settings that never reach the FEV (notes, colours, layer heights, mute/solo/lock state, speaker-pan UI, `pitch_units`, range units and spacing, `<percentagelocked>`, GUIDs of anything but events) get Designer's defaults or deterministic GUIDs.

## Bank sample indices

Designer 4.32 decides a bank's samples itself, so three things in an older Designer's FEV cannot be rebuilt as they are. `fdp_write` reports each one; all three only renumber the bank's samples, and the events play the same audio.

- **Order.** 4.32 numbers a bank's samples in file path order. Every bank of the 1.10.64 and 0.179.12 FEVs is in that order; one older FEV (`0x3a0000`) is not, and its rebuild is sorted.
- **Unused sound definitions.** 4.32 builds only the audio of sound definitions an event uses. Their waveforms are still in the FEV, with the bank index of some other sample. Older Designers built that audio too: such a FEV has a sample named after the file (an FSB sample name is the file name without extension, cut to 29 characters), which the rebuild drops.
- **Unplayed files.** A bank list can hold files no sound definition plays. Older Designers built those too; 4.32 does not (checked by adding files to a bank list and building), so FSB samples nothing refers to drop out.

Older FEVs keep no music file names (no `smpf`). The writer makes up a name that sorts where the file's sample sits: `<the named file before it, without extension>_sample_<index>.wav`, or `music\<bank>\sample_<index>.wav` when no named file comes first.

## Waveform paths

Waveform file names are written exactly as the FEV stores them, so the bank checksums (the MD5 of the bank's sample names) match. Some LU files use absolute paths on NetDevil's `Z:` source drive (`Z:\lwo\3_working\Audio\Source\...`); `fdp_export` puts that audio under `_drives/z/` and that folder has to be mapped to drive `Z:` when building.

Music files whose paths are UNC (`\\server\share\...`) go under `_unc/<server>/<share>/`; under Wine, link `_unc` as the prefix's `dosdevices/unc`.

## Interactive music (`<Composition>`)

`fdp_music_model(fev)` (`fdp_music.h`) reads the music chunk tree into the objects of Designer's `<Composition>`, and `fdp_write` writes them. The mapping was found the same way as the rest: single-setting builds of `examples.fdp`, then round trips of `examples.fev` and `music_global.fev`.

| FEV chunk | `<Composition>` |
|-----------|-----------------|
| `sett` volume, reverb | `<MusicSettings>` `<BaseVolume>`, `<BaseReverbLevel>` (linear) |
| `cues` > `entl` | `<CueRepository>` `<Cue ID>` + `<Name>` |
| `prms` > `prmd`, `entl` | `<ParameterRepository>` `<Parameter ID>` + `<Name>` (the start `<Value>` is not stored) |
| `lnk ` > `lnkd` link id, end segment, transition flags | `<ExtLink ID … EndSegmentID>`; flags: `<end>` 4, `<bar>` 2, `<beat>` 1, either the link's own `<TransitionType>` or, with `<UseDefaultTransitionType>`1, its start segment's |
| `lnk ` > `cond` | the link's `<Condition>` (empty: `<Condition/>`) |
| `lfsd` start segment, link ids | `StartSegmentID` of those links; the list is in `<Weight>` order, highest first |
| `cprm` u8 test, u8 negated, param, two float bit patterns | `<ParameterCondition>` `<Test>`, `<Negated>`, `<Parameter>`, `<FirstArgument>`, `<SecondArgument>` |
| `cms ` test, theme, cue | `<MusicStateCondition>` `<Test>`, `<TargetTheme>`, `<TargetCue>` |
| `tlnd` | `<TimelineRepository>` `<Timeline ID>` |
| `sgmd` id, theme, timeline, time signature, bpm, length, step sequence | `<Segment ID>` `<Theme>`, `<Timeline>`, `<TimeSignature>`, `<BeatsPerMinute>`, `<StepSequence>`; the length is not a setting: Designer rounds the segment's longest file to whole beats |
| `sgmd` > `smps` > `smph` mode, `smp` (bank, FSB sample) per file | `<SamplePlayMode>`, and one `<Filename>` per file; the files also go into their bank's waveform list |
| `smpf` > `str` (all music file names, sorted), `smpm` (segment, file #, name index) | which name each segment file has |
| `thm ` > `thmd` | `<Theme ID>` `<StartMode>`, `<TransitionStyle>`, `<SyncStyle>`, `<Timeout>`, `<CrossfadeLength>`, `<StopSegments>` (left out when empty), and the start segments in `<Weight>` order |
| `thm ` > `cond` (one per start segment) | each `<StartSegment>`'s `<Condition>` |
| `scnd` (cue, theme) pairs | `<Scene ID>` `<CueSheet>` "cue, theme, cue, theme, …" |

Not stored in a FEV, and generated:
- segment names: the file a segment plays ("Race-Lp_1-132"), its first one and "(+N)" when it plays more; "segment 414" when it plays none; the id is added when a theme has the same name twice;
- theme names: the cue that plays the theme ("GF_Race-Track2"), its first one and "(+N)" when more do; "theme 22" when none does;
- timeline names ("timeline 3");
- notes;
- parameter start values (0);
- weights (0, −1, −2, … in stored order);
- factory UIDs (largest id + 1);
- editor positions: a theme's segments run left to right along their links, from its start segments, with a row for each further branch; themes in rows;
- the `<SharedFile>` length cache, which Designer rebuilds from the files.

With `fdp_export --silent-audio`, a music placeholder is as long as the shortest segment that plays it (`fdp_music_files`), which gives each segment its stored length back.
