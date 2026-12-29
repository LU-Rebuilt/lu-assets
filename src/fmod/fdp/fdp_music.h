#pragma once
#include "fmod/fev/fev_types.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace lu::assets {

// A FEV's interactive music data (FevFile::music_data, the "comp" item tree) read
// into the shape of FMOD Designer's <Composition>: the objects Designer builds those
// chunks from. fdp_write uses it to write the project's Composition.
//
// The chunk tree, as Designer 4.32 writes it:
//   comp
//     sett                          MusicSettings
//     cues  > entl                  CueRepository (ids + names)
//     prms  > prmh, prmd*, entl     ParameterRepository (ids, then ids + names)
//     lnks  > lnkh, lnk*(lnkd, cond), lfsh, lfsd*
//                                   ExtLinkRepository; lfsd lists each start
//                                   segment's links in <Weight> order (highest first)
//     tlns  > tlnh, tlnd*           TimelineRepository
//     sgms  > sgmh, sgmd*(smps > smph, smp*), smpf > str, smpm
//                                   SegmentRepository; smp = each file's (bank, FSB
//                                   sample), str = all music file names sorted, smpm =
//                                   (segment, file #, str index) per segment file
//     thms  > thmh, thm*(thmd, cond per start segment)
//                                   ThemeRepository
//     scns  > scnh, scnd*           SceneRepository (CueSheet = cue, theme pairs)

struct FdpMusicCondition {
    bool is_parameter = false;   // cprm (<ParameterCondition>) or cms (<MusicStateCondition>)
    FevMdCms cms;
    FevMdCprm cprm;
};

struct FdpMusicLink {
    FevMdLnkd lnkd;
    std::vector<FdpMusicCondition> condition;   // empty: <Condition/>
};

struct FdpMusicSegment {
    FevMdSgmd sgmd;
    FevSamplePlaybackMode play_mode = FevSamplePlaybackMode::SEQUENTIAL;
    std::vector<FevMdSmp> samples;    // per file: the bank and FSB sample it was built into
    std::vector<std::string> files;   // per file: its name (from smpf)
};

struct FdpMusicTheme {
    FevMdThmd thmd;
    // One condition per start segment, in thmd.start_sequence_ids order.
    std::vector<std::vector<FdpMusicCondition>> start_conditions;
};

struct FdpMusic {
    bool present = false;   // the FEV has a non-empty "comp"
    bool has_settings = false;
    FevMdSett settings;
    std::vector<std::pair<uint32_t, std::string>> cues;
    std::vector<std::pair<uint32_t, std::string>> parameters;
    std::vector<FdpMusicLink> links;
    std::map<uint32_t, std::vector<uint32_t>> links_from;   // start segment -> link ids, by weight
    std::vector<uint32_t> timelines;
    std::vector<FdpMusicSegment> segments;
    std::vector<FdpMusicTheme> themes;
    std::vector<FevMdScnd> scenes;
    // Segment files the FEV has no name for (older FEVs store none); each is named
    // so that it sorts where its sample sits in the bank (see fdp_music_model).
    size_t unnamed_files = 0;
    // The FEV has the list of the segments' file names (smpf).
    bool names_files = true;
};

// Throws FevError when the chunk tree does not have the shape above (or the music
// data did not parse: FevMusicData::unparsed).
FdpMusic fdp_music_model(const FevFile& fev);

// The music files a FEV's segments play: the files a project needs besides its
// sound definitions' waveforms.
struct FdpMusicFile {
    std::string filename;
    std::string bank_name;
    uint32_t bank_sample_index = 0;
    // A length that gives every segment playing the file its length back: Designer
    // sets a segment's length (FevMdSgmd::length_seconds) to its longest file rounded
    // to whole beats, so a file shared by segments of different lengths takes the
    // shortest of them (a segment then gets its length from another of its files).
    float length_seconds = 0.0f;
    // The tempo of the segment length_seconds comes from. Designer rounds to the
    // nearest beat, so a file up to half a beat longer gives the same length.
    float beats_per_minute = 0.0f;
    // The longest the file can be and still give its segments their lengths: half a beat
    // more, less 10 ms. Without that margin a file passes when it is measured, and fails
    // once Designer has saved the project (see fdp_segment_seconds).
    double max_seconds() const {
        return beats_per_minute > 0.0f ? length_seconds + std::max(0.0, 30.0 / beats_per_minute - 0.01)
                                       : length_seconds;
    }
};
std::vector<FdpMusicFile> fdp_music_files(const FevFile& fev);

// The length Designer gives a segment whose longest file is this long: rounded to the
// nearest beat. When Designer saves a project after a build, it notes each file's length to
// 6 digits (<FileRef><Length>), and later builds start from that number; noted = true gives
// the length they get.
double fdp_segment_seconds(double file_seconds, double beats_per_minute, bool noted);

// Checks that files of these lengths (by name) give every segment the length the FEV has,
// both as measured and as noted by Designer. Returns a message for each segment that would
// get another length; segments with a file missing from the list are skipped.
std::vector<std::string> fdp_music_length_problems(const FevFile& fev,
                                                   const std::map<std::string, double>& file_seconds);

} // namespace lu::assets
