# NDAudio tables (NDAudioMixer.dat, NDAudioMetaEvents.dat)

**Files:** `res/audio/NDAudio/NDAudioMixer.dat`, `res/audio/NDAudio/NDAudioMetaEvents.dat`
**Used by:** the client's NDAudio layer (NetDevil's wrapper over FMOD Ex), at startup.

Both are plain little-endian binary: no compression, no encryption. A `u32` version (1 in
every known file) is followed by count-prefixed arrays of fixed-width records. Text fields
are NUL-terminated `char` arrays of fixed width (128 for names, 39 for GUIDs). The tool
that wrote the files did not clear these arrays first, so bytes after the terminator are
often leftover garbage. `NdFixedString::raw` keeps those bytes so a round trip is exact.

Layouts come from the 1.10.64 client's readers in `legouniverse.exe`:

| What | Address |
|------|---------|
| mixer file load | `0x006359c0` |
| category read | `0x00638d60` |
| effect list | `0x00639320` |
| effect factory | `0x00639200` |
| program read | `0x00638b50` |
| meta event read | `0x00634ed0` |
| meta event set read | `0x00635180` |

## NDAudioMixer.dat

```
u32 version
u32 category_count
category[category_count]:
  char name[128]            FMOD event category path, e.g. "master/SFX/UI"
  u32  effect_count
  effect[effect_count]:
    u32 type
    u32 keyframe_count
    keyframe[keyframe_count]:
      u32 program_id
      f32 value[n(type)]
u32 program_count
program[program_count]:
  char name[128]
  u32 id
  u32 priority
  f32 fade_in
  f32 fade_out
  f32 duration
```

A **mixer program** is a named mix snapshot that game code switches on and off. It is
selected in four places:

- the `activateMixerProgram` / `deactivateMixerProgram` script calls;
- the `NDAudioMixerProgram` LDF key;
- the `programName` attribute of zone `.aud` files (in the 1.11 data, the Fire Temple
  scenes use the `Reverb_Cave*` programs);
- client code, for Death, Celebration and similar.

Each category effect gives, for each program it cares about, the value the effect takes
while that program is in charge.

| type | effect | values |
|------|--------|--------|
| 0 | category volume | dB, clamped to [-80, 0] and applied as 10^(dB/20) × the category volume |
| 1 | category pitch | semitones, clamped to [-48, 48] and applied as 2^(st/12) |
| 2 | `FMOD_DSP_TYPE_LOWPASS_SIMPLE` on the category | cutoff Hz |
| 3 | `FMOD_DSP_TYPE_HIGHPASS` | cutoff Hz, resonance |
| 4 | `FMOD_DSP_TYPE_SFXREVERB` | 14 values, see below |

The DSP types are those `CNDAudioCorePC::CreateDSPByType` (`0x0062ee40`) passes to FMOD.

**SFX reverb values.** The 14 values set SFXREVERB parameters 0, 1, 2 and 4–14;
parameter 3, RoomRolloffFactor, is never set. In file order:

1. DryLevel
2. Room
3. RoomHF
4. DecayTime
5. DecayHFRatio
6. ReflectionsLevel
7. ReflectionsDelay
8. ReverbLevel
9. ReverbDelay
10. Diffusion
11. Density
12. HFReference
13. RoomLF
14. LFReference

The level values (DryLevel, Room, RoomHF, ReflectionsLevel, ReverbLevel, RoomLF) are
stored in dB. The client multiplies them by 100 to get the millibels FMOD takes
(`0x0063a560`).

**Program fields.**

- `id` is the number keyframes refer to. The shipped files start at 2.
- `priority` and the two fades decide how a program change sounds (`0x0063ad20`). If the
  incoming program has the higher priority, the change takes the incoming program's
  `fade_in`. Otherwise it takes the outgoing program's `fade_out`. Both are in seconds.
- `duration` is how many seconds the program stays on before it turns itself off. A
  negative value (-1 in the files) means it stays on until it is turned off.

## NDAudioMetaEvents.dat

```
u32 version
u32 meta_event_count
char meta_event[meta_event_count][128]
u32 set_count
set[set_count]:
  char name[128]            e.g. "Footstep_Grass", "Pet_Cat", "Weapon_Sword_Generic"
  u32  entry_count
  entry[entry_count]:
    char meta_event[128]    one of the names above
    char event_guid[39]     FMOD event GUID as text: "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}"
```

A **meta event** is an abstract sound, such as "Footstep" or "Pet_Approval", that game
code plays on an object. The object's **meta event set** (the `AudioMetaEventSet`,
`FootstepNDAudioMetaEventSetName` and `audioEquipMetaEventSet` settings) maps it to a
concrete FMOD event by GUID. An all-zero GUID means the set has no sound for that meta
event.

## Coverage

All 19 distinct copies in the client history corpus parse to exactly the end of the file
and write back byte-identical. They range from 0.179.12 through the 1.11 data. Effect
types 0, 2 and 4 occur in the data; types 1 and 3 do not, and their layouts come from the
client's code alone.

`audio-tools/ndaudio_dump` lists either file in readable form, checks it against a folder
of FEVs, and converts it to and from JSON.
