#pragma once
#include "fmod/fev/fev_types.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace lu::assets {

// How the 1.10.64 client finds events, and what in a project makes it lose them.
//
// It loads a fixed list of .fev files when it starts: all of NDAudio, but of the VO folders only
// that of the audio language. It asks FMOD for every event in them and keeps a table from GUID to
// event. From then on it only uses GUIDs, so names and places of events and groups can change as
// long as the GUID stays. All of the game's audio stays off when
//  - an event is directly in the first category, "master";
//  - two events have the same GUID, in one file or in two;
//  - FMOD cannot tell it about an event by its path, which two events with the same path risk;
//  - a file of the list is missing or cannot be read.

// "{3b37b5fb-524e-4eef-85f8-90618b15085b}": as the client's database and tables write a GUID.
// The first three parts are numbers, stored with their low byte first.
std::string fev_guid_text(std::span<const uint8_t, 16> guid);

struct FevEventId {
    std::array<uint8_t, 16> guid{};
    std::string path;  // "Group/Subgroup/Event"
};
// All events, each group's subgroups before its own events, as fmod_tree() has them.
std::vector<FevEventId> fev_event_ids(const FevFile& fev);

// Another project that the client loads too.
struct FevLoadedBeside {
    std::string file;
    std::vector<FevEventId> events;
};

struct FevGameProblem {
    enum Kind {
        IN_MASTER,       // no category below the first one
        SAME_GUID,       // `other`: the path of the event that has it already
        GUID_IN_FILE,    // `other`: that event's path, `file`: its file
        SAME_PATH,
        // "NDAudioMixerProgram" has to be a text and "NDAudioMixerProgramAOE" a number with a
        // fraction, as they are on all of the client's events. `other`: the property.
        PROPERTY_TYPE,
    } kind;
    std::string path;  // the event's
    std::string other, file;
};
// Nothing in any file of the 1.10.64 client, nor in the 1.11 pre-release.
std::vector<FevGameProblem> fev_game_check(const FevFile& fev, std::span<const FevLoadedBeside> others = {});

// Whether two files are the same one in two languages, such as VO/French/VO.fev and
// VO/German/vo.fev. These have the same GUIDs; the client loads one of them.
bool fev_other_language(const std::filesystem::path& a, const std::filesystem::path& b);

} // namespace lu::assets
