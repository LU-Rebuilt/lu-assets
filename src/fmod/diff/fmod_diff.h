#pragma once
#include "fmod/fev/fev_types.h"

#include <string>
#include <string_view>
#include <vector>

namespace lu::assets {

// Compares two FMOD event files (.fev), or two FMOD Designer projects (.fdp), object by
// object: events, sound definitions, music segments and so on are matched by name or ID,
// and each setting that differs is listed under a readable name.
// The two files may come from different FMOD versions: what LU's 4.32 (0x00400000) and
// 1.11's 4.36 (0x00450000) .fev files hold in different ways is compared by meaning.

struct FmodField {
    std::string name;
    std::string value;
    bool editor_only = false;   // kept by Designer for itself: it does not reach the .fev
    bool optional = false;      // not every format has it: compared only when both files do
    std::string same_as{};      // compared instead of value, when set: the ID behind a name
};

struct FmodNode {
    std::string kind;           // "event", "segment", ...
    std::string name;           // what to show
    std::string key;            // what to match by, within its parent and kind
    bool editor_only = false;
    std::vector<FmodField> fields;
    std::vector<FmodNode> children;
};

struct FmodChange {
    enum class Type { Changed, Added, Removed, Reordered };
    Type type = Type::Changed;
    std::string object;         // path of names, e.g. "event group a / event b"
    std::string field;          // empty when the whole object was added, removed or moved
    std::string before, after;
    bool editor_only = false;
    std::string kind{};         // the object's kind
    bool rounding = false;      // the numbers are the same to 6 digits, all that Designer saves
    bool filled_in = false;     // a setting only another Designer version has, at its usual value
};

FmodNode fmod_tree(const FevFile& fev);

// Throws FevError when the text is not a Designer project.
FmodNode fmod_tree_from_project(std::string_view fdp_xml);

// A setting that one file has on no object of a kind, and the other on most of them, comes from
// another Designer version. The value most objects have is marked filled_in, and editor only.
std::vector<FmodChange> fmod_diff(const FmodNode& before, const FmodNode& after);

// Music segments of a project whose built length depends on how a file's length was rounded.
// Designer makes a segment as long as its longest file, rounded to the nearest beat. When it
// saves a project it notes each file's length to 6 digits (<FileRef><Length>), and later
// builds use that, so a length right at half a beat can come out one beat longer than before.
struct FmodLengthRisk {
    std::string segment, file;
    std::string noted_length;   // as written in the project, in seconds
    double shorter = 0, longer = 0;  // the two lengths the segment can get, in seconds
};
std::vector<FmodLengthRisk> fmod_length_risks(std::string_view fdp_xml);

} // namespace lu::assets
