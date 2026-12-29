#pragma once
// References:
//   - lcdr/lu_formats (github.com/lcdr/lu_formats) fev.ksy — complete FEV binary spec

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// FEV (FMOD Event) file parser.
// 42 .fev files in the client's audio/ directory.
// Format fully reverse-engineered from lu_formats KSY.
//
// Binary layout (all little-endian):
//   Header: magic "FEV1", version 0x00400000, two u32 name-pool sizes
//   Manifest: count + array of (type, value) pairs cataloging all objects
//   Project name (u32-prefixed string)
//   Banks: load mode, max streams, checksum, name
//   Event category tree (recursive): name, volume, pitch, max streams, playback behavior, subcategories
//   Event groups (recursive): name, user properties, subgroups, events
//   Events: simple (single layer) or complex (multiple layers, parameters, user properties)
//   Layers: priority, control parameter, sound instances, effect envelopes
//   Sound instances: definition index, timing, loop mode, autopitch, fade types
//   Effect envelopes: name, points with position/value/curve shape
//   Event parameters: name, velocity, min/max, flags, seek speed
//   Sound definition configs: play mode, spawn times, volume/pitch randomization
//   Sound definitions: name, config index, waveforms
//   Waveforms: wavetable (file+bank+length), oscillator (type+freq), dont_play, programmer
//   Reverb definitions: name, levels, decay, reflections, delays, diffusion, density, crossovers
//   Music data: chunk-based tree with comp, sett, themes, cues, sounds, parameters,
//               segments, samples, links, timelines, conditions

struct FevError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline constexpr uint32_t FEV1_MAGIC = 0x31564546; // "FEV1"
inline constexpr uint32_t RIFF_MAGIC = 0x46464952; // "RIFF"
inline constexpr uint32_t FEV_VERSION = 0x00400000;  // stored LE as 00 00 40 00

// ---------------------------------------------------------------------------
// Manifest
// ---------------------------------------------------------------------------

enum class FevManifestType : uint32_t {
    PROJECT_VERSION_OR_FLAG = 0x00, // Always 1 in LU; stored at alloc struct +0x10 by FUN_1002dac0
    BANK_COUNT = 0x01,
    EVENT_CATEGORY_COUNT = 0x02,
    EVENT_GROUP_COUNT = 0x03,
    USER_PROPERTY_COUNT = 0x04,
    EVENT_PARAMETER_COUNT = 0x05,
    EFFECT_ENVELOPE_COUNT = 0x06,
    ENVELOPE_POINT_COUNT = 0x07,
    SOUND_INSTANCE_COUNT = 0x08,
    LAYER_COUNT = 0x09,
    SIMPLE_EVENT_COUNT = 0x0A,
    COMPLEX_EVENT_COUNT = 0x0B,
    REVERB_DEFINITION_COUNT = 0x0C,
    WAVEFORM_WAVETABLE_COUNT = 0x0D,
    WAVEFORM_OSCILLATOR_COUNT = 0x0E,
    WAVEFORM_DONT_PLAY_ENTRY_COUNT = 0x0F,
    WAVEFORM_PROGRAMMER_SOUND_COUNT = 0x10,
    SOUND_DEFINITION_COUNT = 0x11,
    // The number of sustain points in all event parameters. Counting them gives this value
    // in all 176 LU files that have a manifest: 1 in Ambience_Avant_Gardens and Interacts, 0
    // in the others.
    SUSTAIN_POINT_COUNT = 0x12,
    PROJECT_NAME_SIZE = 0x13,
    BANK_NAMES_TOTAL_SIZE = 0x14,
    EVENT_CATEGORY_NAMES_TOTAL_SIZE = 0x15,
    EVENT_GROUP_NAMES_TOTAL_SIZE = 0x16,
    USER_PROPERTY_NAMES_TOTAL_SIZE = 0x17,
    USER_PROPERTY_STRING_VALUES_TOTAL_SIZE = 0x18,
    EVENT_PARAMETER_NAMES_TOTAL_SIZE = 0x19,
    EFFECT_ENVELOPE_NAMES_TOTAL_SIZE = 0x1A,
    EVENT_NAMES_TOTAL_SIZE = 0x1B,
    EVENT_INSTANCE_CATEGORY_NAMES_TOTAL_SIZE = 0x1C,
    REVERB_DEFINITION_NAMES_TOTAL_SIZE = 0x1D,
    WAVETABLE_FILE_NAMES_TOTAL_SIZE = 0x1E,
    WAVETABLE_BANK_NAMES_TOTAL_SIZE = 0x1F,
    SOUND_DEFINITION_NAMES_TOTAL_SIZE = 0x20,
};

struct FevManifestEntry {
    FevManifestType type;
    uint32_t value = 0;
};

// ---------------------------------------------------------------------------
// Banks
// ---------------------------------------------------------------------------

// Bank streaming/loading mode — corresponds to FMOD_MODE flags:
//   FMOD_CREATESAMPLE           (0x00000100) = "Decompress into memory"
//   FMOD_CREATECOMPRESSEDSAMPLE (0x00000200) = "Load into memory"
//   FMOD_CREATESTREAM           (0x00000080) = "Stream from disk"
// Verified from bank comment in lu_formats fev.ksy
enum class FevBankLoadMode : uint32_t {
    STREAM_FROM_DISK       = 0x00000080,  // FMOD_CREATESTREAM
    DECOMPRESS_INTO_MEMORY = 0x00000100,  // FMOD_CREATESAMPLE
    LOAD_INTO_MEMORY       = 0x00000200,  // FMOD_CREATECOMPRESSEDSAMPLE
};

struct FevBank {
    FevBankLoadMode load_mode = FevBankLoadMode::DECOMPRESS_INTO_MEMORY;
    int32_t max_streams = 0;
    // The paired FSB's bank checksum (FsbFile::bank_checksums): the MD5 of the
    // bank's sample names, first 8 bytes (fsb_bank_checksum). Designer writes the
    // same value into both files; the runtime does not compare them (fmod_event.dll
    // FUN_10035780, once taken for a check, allocates the name pool).
    uint32_t fsb_checksum[2] = {0, 0};
    std::string name;

    // RIFF FEV only: banks store a per-language checksum array of
    // lang_count × (ck0, ck1, suffix_index) u32 triples. fsb_checksum above mirrors
    // language 0's (ck0, ck1) for the shared verify path; this vector holds the
    // full array for the RIFF writer. Empty for FEV1 banks.
    // suffix_index is a string of the STRR table: what the runtime appends to the bank's
    // name to get the file name for that language (4.36 event player: read at 004c5d9c,
    // resolved at 004d2ed9, appended at 004cc65f). 0, the empty string, in every LU file.
    struct LangChecksum { uint32_t ck0 = 0, ck1 = 0, suffix_index = 0; };
    std::vector<LangChecksum> lang_checksums;
};

// ---------------------------------------------------------------------------
// Event categories (recursive tree)
// ---------------------------------------------------------------------------

enum class FevMaxPlaybackBehavior : uint32_t {
    STEAL_OLDEST = 0,
    STEAL_NEWEST = 1,
    STEAL_QUIETEST = 2,
    JUST_FAIL = 3,
    JUST_FAIL_IF_QUIETEST = 4,
};

struct FevEventCategory {
    std::string name;
    // Linear volume multiplier (1.0 = unity gain = 0 dB, 0.0 = silence).
    // FDP <volume_db> requires dB: convert with 20*log10(volume).
    float volume = 1.0f;
    float pitch = 0.0f;
    int32_t max_streams = -1;
    FevMaxPlaybackBehavior max_playback_behavior = FevMaxPlaybackBehavior::STEAL_OLDEST;
    std::vector<FevEventCategory> subcategories;
};

// ---------------------------------------------------------------------------
// User properties
// ---------------------------------------------------------------------------

enum class FevUserPropertyType : uint32_t {
    INTEGER = 0,
    FLOAT = 1,
    STRING = 2,
};

struct FevUserProperty {
    std::string name;
    FevUserPropertyType type = FevUserPropertyType::INTEGER;
    // Value stored in the variant matching the type
    std::variant<uint32_t, float, std::string> value;
};

// ---------------------------------------------------------------------------
// Effect envelope points
// ---------------------------------------------------------------------------

enum class FevCurveShape : uint32_t {
    FLAT_ENDED = 1,
    LINEAR = 2,
    LOG = 4,
    FLAT_MIDDLE = 8,
};

// One envelope point: (position, value, curve). The same 12-byte record in both
// containers: inline in a FEV1 envelope, and in the RIFF EPRP chunk's point table
// (read by the 4.44 runtime's EPRP loader, fmod_eventplayer.exe 4.44.64 @ 004f8d70,
// into the same +8/+0xc/+0x10 fields the FEV1 path fills). `position` is a float, the
// normalized position along the controlling parameter's range (0..1); every value in
// the 1.10.64 client files is a float such as 0.01 or 0.02.
struct FevEffectEnvelopePoint {
    float position = 0.0f;
    float value = 0.0f;
    FevCurveShape curve_shape = FevCurveShape::LINEAR;
};

// ---------------------------------------------------------------------------
// RIFF-wrapped FEV container (see FevFile::riff)
// ---------------------------------------------------------------------------
//
// FMOD Designer 4.36 and later write FEV version 0x00450000 as a RIFF container (the
// 1.11 files come from FMOD 4.36.04; Designer 4.44.64 writes the same version):
//
//   RIFF "FEV " {
//     FMT   — u32 version (0x00450000)
//     LIST "PROJ" {
//       OBCT — object-count manifest (same (type,value) pairs as FEV1)
//       PROP — project name (u32-length-prefixed string)
//       LGCY — the FEV1 body for that version: the two name-pool sizes, then
//              exactly what follows the FEV1 manifest (project name, banks, ...),
//              read by the same version-gated loader (EventSystemI, 4.44 runtime
//              @ 004f7290, entered from the LGCY handler @ 004f8e80). What differs
//              from version 0x00400000 is only what that loader gates on 0x410000,
//              0x440000 and 0x450000 (see the field comments marked "v>=").
//       EPRP — the envelope-point table: u32 count + count x FevEffectEnvelopePoint
//              records; LGCY envelopes hold u32 indices into it (v>=0x410000).
//       STRR — string table: event-group, event, parameter and sound-definition
//              names are u32 indices into it (v>=0x410000).
//       LANG — language list: u32 count + count u32-prefixed names, then the u32
//              index of the project's primary language (Designer's
//              <primarylanguage>; English, 2, in the 1.11 Dialog project).
//     }
//   }
//
// The reader decodes every field (and throws if LGCY is not consumed exactly);
// the writer rebuilds every chunk from the model. STRR (offsets + pool) and the
// EPRP table are kept as read so indices written back point at the same slots.
struct FevRiffData {
    std::vector<uint8_t> fmt_bytes;  // FMT payload (the version word)

    // STRR table: count(u32) + offsets[count](u32) + string pool bytes.
    std::vector<uint32_t> strr_offsets;
    std::vector<uint8_t>  strr_pool;      // raw string pool bytes after the offset table
    std::vector<std::string> strr_strings; // decoded, index-aligned with strr_offsets

    // LANG chunk payload preserved verbatim (count + names + primary index).
    std::vector<uint8_t> lang_bytes;
    uint32_t lang_count = 1;
    // Decoded from lang_bytes: the language names, in file order, and the index of
    // the primary one. Every LU RIFF file has either "default" alone or 12 languages
    // (Danish ... Swedish) with English primary.
    std::vector<std::string> languages;
    uint32_t primary_language = 0;

    // The EPRP point table, in file order. Envelopes refer to it by index.
    std::vector<FevEffectEnvelopePoint> eprp_points;

    // RIFF chunk ordering inside LIST "PROJ", by 4-char id ("OBCT","PROP",...).
    std::vector<std::string> chunk_order;

    // Any unknown chunk is kept verbatim and written back at its position.
    struct RawChunk { std::string id; std::vector<uint8_t> payload; };
    std::vector<RawChunk> extra_chunks;
};

// ---------------------------------------------------------------------------
// Effect envelopes
// ---------------------------------------------------------------------------

// Effect envelope fields verified from FUN_1001f240 (fmod_eventimpl_complex.cpp)
// and FUN_1000f370 (envelope init), fmod_event.dll.
// XML mapping: <envelope> element in .fdp project files.
struct FevEffectEnvelope {
    // Index (in this layer) of the envelope this one belongs to, or -1. A DSP effect
    // with several automated parameters, an Occlusion pair or a Channel Mix set is
    // one "parent" envelope followed by the others pointing back at it (Designer's
    // <parentname>). Loaded into the envelope's +0x24 (4.44 runtime @ 00515fd0).
    int32_t parent_envelope_index = -1;
    // The plugin DSP effect's name (e.g. "FMOD Lowpass Simple"), on the parent envelope
    // of an effect only; empty for built-in targets and for child envelopes.
    std::string name;
    // The effect parameter the envelope drives (Designer's <dsp_paramindex>).
    int32_t dsp_effect_index = 0;
    // Target bits: 0x0004 always set; 0x0001 mute; built-in targets
    //   0x0008 Volume  0x0010 Pitch  0x0020 Pan  0x0040 Time offset  0x0080 Surround pan
    //   0x0100 3D Speaker spread  0x0200 Reverb Level  0x0400 3D Pan Level
    //   0x0800 Reverb Balance  0x1000 Spawn Intensity  0x2000 Occlusion
    //   0x30000 << 2k  Channel Mix, k-th envelope of the set
    // A plugin effect has none of the target bits (its name says what it is).
    uint32_t envelope_flags = 0;
    // Version >= 0x390000. 0 in every Designer-built LU file.
    uint32_t envelope_flags2 = 0;
    // The envelope's points. FEV1 stores them inline; RIFF (v>=0x410000) stores
    // u32 indices into the EPRP table instead (point_indices), and the reader fills
    // `points` from that table.
    std::vector<FevEffectEnvelopePoint> points;
    std::vector<uint32_t> point_indices;  // RIFF only
    // Index of the event parameter that drives the envelope, or -1 (Designer's
    // <controlparameter>). The runtime counts, per parameter, the envelopes whose
    // index this is (FevEventParameter::envelope_count).
    int32_t control_parameter_index = -1;
    // Designer's <mappingmethod> (0 or 1).
    uint32_t enabled = 0;
};

// ---------------------------------------------------------------------------
// Sound instances
// ---------------------------------------------------------------------------

enum class FevSoundStartMode : uint32_t {
    IMMEDIATE = 0,
    WAIT_FOR_PREVIOUS = 1,
};

enum class FevSoundLoopMode : uint16_t {
    LOOP_AND_CUTOFF = 0,
    ONESHOT = 1,
    LOOP_AND_PLAY_TO_END = 2,
};

enum class FevAutopitchParameter : uint16_t {
    EVENT_PRIMARY_PARAMETER = 0,
    LAYER_CONTROL_PARAMETER = 2,
};

enum class FevAutopitchEnabled : uint32_t {
    YES = 1,
    NO = 2,
};

// Sound instance fields verified from FUN_10028eb0 (fmod_soundinstancei.cpp)
// and FUN_10029710 (initializer), fmod_event.dll.
struct FevSoundInstance {
    uint16_t sound_definition_index = 0;
    float start_position = 0.0f;
    float length = 0.0f;
    FevSoundStartMode start_mode = FevSoundStartMode::IMMEDIATE;
    // These two u16 are one u32 word to the runtime (4.44 @ 00502c40): its low bits
    // are the loop mode (Designer's <loopmode>: 0 loop and cut off, 1 one shot, 2 loop
    // and play to end), and bit 0x200 is set when autopitch follows the layer's control
    // parameter instead of the event's primary parameter (Designer's
    // <autopitchparameter>). So with autopitch on the layer parameter, loop_mode reads
    // as 0x200 | mode here; autopitch_parameter (the high half) is 0 in every LU file.
    FevSoundLoopMode loop_mode = FevSoundLoopMode::ONESHOT;
    FevAutopitchParameter autopitch_parameter = FevAutopitchParameter::EVENT_PRIMARY_PARAMETER;
    int32_t loop_count = -1;  // -1 = disabled
    FevAutopitchEnabled autopitch_enabled = FevAutopitchEnabled::NO;
    float autopitch_reference = 0.0f;
    float autopitch_at_min = 0.0f;
    float fine_tune = 0.0f;
    float volume = 1.0f;                // Sound instance volume multiplier (default 1.0)
    // How much of the sound fades in and out because another sound of the layer lies over its
    // start or end, as a share of its length; -1: not at all. No settings: Designer computes them
    // from the places of the sounds (fev_set_fades), and has 0 in both for a simple event. That
    // gives the stored values, to the bit, in all .fev files of 1.10.64 and 1.11. (Once taken
    // for a volume randomization and a pitch.)
    float fade_in_length = 0.0f;
    float fade_out_length = 0.0f;
    // The shape of these fades: 2 in all files of the client. Heard with fmod_event.dll 4.32.06,
    // with u from 0 to 1 over the fade: 0 and 2 are the square root of u (equal power), 1 and 3
    // are 1 - (361^(1-u) - 1) / 360, 8 and higher 3u^2 - 2u^3. 4 and 6 fade in by
    // 1 - (1.4515^(1-u) - 1) * 2.214839 and out by 1 - (31.9961^(1-u) - 1) * 0.0322621; 5 and 7
    // the other way round.
    uint32_t fade_in_type = 0;
    uint32_t fade_out_type = 0;
};

// ---------------------------------------------------------------------------
// Layers
// ---------------------------------------------------------------------------

struct FevLayer {
    // These fields only present for complex event layers (not simple event layer)
    uint8_t layer_flags[2] = {};    // Bit 1 (0x02): the layer's sounds play.
                                    // FMOD only updates the sounds of a layer that has it
                                    // (fmod_event.dll 4.32 @ 10019ff7), and counts the bank
                                    // entries of the others apart (@ 1001c103). Set in all
                                    // layers of LU's files but 202, which have no sounds.
    int16_t priority = -1;          // -1 = use event priority
    int16_t control_parameter_index = -1; // -1 = unset
    // Always present
    std::vector<FevSoundInstance> sound_instances;
    std::vector<FevEffectEnvelope> effect_envelopes;
};

// ---------------------------------------------------------------------------
// Event parameter flags (bitfield)
// ---------------------------------------------------------------------------

// Parameter behavior flags (u32). Bit layout confirmed via Ghidra RE of
// fmod_designercl.exe FUN_00414752 (parameter flag builder) and
// fmod_event.dll FUN_1001e700 (complex event impl loadFromBuffer).
//
// Byte 0 bit layout:
//   bit 0 (0x01): primary — this is the event's primary parameter
//   bit 1 (0x02): oneshot — stops at max and stays there (loopmode=0 in FDP XML)
//   bit 2 (0x04): oneshot_and_stop_event — stays at max too, and the event stops as soon as
//     none of its sounds plays (loopmode=1)
//   bit 3 (0x08): loop — starts over at max (loopmode=2)
//     What bits 1 and 3 do was heard with fmod_event.dll 4.32.06: with 0x02 a moving parameter
//     stays at its end, with 0x08 it goes round. (They were once taken for the opposite.)
//   bit 4 (0x10): auto_distance — runtime-only, set if name is "(distance)"
//   bit 5 (0x20): auto_listener_angle — runtime-only, set if name is "(listener angle)"
//   bits 4+5 (0x30): auto_event_angle — runtime-only, set if name is "(event angle)"
//   bit 6 (0x40): keyoff_on_silence — send key-off when event goes silent
//   bit 7 (0x80) and bytes 1-3: 0 in every file, and Designer has no setting for them
//
// Bits 1,2,3 (loop modes) are mutually exclusive.
// Bits 4,5 are never set in FEV files — the runtime sets them after loading
// based on the parameter name string match.
struct FevEventParameterFlags {
    bool primary = false;               // bit 0 (0x01)
    bool oneshot = false;               // bit 1 (0x02)
    bool oneshot_and_stop_event = false; // bit 2 (0x04)
    bool loop = false;                  // bit 3 (0x08)
    bool keyoff_on_silence = false;     // bit 6 (0x40)
    uint8_t raw[4] = {};
};

// ---------------------------------------------------------------------------
// Event parameters
// ---------------------------------------------------------------------------

struct FevEventParameter {
    std::string name;
    // RIFF FEV only: the u32 STRR index this name was read from, so the writer
    // reproduces the exact same index (STRR may hold duplicate strings at
    // different slots). -1 for FEV1 (inline string). See FevFile::riff.
    int32_t name_strr_index = -1;
    float velocity = 0.0f;
    float minimum_value = 0.0f;
    float maximum_value = 0.0f;
    FevEventParameterFlags flags;
    float seek_speed = 0.0f;
    // The number of the event's envelopes this parameter drives (envelopes whose
    // control_parameter_index is this parameter's index); the runtime sizes the
    // parameter's envelope list with it (ComplexEventImpl load, 4.44 @ 00516660).
    uint32_t envelope_count = 0;
    // Sustain points: u32 count + positions (0..1, clamped by the runtime).
    std::vector<float> sustain_points;
};

// ---------------------------------------------------------------------------
// 3D flags (bitfield from 4 bytes)
// ---------------------------------------------------------------------------

// 3D flags bitfield — FMOD_MODE-derived u32 controlling 3D spatialization.
// Stored at runtime EventI offset +0x40. Bit layout verified from
// newcontent.fev binary analysis and Ghidra RE of fmod_event.dll
// EventI::getPropertyByIndex @ 10017550 / setPropertyByIndex @ 10017a40.
//
// Byte 0 (u32 bits 0-7):
//   bit 7 (0x80): FMOD_CREATESTREAM — stream from disk (typically 0 for events)
//   bit 6 (0x40): FMOD_SOFTWARE — software mixing (typically 0)
//   bit 5 (0x20): FMOD_HARDWARE — hardware mixing (typically 0)
//   bit 4 (0x10): mode_3d — FMOD_3D, x_3d events have 0x10 here
//   bit 3 (0x08): mode_2d — FMOD_2D, x_2d events have 0x08 here
//   bit 2 (0x04): FMOD_LOOP_BIDI
//   bit 1 (0x02): FMOD_LOOP_NORMAL
//   bit 0 (0x01): FMOD_LOOP_OFF
// Byte 1 (u32 bits 8-15): creation/open flags (typically 0 for events)
// Byte 2 (u32 bits 16-23):
//   bit 21 (0x200000): rolloff_linear — FMOD_3D_LINEARSQUAREROLLOFF
//   bit 20 (0x100000): rolloff_logarithmic — FMOD_3D_INVERSEROLLOFF (default)
//   bit 19 (0x080000): position_world_relative — FMOD_3D_WORLDRELATIVE
//   bit 18 (0x040000): position_head_relative — FMOD_3D_HEADRELATIVE
//   bit 17 (0x020000): unique — FMOD_UNIQUE
//   bit 16 (0x010000): never set in the 1.10.64 files
// Byte 3 (u32 bits 24-31):
//   bit 30 (0x40000000): ignore_geometry — FMOD_3D_IGNOREGEOMETRY
//   bit 26 (0x04000000): FMOD_3D_CUSTOMROLLOFF
struct FevEvent3DFlags {
    bool mode_2d = false;
    bool mode_3d = false;
    bool rolloff_linear = false;
    bool rolloff_logarithmic = false;
    bool position_world_relative = false;
    bool position_head_relative = false;
    bool unique = false;
    bool ignore_geometry = false;
    uint8_t raw[4] = {};
};

// ---------------------------------------------------------------------------
// Event flags (bitfield from 4 bytes)
// ---------------------------------------------------------------------------

// Event flags bitfield — stored at runtime EventI offset +0x60.
// Confirmed via Ghidra RE of fmod_event.dll EventI::getPropertyByIndex
// @ 10017550 / setPropertyByIndex @ 10017a40, and fmod_designercl.exe
// FUN_00426509 (oneshot flag writer).
//
// Of the 32 bits, the 1.10.64 files set these:
//   bit 19 (0x00080000): oneshot; Designer sets it for <oneshot>Yes</oneshot>
//   bit 30 (0x40000000): <pitch_randomization_units> Semitones (3,497 of 6,211 events)
//   bit 31 (0x80000000): <pitch_randomization_units> Tones (2 events); neither: Octaves
// At runtime FMOD keeps the rolloff type in bits 8-11 and 23 (FMOD_EVENTPROPERTY_3D_ROLLOFF);
// in the files these are 0, and the 3D flags hold the rolloff.
struct FevEventFlags {
    uint8_t rolloff_type = 0;  // Byte 1: rolloff type bits (0x100-0x800, 0x800000)
    bool oneshot = false;      // Bit 19 (0x80000): oneshot flag
    uint8_t raw[4] = {};       // Full raw 4-byte value for bit-level access
};

// ---------------------------------------------------------------------------
// Events (max playback behavior uses 1-based enum unlike category's 0-based)
// ---------------------------------------------------------------------------

enum class FevEventMaxPlaybackBehavior : uint32_t {
    STEAL_OLDEST = 1,
    STEAL_NEWEST = 2,
    STEAL_QUIETEST = 3,
    JUST_FAIL = 4,
    JUST_FAIL_IF_QUIETEST = 5,
};

enum class FevEventType : uint32_t {
    COMPLEX = 8,
    SIMPLE = 16,
};

struct FevEvent {
    FevEventType event_type = FevEventType::SIMPLE;
    std::string name;
    // RIFF FEV only: STRR index the name was read from (-1 for FEV1). See
    // FevEventParameter::name_strr_index.
    int32_t name_strr_index = -1;
    uint8_t guid[16] = {};
    // Linear volume multiplier (1.0 = unity gain = 0 dB).
    // Same unit as FevEventCategory::volume and FevSoundDefinitionConfig::volume.
    // FDP <volume_db> requires dB: convert with 20*log10(volume).
    float volume = 0.0f;
    float pitch = 0.0f;
    float pitch_randomization = 0.0f;
    float volume_randomization = 0.0f;
    uint16_t priority = 0;
    uint16_t max_instances = 0;   // Maximum simultaneous instances (0 = unlimited)
    uint32_t max_playbacks = 0;
    uint32_t steal_priority = 0;
    FevEvent3DFlags threed_flags;
    float threed_min_distance = 0.0f;
    float threed_max_distance = 0.0f;
    FevEventFlags event_flags;
    float speaker_l = 0.0f;
    float speaker_r = 0.0f;
    float speaker_c = 0.0f;
    float speaker_lfe = 0.0f;
    float speaker_lr = 0.0f;
    float speaker_rr = 0.0f;
    float speaker_ls = 0.0f;
    float speaker_rs = 0.0f;
    float threed_cone_inside_angle = 0.0f;
    float threed_cone_outside_angle = 0.0f;
    float threed_cone_outside_volume = 0.0f;
    FevEventMaxPlaybackBehavior max_playbacks_behavior = FevEventMaxPlaybackBehavior::STEAL_OLDEST;
    float threed_doppler_factor = 0.0f;
    float reverb_dry_level = 0.0f;
    float reverb_wet_level = 0.0f;
    float threed_speaker_spread = 0.0f;
    uint16_t fade_in_time = 0;
    uint16_t fade_in_time_flag = 0;
    uint16_t fade_out_time = 0;
    uint16_t fade_out_time_flag = 0;
    float spawn_intensity = 0.0f;
    float spawn_intensity_randomization = 0.0f;
    float threed_pan_level = 0.0f;
    uint32_t threed_position_randomization = 0;
    // Complex event: multiple layers, parameters, user properties
    // Simple event: single layer (no layer header fields)
    std::vector<FevLayer> layers;
    std::vector<FevEventParameter> parameters;   // Complex only
    std::vector<FevUserProperty> user_properties; // Complex only
    // Number of event category instance strings that follow in the binary.
    // 0 = use the default/root category; 1 = one category name string follows.
    // Read by fmod_event.dll FUN_10011660 @ 10012300 (fmod_eventgroupi.cpp):
    // if 0, assigns DAT_10046f48[0x2027] (default category); otherwise reads
    // that many u32-prefixed name strings for category lookup.
    // Ghidra: EventGroupI_loadFromBuffer @ 10011660, category read @ ~10012300.
    uint32_t category_instance_count = 0;
    std::string category;

    // v>=0x450000 (EventGroupI load, 4.44 runtime @ 004fc570), read between the 3D
    // max distance and event_flags: FDP <auto_distance_filtering> (u32 bool) and
    // <distance_filter_centre_freq> (Hz; Designer's default is 1500).
    uint32_t auto_distance_filtering = 0;
    float distance_filter_centre_freq = 0.0f;
    // v>=0x440000, read between threed_pan_level and threed_position_randomization:
    // FDP <position_randomization_min> (threed_position_randomization is the max).
    uint32_t position_randomization_min = 0;
    // Simple events only: the flags of the one layer they stand for, before their single
    // sound instance (SimpleEventImpl +0xc, copied to each event instance; 4.44 runtime
    // @ 00518f10 / 00518cc0). Bit 0 is what bit 1 of FevLayer::layer_flags is to a complex
    // event, but all it does is choose in which of two counters the event's bank entries
    // are counted (4.32 @ 10020cde), and both are added up afterwards. Every Designer-built
    // LU file has 1; a community-built file has 0 and loads the same.
    uint32_t simple_event_word = 1;
};

// ---------------------------------------------------------------------------
// Event groups (recursive tree)
// ---------------------------------------------------------------------------

struct FevEventGroup {
    std::string name;
    // RIFF FEV only: STRR index the name was read from (-1 for FEV1). See
    // FevEventParameter::name_strr_index.
    int32_t name_strr_index = -1;
    std::vector<FevUserProperty> user_properties;
    std::vector<FevEventGroup> subgroups;
    std::vector<FevEvent> events;
};

// ---------------------------------------------------------------------------
// Sound definition configs
// ---------------------------------------------------------------------------

enum class FevPlayMode : uint32_t {
    SEQUENTIAL = 0,
    RANDOM = 1,
    RANDOM_NO_REPEAT = 2,
    SEQUENTIAL_EVENT_RESTART = 3,
    SHUFFLE = 4,
    PROGRAMMER_SELECTED = 5,
    SHUFFLE_GLOBAL = 6,
    SEQUENTIAL_GLOBAL = 7,
};

// From version 0x410000 the play mode is stored as a packed playlist word instead:
// bits 2-3 the list mode (0 random, 1 shuffle, 2 sequential, 3 programmer) and bits
// 0-1 that mode's two options. The 4.44 runtime converts an older FevPlayMode with
// FUN_00501a30 + FUN_005019d0 (fmod_eventplayer.exe 4.44.64):
//   SEQUENTIAL 9, SEQUENTIAL_EVENT_RESTART 8, SEQUENTIAL_GLOBAL 11, RANDOM 3,
//   RANDOM_NO_REPEAT 0, SHUFFLE 4, SHUFFLE_GLOBAL 5, PROGRAMMER_SELECTED 12.
inline uint32_t fev_play_mode_to_v41(FevPlayMode m) {
    switch (m) {
    case FevPlayMode::SEQUENTIAL:               return 9;
    case FevPlayMode::RANDOM:                   return 3;
    case FevPlayMode::RANDOM_NO_REPEAT:         return 0;
    case FevPlayMode::SEQUENTIAL_EVENT_RESTART: return 8;
    case FevPlayMode::SHUFFLE:                  return 4;
    case FevPlayMode::PROGRAMMER_SELECTED:      return 12;
    case FevPlayMode::SHUFFLE_GLOBAL:           return 5;
    case FevPlayMode::SEQUENTIAL_GLOBAL:        return 11;
    }
    return 0;
}

// The inverse. Returns false for a packed word no older FevPlayMode maps to (the
// option combinations newer Designers added: 1, 2, 6, 7, 10, 13-15).
inline bool fev_play_mode_from_v41(uint32_t packed, FevPlayMode& out) {
    switch (packed) {
    case 9:  out = FevPlayMode::SEQUENTIAL; return true;
    case 3:  out = FevPlayMode::RANDOM; return true;
    case 0:  out = FevPlayMode::RANDOM_NO_REPEAT; return true;
    case 8:  out = FevPlayMode::SEQUENTIAL_EVENT_RESTART; return true;
    case 4:  out = FevPlayMode::SHUFFLE; return true;
    case 12: out = FevPlayMode::PROGRAMMER_SELECTED; return true;
    case 5:  out = FevPlayMode::SHUFFLE_GLOBAL; return true;
    case 11: out = FevPlayMode::SEQUENTIAL_GLOBAL; return true;
    default: return false;
    }
}

enum class FevPitchRandomizationBehavior : uint32_t {
    RANDOMIZE_EVERY_SPAWN = 0,
    RANDOMIZE_WHEN_TRIGGERED_BY_PARAMETER = 1,
    RANDOMIZE_WHEN_EVENT_STARTS = 2,
};

// Sound definition config fields verified from FUN_1002b3f0 (sound def config loader)
// and FUN_10038400 (initializer), fmod_event.dll.
// XML mapping: <sounddef> element in .fdp project files.
// play_mode is the u32 exactly as stored. Its meaning depends on the version:
// below 0x410000 it is a FevPlayMode; from 0x410000 it is the packed playlist word
// of the 4.44 runtime (see fev_play_mode_to_v41 / fev_play_mode_from_v41).
struct FevSoundDefinitionConfig {
    FevPlayMode play_mode = FevPlayMode::SEQUENTIAL;
    uint32_t spawn_time_min = 0;
    uint32_t spawn_time_max = 0;
    uint32_t maximum_spawned_sounds = 0;
    // All volume fields here are LINEAR multipliers (1.0 = unity gain = 0 dB).
    // FDP <volume_db> requires dB: convert with 20*log10(value).
    float volume = 0.0f;
    uint32_t volume_rand_method = 0;    // <volume_randmethod> — randomization distribution method
    float volume_random_min = 0.0f;     // <volume_random_min> — lower bound (linear)
    float volume_random_max = 0.0f;     // <volume_random_max> — upper bound (linear)
    float volume_randomization = 0.0f;  // Randomization strength (linear)
    float pitch = 0.0f;
    uint32_t pitch_rand_method = 0;     // <pitch_randmethod> — randomization distribution method
    float pitch_random_min = 0.0f;      // <pitch_random_min> — lower bound for pitch randomization
    float pitch_random_max = 0.0f;      // <pitch_random_max> — upper bound for pitch randomization
    float pitch_randomization = 0.0f;
    FevPitchRandomizationBehavior pitch_randomization_behavior =
        FevPitchRandomizationBehavior::RANDOMIZE_EVERY_SPAWN;
    float threed_position_randomization = 0.0f;
    uint16_t trigger_delay_min = 0;
    uint16_t trigger_delay_max = 0;
    uint16_t spawn_count = 0;
    // v>=0x440000 (sound-definition config load, 4.44 runtime @ 004f2800), read
    // between pitch_randomization_behavior and threed_position_randomization:
    // FDP <position_randomization_min> (threed_position_randomization is the max).
    float position_randomization_min = 0.0f;

    bool operator==(const FevSoundDefinitionConfig&) const = default;
};

// ---------------------------------------------------------------------------
// Waveforms
// ---------------------------------------------------------------------------

enum class FevWaveformType : uint32_t {
    WAVETABLE = 0,
    OSCILLATOR = 1,
    DONT_PLAY = 2,
    PROGRAMMER = 3,
};

enum class FevOscillatorType : uint32_t {
    SINE = 0,
    SQUARE = 1,
    SAW_UP = 2,
    SAW_DOWN = 3,
    TRIANGLE = 4,
    NOISE = 5,
};

struct FevWavetableParams {
    std::string filename;
    std::string bank_name;
    // The waveform's sample index in its bank's FSB (FSB sample headers are in this
    // order). Checked against 9,853 waveforms of the 1.10.64 client: the FSB sample at
    // this index is the waveform's file. (Earlier read as "percentage locked", which is
    // a Designer-only setting that does not reach the FEV.)
    uint32_t bank_sample_index = 0;
    uint32_t length_ms = 0;  // In milliseconds
    // v>=0x410000 (RIFF): the bank is stored as a u32 index into FevFile::banks, not
    // by name; the reader fills bank_name from it. -1 for FEV1.
    int32_t bank_index = -1;
};

struct FevOscillatorParams {
    FevOscillatorType type = FevOscillatorType::SINE;
    float frequency = 0.0f;
};

// dont_play and programmer have no parameters

struct FevWaveform {
    FevWaveformType type = FevWaveformType::WAVETABLE;
    uint32_t weight = 0;
    // Type-specific parameters
    std::variant<FevWavetableParams, FevOscillatorParams, std::monostate> params;
};

// ---------------------------------------------------------------------------
// Sound definitions
// ---------------------------------------------------------------------------

struct FevSoundDefinition {
    std::string name;
    // RIFF FEV only: STRR index the name was read from (-1 for FEV1 inline name).
    int32_t name_strr_index = -1;
    uint32_t config_index = 0;
    std::vector<FevWaveform> waveforms;
};

// ---------------------------------------------------------------------------
// Reverb definitions
// ---------------------------------------------------------------------------

// Reverb definition — maps to FMOD_REVERB_PROPERTIES.
// Verified from EventProjectI_loadFromBuffer @ 1002bdf0 and FUN_10027880
// (reverb constructor), fmod_event.dll. The serialization order differs from
// the FMOD_REVERB_PROPERTIES struct layout; object slot indices (ppuVar6[N])
// given in comments for cross-reference with Ghidra RE: slots 6 to 36 are the struct's
// members in the order of FMOD Ex's header, one each (three for the two pans), and
// Designer's settings of the same names land in them. No LU file has a reverb definition.
struct FevReverbDefinition {
    std::string name;
    int32_t room = 0;                     // ppuVar6[10] — Room (master level), 0 to -10000
    int32_t room_hf = 0;                  // ppuVar6[11] — RoomHF, 0 to -10000
    float room_rolloff_factor = 0.0f;     // ppuVar6[33] — RoomRolloffFactor, default 0.0
    float decay_time = 1.0f;              // ppuVar6[13] — DecayTime (seconds), default 1.0
    float decay_hf_ratio = 1.0f;          // ppuVar6[14] — DecayHFRatio, default 1.0
    int32_t reflections = 0;              // ppuVar6[16] — Reflections, 1000 to -10000
    float reflections_delay = 0.0f;       // ppuVar6[17] — ReflectionsDelay (seconds)
    int32_t reverb = 0;                   // ppuVar6[21] — Late reverb level, 2000 to -10000
    float reverb_delay = 0.0f;            // ppuVar6[22] — ReverbDelay (seconds)
    float diffusion = 0.0f;               // ppuVar6[34] — Diffusion (percent), default 0
    float density = 0.0f;                 // ppuVar6[35] — Density (percent), default 0
    float hf_reference = 0.0f;            // ppuVar6[31] — HFReference (Hz), default 5000.0
    float room_lf = 0.0f;                 // ppuVar6[12] — RoomLF
    float lf_reference = 0.0f;            // ppuVar6[32] — LFReference (Hz), default 250.0
    // 16-byte EAX4 instance block (ppuVar6[6-9] in older-version path)
    int32_t instance = 0;                 // ppuVar6[6]  — EAX4 reverb instance index (0-3)
    int32_t environment = -1;             // ppuVar6[7]  — preset environment index (-1 = none)
    float env_size = 7.5f;                // ppuVar6[8]  — environment size (meters)
    float env_diffusion = 1.0f;           // ppuVar6[9]  — environment diffusion (0.0-1.0)
    int32_t room_lf_b = 0;                // ppuVar6[12] — RoomLF again (the runtime reads it twice)
    // The rest, in file order, as fmod_event.dll 4.32 (1.10.64) reads it after
    // room_lf_b (EventProjectI_loadFromBuffer @ 1002bdf0, reverb loop after the
    // 0x14ffff version gate):
    float decay_lf_ratio = 0.0f;          // ppuVar6[15] — DecayLFRatio
    float reflections_pan[3] = {};        // ppuVar6[18-20] — ReflectionsPan
    float reverb_pan[3] = {};             // ppuVar6[23-25] — ReverbPan
    float echo_time = 0.25f;              // ppuVar6[26] — EchoTime (s)
    float echo_depth = 0.0f;              // ppuVar6[27] — EchoDepth
    float modulation_time = 0.25f;        // ppuVar6[28] — ModulationTime (s)
    float modulation_depth = 0.0f;        // ppuVar6[29] — ModulationDepth
    float air_absorption_hf = -5.0f;      // ppuVar6[30] — AirAbsorptionHF (dB/m)
    float lf_reference_b = 0.0f;          // ppuVar6[32] — LFReference again (Hz)
    // env_size, echo_time and air_absorption_hf: Designer 4.32 always writes 7.5,
    // 0.25 and -5.0 (its .fdp has no such settings); Designer 4.44 writes 0, since
    // the 4.44 runtime reads and discards them.
    uint32_t flags = 0;                   // ppuVar6[36] — FMOD_REVERB_FLAGS bitmask (default 0x33F)
};

// ---------------------------------------------------------------------------
// Music data chunks
// ---------------------------------------------------------------------------

// Settings chunk (sett): global volume and reverb.
// Exactly 2 floats in all FEV versions (no additional fields in newer versions).
// Ghidra: fmod_event.dll FUN_1000c3f0 (fmod_musicparsing.cpp @ 0xac8) — reads 2 u32
// (volume, reverb) then creates MusicSystemI (0x148 bytes).
struct FevMdSett {
    float volume = 0.0f;
    float reverb = 0.0f;
};

// Theme data chunk (thmd)
enum class FevThemePlaybackMethod : uint8_t {
    SEQUENCED = 0,
    CONCURRENT = 1,
};

enum class FevThemeDefaultTransition : uint8_t {
    NEVER = 0,
    QUEUED = 1,
    CROSSFADE = 2,
};

enum class FevThemeQuantization : uint8_t {
    FREE = 0,
    ON_BAR = 1,
    ON_BEAT = 2,
};

struct FevMdThmd {
    uint32_t theme_id = 0;
    FevThemePlaybackMethod playback_method = FevThemePlaybackMethod::SEQUENCED;
    FevThemeDefaultTransition default_transition = FevThemeDefaultTransition::NEVER;
    FevThemeQuantization quantization = FevThemeQuantization::FREE;
    uint32_t transition_timeout = 0;
    uint32_t crossfade_duration = 0;
    std::vector<uint32_t> end_sequence_ids;
    std::vector<uint32_t> start_sequence_ids;
};

// Cue entry list (entl)
struct FevMdEntl {
    uint16_t names_length = 0;
    std::vector<uint32_t> ids;
    std::vector<std::string> cue_names;
};

// Sound/scene data chunk (scnd)
// Each scene has an ID for hash-table lookup and a list of cue instances.
// Ghidra: fmod_musicplayer.exe FUN_004c0d70 (fmod_compositionentities.cpp @ 0x515).
struct FevCueInstance {
    uint32_t cue_id = 0;
    uint32_t theme_id = 0;  // the theme the cue starts
};

struct FevMdScnd {
    // Scene ID — u32 used as the hash key in FMOD::BucketHash for scene lookup.
    // Ghidra: fmod_musicplayer.exe @ 004c0f02, passed to FUN_004be200 as key.
    uint32_t scene_id = 0;
    std::vector<FevCueInstance> cue_instances;
};

// Segment data chunk (sgmd): one Composition <Segment>.
// Layout (FMOD 4.44 runtime sgmd loader, fmod_eventplayer.exe FUN_0050cf80; FMOD
// Designer 4.32 builds checked field by field by changing one .fdp setting at a time):
//   u32 segment_id, u32 theme_id, u32 timeline_id (version 0x350000 and up),
//   u8 beats per bar, u8 beat value, f32 bpm, f32 length_seconds, u32 step_sequence,
//   then nested items (the segment's "smps" sample list).
struct FevMdSgmd {
    uint32_t segment_id = 0;
    // <Theme>: the theme the segment belongs to.
    uint32_t theme_id = 0;
    // <Timeline>: 0 = none.
    uint32_t timeline_id = 0;
    // <TimeSignature> "beats/beat_value".
    uint8_t time_signature_beats = 0;
    uint8_t time_signature_beat_value = 0;
    // <BeatsPerMinute>.
    float beats_per_minute = 0.0f;
    // Not a project setting: Designer computes it at build time from the segment's
    // files, as the longest file's length rounded to whole beats at this tempo
    // (beats * 60 / bpm); 0 when the segment has no files.
    float length_seconds = 0.0f;
    // <StepSequence>, stored as is.
    uint32_t step_sequence = 0;
};

// Sample header (smph)
enum class FevSamplePlaybackMode : uint8_t {
    SEQUENTIAL = 0,
    RANDOM = 1,
    RANDOM_WITHOUT_REPEAT = 2,
    SHUFFLED = 3,
    // From Designer 4.35. 1.10.64's FMOD 4.32 knows 0 to 3 only: a segment with another mode is
    // silent (fmod_event.dll 4.32.06 0x10005f47, 0x10008c28).
    SEQUENTIAL_GLOBAL = 4,
    RANDOM_WITHOUT_REPEAT_GLOBAL = 5,
    SHUFFLED_GLOBAL = 6,           // 1.11's Music_Global, segments 394 and 406
};

struct FevMdSmph {
    FevSamplePlaybackMode playback_mode = FevSamplePlaybackMode::SEQUENTIAL;
    uint32_t count = 0;
};

// String list chunk (str)
struct FevMdStr {
    std::vector<uint32_t> name_end_offsets;
    // Total byte size of the string data that follows the offset table.
    // Equals the sum of all null-terminated string lengths (including null
    // terminators). Used for buffer pre-allocation by the music system
    // "smpf"/"str " chunk reader. Observed as the byte offset of the last
    // name_end_offset entry, or 0 when count is 0.
    uint32_t total_string_data_size = 0;
    std::vector<std::string> names;
    // If count==0, a single 0x00 end marker is read
};

// Sample chunk (smp)
struct FevMdSmp {
    std::string bank_name;
    uint32_t index = 0;
};

// Sample map (smpm): a u32 count followed by count entries of three u32 each:
// (segment id, file number within that segment, index into the smpf "str " list of
// music file names). An earlier version modeled smpm as a single u32, which desynced
// the chunk loop on any file with a populated sample map.
struct FevMdSmpmEntry {
    uint32_t segment_id = 0;
    uint32_t file_index = 0;
    uint32_t name_index = 0;
};
struct FevMdSmpm {
    std::vector<FevMdSmpmEntry> entries;
};

// Link data (lnkd): one Composition <ExtLink>, followed in its "lnk " item by a "cond".
// transition_flags (version 0x3b0000 and up) is the link's <TransitionType> (or, with
// <UseDefaultTransitionType> 1, its start segment's): the runtime masks it with 7
// (fmod_eventplayer.exe FUN_0050c710; default when absent: 4 = at segment end).
constexpr uint32_t FEV_MUSIC_TRANSITION_ON_BEAT = 0x1;        // <beat>
constexpr uint32_t FEV_MUSIC_TRANSITION_ON_BAR = 0x2;         // <bar>
constexpr uint32_t FEV_MUSIC_TRANSITION_AT_SEGMENT_END = 0x4; // <end>

struct FevMdLnkd {
    uint32_t link_id = 0;         // the ExtLink ID (its start segment is the lfsd that lists it)
    uint32_t end_segment_id = 0;  // EndSegmentID
    bool has_transition_behavior = true;  // FEV version 0x003b0000 and up
    uint32_t transition_flags = FEV_MUSIC_TRANSITION_AT_SEGMENT_END;
};

// Link from-segment data (lfsd)
// Ghidra: fmod_musicplayer.exe FUN_004bff40 (fmod_compositionentities.cpp @ 0xaaa).
struct FevMdLfsd {
    // From-segment ID — u32 hash key identifying which segment these links originate from.
    // Ghidra: fmod_musicplayer.exe @ 004bff4a (read), used as BucketHash key.
    uint32_t from_segment_id = 0;
    std::vector<uint32_t> link_ids; // count u32 link IDs referencing lnkd entries
};

// Timeline data (tlnd)
// Ghidra: fmod_musicplayer.exe FUN_004c1160 (fmod_compositionentities.cpp @ 0x678).
// The timeline_id is a u32 used as a BucketHash key for timeline lookup.
struct FevMdTlnd {
    uint32_t timeline_id = 0;
};

// Condition match set (cms)
enum class FevConditionType_Cms : uint8_t {
    ON_THEME = 0,
    ON_CUE = 1,
    NO_THEME = 2,                  // no theme is playing (fmod_event.dll 4.32.06 0x10005ae0)
};

struct FevMdCms {
    FevConditionType_Cms condition_type = FevConditionType_Cms::ON_THEME;
    uint32_t theme_id = 0;
    uint32_t cue_id = 0;
};

// Condition parameter (cprm)
enum class FevConditionType_Cprm : uint8_t {
    EQUAL_TO = 0,
    GREATER_THAN = 1,
    GREATER_THAN_INCLUDING = 2,
    LESS_THAN = 3,
    LESS_THAN_INCLUDING = 4,
    BETWEEN = 5,
    BETWEEN_INCLUDING = 6,
};

// A <ParameterCondition>: <Test> in the low byte of the u16, <Negated> in the high
// byte (Designer 4.32 builds: Negated 1 turns test 5 into 0x105). The values are the
// float <FirstArgument>/<SecondArgument> bit patterns.
struct FevMdCprm {
    FevConditionType_Cprm condition_type = FevConditionType_Cprm::EQUAL_TO;
    uint8_t negated = 0;
    uint32_t param_id = 0;
    uint32_t value_1 = 0;
    uint32_t value_2 = 0;  // Padding if comparison needs only one operand
};

// A single music data chunk (type tag + parsed body)
struct FevMusicDataChunk;

struct FevMusicDataItem {
    uint32_t total_length = 0; // includes the 4-byte length field itself
    std::vector<FevMusicDataChunk> chunks;
};

struct FevMusicDataChunk {
    std::string type; // 4-char tag: "comp", "sett", "thms", etc.

    // The body, depending on type. For container types ("comp","thms","cues","scns",
    // "prms","sgms","smps","smpf","lnks","tlns") body is nested music_data.
    // For leaf types, one of the specific structs.
    // For simple u16 headers (thmh, scnh, prmh, sgmh, lnkh, lfsh, tlnh) we store a u16.
    // For prmd we store a u32.

    // We use a variant for all known chunk types.
    // Nested music data stored as vector of items.
    std::variant<
        std::vector<FevMusicDataItem>,  // Container types (comp, thms, cues, scns, prms, sgms, smps, smpf, lnks, tlns)
        FevMdSett,                      // sett
        uint16_t,                       // thmh, scnh, prmh, sgmh, lnkh, lfsh, tlnh
        FevMdThmd,                      // thmd
        FevMdEntl,                      // entl
        FevMdScnd,                      // scnd
        uint32_t,                       // prmd
        FevMdSgmd,                      // sgmd (note: also contains nested music data in sgmd_nested_items)
        FevMdSmph,                      // smph
        FevMdStr,                       // str
        FevMdSmp,                       // smp
        FevMdSmpm,                      // smpm
        FevMdLnkd,                      // lnkd
        FevMdLfsd,                      // lfsd
        FevMdTlnd,                      // tlnd
        std::monostate,                 // cond container (now stored as items vector) / unused
        FevMdCms,                       // cms
        FevMdCprm                       // cprm
    > body;

    // sgmd contains nested music data after its fixed fields; stored here
    std::vector<FevMusicDataItem> sgmd_nested_items;
};

// Top-level music data: a sequence of items parsed until end-of-stream
struct FevMusicData {
    std::vector<FevMusicDataItem> items;
    // Set when the music data does not parse as well-formed nested items (seen only
    // in a community-edited music_global.fev whose "comp" length is 12 bytes short;
    // the FMOD runtime reads music items one after another and tolerates it). The
    // bytes are then kept here verbatim, `items` is empty, and parse_error says why.
    std::vector<uint8_t> unparsed;
    std::string parse_error;
};

// ---------------------------------------------------------------------------
// Top-level FEV file
// ---------------------------------------------------------------------------

struct FevFile {
    // FEV1: the header version word. RIFF: the FMT version word. 1.10.64's files are
    // 0x00400000; the RIFF files of Designer 4.36+ 0x00450000.
    uint32_t version = 0;

    // FEV header bytes 8–15: pre-computed name-pool allocation hints (version >=
    // 0x2e0000 for the first, >= 0x320000 for the second). fev_compute_name_pool_sizes
    // (fev_convert.h) reproduces Designer's values.
    // Despite their prior naming as "checksums", these are NOT hashes.
    //
    // RE of fmod_event.dll EventProjectI_loadFromBuffer (Ghidra):
    //   sound_def_names_pool_size (bytes 8–11):
    //     Read at 0x1002c196 (cond: version >= 0x2E0000; LU = 0x400000 → read).
    //     Passed to SoundBank_StoreFevChecksum @ 0x10035780 as param_1.
    //     That function stores it at SoundBank+4, then calls FUN_10004270(allocator,
    //     param_1_as_size, ...) — i.e. uses the value solely as a malloc size for
    //     the sound definition name string pool.  No comparison/validation occurs.
    //
    //   waveform_names_pool_size (bytes 12–15):
    //     Seeked past entirely at 0x1002c1c6 (cond: version >= 0x320000).
    //     Completely unused at runtime for LU's FEV version.
    //
    // Values scale with content: e.g. ambience_racing.fev sd=40 wv=48,
    // ambience_spaceship.fev sd=3264 wv=4040.  They represent total byte lengths
    // of the respective name string pools, baked in at FEV write time by FMOD Designer.
    uint32_t sound_def_names_pool_size = 0;  // Allocation hint for sounddef name strings
    uint32_t waveform_names_pool_size  = 0;  // Allocation hint for waveform name strings (unused at runtime)

    std::vector<FevManifestEntry> manifest;
    std::string project_name;
    std::vector<FevBank> banks;
    FevEventCategory root_category;
    std::vector<FevEventGroup> event_groups;
    std::vector<FevSoundDefinitionConfig> sound_definition_configs;
    std::vector<FevSoundDefinition> sound_definitions;
    std::vector<FevReverbDefinition> reverb_definitions;
    FevMusicData music_data;

    // Set when the source file was RIFF-wrapped (magic "RIFF"/"FEV ") rather
    // than flat FEV1 (magic "FEV1"). fev_write() dispatches on this: a RIFF-origin
    // file is written back through the RIFF container path (reproducing STRR,
    // EPRP, LANG, per-language checksums and chunk framing), a FEV1-origin file
    // through the flat path. The two paths are byte-perfect for their own origin.
    bool is_riff = false;
    FevRiffData riff; // populated only when is_riff
    // RIFF (v>=0x410000): the language count stored after the bank count in LGCY
    // (the length of every bank's lang_checksums).
    uint32_t riff_bank_lang_count = 1;
};
} // namespace lu::assets
