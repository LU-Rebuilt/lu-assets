#pragma once
#include "fmod/fev/fev_types.h"

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace lu::assets {

// Creating, deleting and moving the objects of an FMOD project so that the file comes out as FMOD
// Designer lays it out. Change the model with these functions, or by hand, then call
// fev_finish_edit once. How Designer orders and counts things was read off all 42 .fev files of
// the 1.10.64 client and the 42 of the 1.11 pre-release.
//
// Defaults of new objects are those of Designer: its manual where it names one, otherwise what
// its own example project has on objects nobody touched, otherwise what all files of the client
// have in common. fev_edit.cpp says which.

// ── whole files ─────────────────────────────────────────────────────────────

// What the manifest says about the content, counted.
std::map<FevManifestType, uint32_t> fev_manifest_counts(const FevFile& fev);

// Brings what a file notes about its own content in line with it, after `before` became `fev`:
//  - sound definition settings: one block for each distinct set, in the order of first use
//    (left alone if `before` was not laid out like that);
//  - the manifest and the name pool sizes, by the difference: a few files count objects that
//    are switched off and not in the file, and still do afterwards;
//  - whether an event is a simple one, where its sound comes from the game or did so before: such
//    an event is not;
//  - in RIFF files the string and curve point tables, to which new entries are added, and the
//    bank numbers of waveforms.
void fev_finish_edit(FevFile& fev, const FevFile& before);

// ── events ──────────────────────────────────────────────────────────────────

// 16 random bytes as a GUID of version 4, as all events have.
void fev_set_guid(FevEvent& event, std::array<uint8_t, 16> random);

// `version`: FevFile::version. A simple event has one sound, playing `definition`; a
// multi-track event has one empty layer. As in Designer it is in the category "master", which the
// game cannot do with (fev_game_check.h): give it another one.
FevEvent fev_new_simple_event(const std::string& name, uint16_t definition, uint32_t version);
FevEvent fev_new_event(const std::string& name, uint32_t version);

// Designer builds an event as a simple one when it is no more than one sound over its whole
// length, and stores a few numbers differently then. To be called after changing layers, the
// places of sounds, parameters or user properties. Does fev_set_fades too.
void fev_tidy_event(FevEvent& event);
// Sounds of a layer that lie over each other fade into each other.
void fev_set_fades(FevLayer& layer);

FevEventParameter fev_new_parameter(const std::string& name);
// The layer follows the event's primary parameter, if there is one.
FevLayer fev_new_layer(const FevEvent& event);
FevSoundInstance fev_new_sound(uint16_t definition);

// These keep the numbers of parameters and the counts of envelopes right. Without a parameter
// that was removed, its layers follow the primary one, and its effect curves are gone; when it
// was the primary one, the first of the others becomes that.
void fev_insert_parameter(FevEvent& event, size_t at, FevEventParameter parameter);
void fev_remove_parameter(FevEvent& event, size_t at);
void fev_move_parameter(FevEvent& event, size_t from, size_t to);
void fev_set_primary(FevEvent& event, size_t parameter);
int fev_primary(const FevEvent& event);  // -1: none
void fev_insert_layer(FevEvent& event, size_t at, FevLayer layer);
void fev_remove_layer(FevEvent& event, size_t at);

// ── effects ─────────────────────────────────────────────────────────────────

// One curve of an effect. Its values go from 0 to 1; the client's FMOD (4.32.06) makes a setting
// of its effect units of them: `minimum` + value * (`maximum` - `minimum`), or in equal steps of
// octaves, minimum * (maximum / minimum)^value, for the few with `octaves` whose mapping is 1.
struct FevEffectCurve {
    const char* name;
    const char* unit;
    float minimum, maximum;
    float start;             // a new curve's value
    bool octaves = false;    // can go by octaves; a new curve does
    uint32_t flags = 0;      // which one of the effect's it is, where the file says so by
    uint32_t flags2 = 0;     // these bits: channels, speakers
    float growth = 0;        // above 1: slow at first, (growth^value - 1) / (growth - 1) of the way
    double shown(double value, uint32_t mapping) const;
    double stored(double shown, uint32_t mapping) const;
};
struct FevEffectType {
    const char* name;        // Designer's; of a plugin effect also the file's
    uint32_t flags;          // FevEffectEnvelope::envelope_flags
    std::vector<FevEffectCurve> curves;
    bool in_designer = true; // else FMOD plays it, but Designer 4.32 does not offer it
    int only = 0;            // 2 or 3: Designer leaves it out of the .fev when the event is not 2D or 3D
};
// All effects that FMOD 4.32 has for a layer. LU's files only use Volume, Pitch, Pan, 3D Pan
// Level, Occlusion, FMOD Lowpass Simple and one FMOD Highpass.
const std::vector<FevEffectType>& fev_effect_types();
// Those of an envelope, or nothing for a plugin or curve that FMOD does not have.
const FevEffectType* fev_effect_type(const FevEffectEnvelope& envelope, const std::vector<FevEffectEnvelope>& layer);
const FevEffectCurve* fev_effect_curve(const FevEffectEnvelope& envelope, const std::vector<FevEffectEnvelope>& layer);

// What Designer calls the effect that an envelope belongs to.
std::string fev_effect_name(const FevEffectEnvelope& envelope, const std::vector<FevEffectEnvelope>& layer);

// The places of all envelopes of the effect that has this one, the first one first.
std::vector<size_t> fev_effect_envelopes(const FevLayer& layer, size_t envelope);
// A new effect's envelopes; their parent numbers count from the first one.
std::vector<FevEffectEnvelope> fev_new_effect(const FevEffectType& type, int parameter);
// `at`: before this envelope, which has to be an effect's first, or the end.
void fev_insert_effect(FevEvent& event, size_t layer, size_t at, std::vector<FevEffectEnvelope> envelopes);
std::vector<FevEffectEnvelope> fev_take_effect(FevEvent& event, size_t layer, size_t envelope);
// The curve follows another parameter of the event.
void fev_set_effect_parameter(FevEvent& event, size_t layer, size_t envelope, int parameter);

// ── sound definitions ───────────────────────────────────────────────────────

// Their names are paths, "/folder/name". The file has them in the order of the folders: a
// folder's folders by name, then its own definitions, oldest first.
size_t fev_definition_place(std::span<const std::string> names, const std::string& name);

FevSoundDefinitionConfig fev_new_definition_config(uint32_t version);
FevWaveform fev_new_waveform(const std::string& file, const std::string& bank, uint32_t sample, uint32_t length_ms);
FevWaveform fev_new_silence();  // "don't play"
FevWaveform fev_new_oscillator(FevOscillatorType type, float frequency);  // a tone that FMOD makes
// A sound that the game hands to FMOD when the event plays. The file only says that there is one.
FevWaveform fev_new_programmer_sound();

// Returns the place it got. The sounds of all events still play what they did.
size_t fev_insert_definition(FevFile& fev, FevSoundDefinition definition, const FevSoundDefinitionConfig& config);
// The sounds that play it go too.
void fev_remove_definition(FevFile& fev, size_t at);
// New names, by place. In another folder a definition gets another place.
void fev_rename_definitions(FevFile& fev, const std::map<size_t, std::string>& names);
// The number of sounds of events that play each definition.
std::vector<size_t> fev_definition_uses(const FevFile& fev);

// ── categories ──────────────────────────────────────────────────────────────

// Events name theirs by its path below the first one: "SFX/Creatures", or "master".
FevEventCategory fev_new_category(const std::string& name);
// Puts `to` for `from` in all events, and in the paths below it.
void fev_replace_category(FevFile& fev, const std::string& from, const std::string& to);

// ── reverb definitions ──────────────────────────────────────────────────────

// Designer's presets, "Off" to "Psychotic", by FMOD's numbers. The values that Designer has no
// settings for are those it always writes.
const std::vector<FevReverbDefinition>& fev_reverb_presets();
FevReverbDefinition fev_new_reverb(const std::string& name, const FevReverbDefinition& preset);
// Room LF and LF reference are in the file twice.
void fev_tidy_reverb(FevReverbDefinition& reverb);

// ── banks ───────────────────────────────────────────────────────────────────

FevBank fev_new_bank(const std::string& name, FevBankLoadMode mode, const FevFile& fev);

// The source files that a bank's samples were built from, as far as the project names them.
// `names`: the samples' names in the bank.
std::vector<std::string> fev_bank_sources(const FevFile& fev, const std::string& bank, std::span<const std::string> names);
// Designer orders a bank's samples by their files' paths.
size_t fev_sample_place(std::span<const std::string> sources, const std::string& file);
// Makes room for a sample at a place, or closes the gap of one that is gone.
void fev_sample_inserted(FevFile& fev, const std::string& bank, uint32_t at);
void fev_sample_removed(FevFile& fev, const std::string& bank, uint32_t at);
void fev_set_bank_checksum(FevFile& fev, const std::string& bank, std::array<uint32_t, 2> checksum);

} // namespace lu::assets
