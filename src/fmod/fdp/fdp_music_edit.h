#pragma once
// Changing a FEV's interactive music: the model of fdp_music.h back into the file, and
// new, copied and removed objects in it.

#include "fmod/fdp/fdp_music.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lu::assets {

// The chunks that Designer writes for this music: with counts, the sorted list of file names
// and the lists of links worked out from the model. Throws FevError when something the format
// needs is missing or too large.
FevMusicData fdp_music_data(const FdpMusic& music);

// Puts the music into the file, after fdp_tidy_music(). Throws FevError with what
// fdp_music_problems() found, and then changes nothing.
void fdp_set_music(FevFile& fev, FdpMusic music);

// Designer's orders: cues and parameters by name, everything else by id. Every segment gets its
// (perhaps empty) list of links, and a segment without files the length 0.
void fdp_tidy_music(FdpMusic& music);

// Numbers that point to nothing, twice the same number, or more than one condition on a link or
// start segment (FMOD does not load that).
std::vector<std::string> fdp_music_problems(const FdpMusic& music);

// ── finding ─────────────────────────────────────────────────────────────────

FdpMusicSegment* fdp_segment(FdpMusic& music, uint32_t id);  // nullptr: there is none
FdpMusicTheme* fdp_theme(FdpMusic& music, uint32_t id);
FdpMusicLink* fdp_link(FdpMusic& music, uint32_t id);
const FdpMusicSegment* fdp_segment(const FdpMusic& music, uint32_t id);
const FdpMusicTheme* fdp_theme(const FdpMusic& music, uint32_t id);
const FdpMusicLink* fdp_link(const FdpMusic& music, uint32_t id);
uint32_t fdp_link_start(const FdpMusic& music, uint32_t link);  // the segment it leaves; 0: none
// Which theme each cue plays: FMOD 4.32.06 only looks at the scene with the number 1, and takes
// the first entry of a cue there. The order means nothing else to it. nullptr: there is none, and
// then no cue does anything.
constexpr uint32_t FDP_SCENE = 1;
const FevMdScnd* fdp_scene(const FdpMusic& music);
uint32_t fdp_cue_theme(const FdpMusic& music, uint32_t cue);    // in that scene; 0: none

// ── new objects ─────────────────────────────────────────────────────────────
// Each returns the id of the new object: one more than the highest of its kind, as Designer
// counts. (Designer never uses the id of a deleted object again; a FEV does not say which
// those are.)

uint32_t fdp_add_cue(FdpMusic& music, const std::string& name, uint32_t theme = 0);
uint32_t fdp_add_parameter(FdpMusic& music, const std::string& name);
uint32_t fdp_add_timeline(FdpMusic& music);
// Sequenced, queued, free.
uint32_t fdp_add_theme(FdpMusic& music);
// 4/4 at 120 beats a minute, without files.
uint32_t fdp_add_segment(FdpMusic& music, uint32_t theme);
// At the segment's end, without a condition, with the lowest priority.
uint32_t fdp_add_link(FdpMusic& music, uint32_t from, uint32_t to);

// The copy leads where the first one leads, but nothing leads to it. It starts and ends its
// theme if the first one does.
uint32_t fdp_copy_segment(FdpMusic& music, uint32_t segment);
// With its segments and the links that leave them; those within the theme stay within the copy.
uint32_t fdp_copy_theme(FdpMusic& music, uint32_t theme);

// ── changes that others follow ──────────────────────────────────────────────

// Which theme a cue plays; 0: none. A new cue comes last in the scene.
void fdp_set_cue_theme(FdpMusic& music, uint32_t cue, uint32_t theme);
// It leaves the start and end segments of its theme.
void fdp_move_segment(FdpMusic& music, uint32_t segment, uint32_t theme);
void fdp_set_start_segment(FdpMusic& music, uint32_t segment, bool start);  // last in priority
void fdp_set_end_segment(FdpMusic& music, uint32_t segment, bool end);
// It leaves another segment, with the lowest priority there.
void fdp_set_link_start(FdpMusic& music, uint32_t link, uint32_t from);

// ── removing ────────────────────────────────────────────────────────────────
// What points to the object goes too: links to and from a segment, a theme's segments, a cue's
// place in the scene. A link or start segment that asks for a theme or cue that is gone could
// never be taken again, so it goes; one that asks for a parameter loses only that condition.

void fdp_remove_cue(FdpMusic& music, uint32_t cue);
void fdp_remove_parameter(FdpMusic& music, uint32_t parameter);
void fdp_remove_timeline(FdpMusic& music, uint32_t timeline);
void fdp_remove_theme(FdpMusic& music, uint32_t theme);
void fdp_remove_segment(FdpMusic& music, uint32_t segment);
void fdp_remove_link(FdpMusic& music, uint32_t link);

// ── how the music looks as a drawing ────────────────────────────────────────

// Where each segment goes in its theme: a theme reads left to right in the order its music
// plays. Start segments are the first column, every other segment is one column right of the
// first segment that leads to it, and each further branch gets a row of its own. Segments that
// no start segment leads to come below.
struct FdpMusicCell {
    int col = 0, row = 0;
};
std::map<uint32_t, FdpMusicCell> fdp_music_layout(const FdpMusic& music);

} // namespace lu::assets
