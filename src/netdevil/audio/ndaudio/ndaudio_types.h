#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

// NDAudio data files: res/audio/NDAudio/NDAudioMixer.dat and NDAudioMetaEvents.dat.
//
// These are the client's own audio tables, read by NetDevil's NDAudio layer on top of
// FMOD Ex. Both are plain little-endian binary (no compression, no obfuscation): a u32
// version (always 1) followed by count-prefixed arrays of fixed-width records. Names are
// NUL-terminated char arrays of a fixed width; the tool that wrote the files did not
// clear the array first, so the bytes after the terminator are often leftover garbage.
// NdFixedString keeps them so a parse/write round trip is byte-identical.
//
// Layouts were taken from the 1.10.64 client's readers (legouniverse.exe):
//   NDAudioMixer.dat       mixer load 0x006359c0, category read 0x00638d60,
//                          effect list 0x00639320, effect factory 0x00639200,
//                          program read 0x00638b50
//   NDAudioMetaEvents.dat  meta event read 0x00634ed0, meta event set read 0x00635180
// and checked against every copy in the client corpus (19 distinct files, 0.179.12
// through the 1.11 data): each parses to exactly the end of the file and writes back
// byte-identical.

struct NdAudioError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Width of the name fields (char[128]) and of the GUID text field (char[39]: "{8-4-4-4-12}"
// plus the terminator) as the client reads them.
inline constexpr size_t kNdAudioNameSize = 128;
inline constexpr size_t kNdAudioGuidSize = 39;

// A fixed-width NUL-terminated char field.
struct NdFixedString {
    // The text up to the first NUL.
    std::string value;
    // The field's bytes exactly as read (kNdAudioNameSize or kNdAudioGuidSize long).
    // The writer emits these while they still hold `value`; once `value` is changed
    // (or for a field built in code, with raw empty), it writes `value` padded with zeros.
    // Raw bytes of any other length are an error.
    std::vector<uint8_t> raw;

    NdFixedString() = default;
    NdFixedString(std::string v) : value(std::move(v)) {}
};

// ---- NDAudioMixer.dat ----
//
//   u32 version                          (1)
//   u32 category_count
//   category[category_count]:
//     char name[128]                     FMOD event category path, e.g. "master/SFX/UI"
//     u32 effect_count
//     effect[effect_count]:
//       u32 type                         NdMixerEffectType
//       u32 keyframe_count
//       keyframe[keyframe_count]:
//         u32 program_id                 NdMixerProgram::id this value applies under
//         f32 value[param_count(type)]
//   u32 program_count
//   program[program_count]:
//     char name[128]
//     u32 id, u32 priority, f32 fade_in, f32 fade_out, f32 duration
//
// A "mixer program" is a named mix snapshot that game code turns on and off (the
// activateMixerProgram / deactivateMixerProgram script calls, the NDAudioMixerProgram
// LDF key, and the programName attribute of zone .aud files). Each category effect lists,
// per program, the value the effect takes while that program is the one in charge.

// What a category effect does. Values are the client's effect factory switch
// (0x00639200); the FMOD DSP types are those passed to System::createDSPByType by
// CNDAudioCorePC::CreateDSPByType (0x0062ee40).
enum class NdMixerEffectType : uint32_t {
    // Category volume. One value: gain in dB, clamped to [-80, 0], applied as
    // 10^(dB/20) times the category's base volume.
    VOLUME = 0,
    // Category pitch. One value: semitones, clamped to [-48, 48], applied as 2^(st/12).
    PITCH = 1,
    // FMOD_DSP_TYPE_LOWPASS_SIMPLE (19) on the category. One value: cutoff in Hz.
    LOWPASS_SIMPLE = 2,
    // FMOD_DSP_TYPE_HIGHPASS (5). Two values: cutoff in Hz, resonance.
    HIGHPASS = 3,
    // FMOD_DSP_TYPE_SFXREVERB (18). Fourteen values; see NdSfxReverbParam.
    SFX_REVERB = 4,
};

// The number of floats in each keyframe of an effect of this type (1, 1, 1, 2, 14).
// Throws NdAudioError for a type the client does not know.
uint32_t ndmixer_effect_param_count(NdMixerEffectType type);

// The 14 values of an SFX_REVERB keyframe, in file order. The client sets them as FMOD
// SFXREVERB DSP parameters 0,1,2,4..14 (it never sets parameter 3, RoomRolloffFactor).
// The level values are stored in dB; the client multiplies them by 100 into the
// millibels FMOD takes (0x0063a560).
enum class NdSfxReverbParam : uint32_t {
    DRY_LEVEL_DB = 0,        // DSP param 0, x100
    ROOM_DB = 1,             // DSP param 1, x100
    ROOM_HF_DB = 2,          // DSP param 2, x100
    DECAY_TIME = 3,          // DSP param 4, seconds
    DECAY_HF_RATIO = 4,      // DSP param 5
    REFLECTIONS_LEVEL_DB = 5,// DSP param 6, x100
    REFLECTIONS_DELAY = 6,   // DSP param 7, seconds
    REVERB_LEVEL_DB = 7,     // DSP param 8, x100
    REVERB_DELAY = 8,        // DSP param 9, seconds
    DIFFUSION = 9,           // DSP param 10, percent
    DENSITY = 10,            // DSP param 11, percent
    HF_REFERENCE = 11,       // DSP param 12, Hz
    ROOM_LF_DB = 12,         // DSP param 13, x100
    LF_REFERENCE = 13,       // DSP param 14, Hz
};

struct NdMixerKeyframe {
    uint32_t program_id = 0;
    std::vector<float> values;  // ndmixer_effect_param_count(type) entries
};

struct NdMixerEffect {
    NdMixerEffectType type = NdMixerEffectType::VOLUME;
    std::vector<NdMixerKeyframe> keyframes;
};

struct NdMixerCategory {
    NdFixedString name;
    std::vector<NdMixerEffect> effects;
};

struct NdMixerProgram {
    NdFixedString name;
    // Referenced by NdMixerKeyframe::program_id. The shipped files number programs from 2.
    uint32_t id = 0;
    // When programs are switched, the client compares the two programs' priorities
    // (0x0063ad20): a higher-priority program coming in fades in over its own fade_in;
    // otherwise the change uses the outgoing program's fade_out.
    uint32_t priority = 0;
    float fade_in = 0.0f;   // seconds
    float fade_out = 0.0f;  // seconds
    // Seconds the program stays on before it turns itself off; negative = until turned
    // off (the shipped files use -1). Counted down in 0x00638a20.
    float duration = -1.0f;
};

struct NdMixerFile {
    uint32_t version = 1;
    std::vector<NdMixerCategory> categories;
    std::vector<NdMixerProgram> programs;
};

// ---- NDAudioMetaEvents.dat ----
//
//   u32 version                          (1)
//   u32 meta_event_count
//   char meta_event[meta_event_count][128]
//   u32 set_count
//   set[set_count]:
//     char name[128]                     e.g. "Footstep_Grass", "Pet_Cat"
//     u32 entry_count
//     entry[entry_count]:
//       char meta_event[128]             one of the names above
//       char event_guid[39]              FMOD event GUID as text, "{xxxxxxxx-...}"
//
// A meta event is an abstract sound ("Footstep", "Pet_Approval") that game code plays
// through a meta event set chosen per object (the AudioMetaEventSet /
// FootstepNDAudioMetaEventSetName / audioEquipMetaEventSet settings). The set maps the
// meta event to a concrete FMOD event by GUID. An all-zero GUID means the set has no
// sound for that meta event.

struct NdMetaEventEntry {
    NdFixedString meta_event;
    NdFixedString event_guid;
};

struct NdMetaEventSet {
    NdFixedString name;
    std::vector<NdMetaEventEntry> entries;
};

struct NdMetaEventsFile {
    uint32_t version = 1;
    std::vector<NdFixedString> meta_events;
    std::vector<NdMetaEventSet> sets;
};

} // namespace lu::assets
