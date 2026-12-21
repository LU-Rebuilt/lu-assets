#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// Gamebryo Animation Tool project settings (.settings).
//
// The Gamebryo Animation Tool saves this file next to an actor's .kfm
// (<kfm base name>.settings). It holds the tool's own project state: how the
// sequences and sequence groups are arranged in folders in its project tree,
// per-sequence keyboard bindings for the interactive preview, a few view
// settings, and the PhysX preview settings. The actor's real animation data
// (sequence IDs, .kf files, transitions, groups) lives in the .kfm. The game
// client has no reader for this file.
//
// Layout source: the Animation Tool's C# source (Gamebryo 2.6 SDK,
// ProjectData._Save/_Load and ProjectTreeNode.Write/Read). It is written with
// .NET's BinaryWriter, so:
//   - every string is a 7-bit-encoded length (one byte when < 128, more when
//     longer) followed by that many UTF-8 bytes;
//   - bool is one byte; int/uint 4 bytes; long 8 bytes; double 8 bytes;
//     all little-endian.
// The tool keeps its float settings as float and widens them to double when
// saving, so every double in a real file is exactly a float value.
//
// Layout (version 2.2.2 and later; LU's files are 2.3.0 and 2.2.2):
//   string  version                 tool's Gamebryo version, "2.3.0" / "2.2.2"
//   int32   up_axis                 0 = Z up, 1 = Y up
//   string  background_filename     "" = the tool's default background
//   double  background_height
//   uint32  idle_sequence_id        0xFFFFFFFF = none chosen
//   string  image_subfolder
//   node    sequence folder root    (type 1, text "Sequences")
//   node    group folder root       (type 4, text "Sequence Groups")
//   int32   binding count, then per binding (SeqInputInfo):
//             int32 sequence_id, bool sync, int64 key code,
//             string key text, string modifier text
//   int32   group binding count, then per group:
//             int32 group_id, then a binding table as above
//   -- only when the tool was running with PhysX present:
//   bool    debug_enabled
//   double  debug_scale, timestep, gravity_x, gravity_y, gravity_z,
//           ground_friction, ground_bounce, force_power
//   int32   physical sequence count, then that many uint32 sequence IDs
//   double  force_exponent
//
// A node is: int32 type, string text, then
//   - Sequence (3) / SequenceGroup (6): uint32 sequence / group ID;
//   - folder types (1, 2, 4, 5): int32 child count and the child nodes;
//   - any other type: nothing more.
//
// The tool opens the file with File.OpenWrite, which does not truncate: a save
// that is shorter than the file already on disk leaves the end of the older
// file behind. Such bytes are kept in SettingsFile::stale_tail.

// Version "a.b.c" as a comparable number, up to four parts of 0..99 each
// (MUtility.GetVersionFromString in the tool); -1 when it is not a version.
inline long settings_version_number(const std::string& v) {
    long out = 0;
    int parts = 0;
    size_t i = 0;
    while (i <= v.size() && parts < 4) {
        size_t j = v.find('.', i);
        if (j == std::string::npos) j = v.size();
        long n = 0;
        if (j == i) return -1;
        for (size_t k = i; k < j; ++k) {
            if (v[k] < '0' || v[k] > '9') return -1;
            n = n * 10 + (v[k] - '0');
            if (n > 99) return -1;
        }
        out = out * 100 + n;
        ++parts;
        i = j + 1;
    }
    if (i <= v.size()) return -1; // more than four parts
    while (parts < 4) { out *= 100; ++parts; }
    return out;
}

struct SettingsError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ProjectTreeNode.NodeType in the Animation Tool.
enum class SettingsNodeType : int32_t {
    CharacterModelRoot = 0,
    SequenceFolderRoot = 1,
    SequenceFolder = 2,
    Sequence = 3,
    SequenceGroupFolderRoot = 4,
    SequenceGroupFolder = 5,
    SequenceGroup = 6,
    SequenceIDOverviewRoot = 7,
    GroupIDOverviewRoot = 8,
    InteractivePreviewRoot = 9,
    TransitionsPreviewRoot = 10,
};

// One node of the tool's project tree.
struct SettingsNode {
    int32_t type = 0; // SettingsNodeType

    // Folder name, or for Sequence / SequenceGroup nodes the name the tool showed
    // when it saved (on load the tool takes the name from the .kfm instead).
    std::string text;

    // Sequence: the sequence ID (KFM sequence id). SequenceGroup: the group ID.
    // Not stored for other node types.
    uint32_t id = 0;

    // Child nodes; stored only for folder types.
    std::vector<SettingsNode> children;

    bool is_folder() const {
        return type == 1 || type == 2 || type == 4 || type == 5;
    }
    bool has_id() const { return type == 3 || type == 6; }
};

// Keyboard binding of one sequence in the interactive preview (SeqInputInfo).
struct SettingsInputBinding {
    uint32_t sequence_id = 0;
    uint8_t sync = 0;          // bool; kept as the stored byte
    int64_t key_code = 0;      // System.Windows.Forms.Keys value; 0 = none
    std::string key_text;      // key name shown by the tool; "" = none
    std::string modifier_text; // modifier name; "" = none
};

// Bindings used while a sequence group is active (GrpSeqInputInfo).
struct SettingsGroupInputBindings {
    uint32_t group_id = 0;
    std::vector<SettingsInputBinding> bindings;
};

// PhysX preview settings (ProjectData._SavePhysics).
struct SettingsPhysics {
    uint8_t debug_enabled = 0; // bool; kept as the stored byte
    double debug_scale = 1.0;
    double timestep = 0.01;
    double gravity_x = 0.0;
    double gravity_y = 0.0;
    double gravity_z = -9.8;
    double ground_friction = 0.3;
    double ground_bounce = 0.3;
    double force_power = 1.0;
    std::vector<uint32_t> physical_sequence_ids;
    double force_exponent = 1.0;
};

struct SettingsFile {
    std::string version = "2.3.0";
    int32_t up_axis = 1;                 // 0 = Z up, 1 = Y up
    std::string background_filename;
    double background_height = 0.0;
    uint32_t idle_sequence_id = 0xFFFFFFFF;
    std::string image_subfolder;

    SettingsNode sequences{1, "Sequences", 0, {}};
    SettingsNode sequence_groups{4, "Sequence Groups", 0, {}};

    std::vector<SettingsInputBinding> input_bindings;
    std::vector<SettingsGroupInputBindings> group_input_bindings;

    // Present when the file has a physics block (the tool appends it only when it
    // ran with PhysX). The reader takes the bytes after the group bindings as a
    // physics block whenever enough of them remain, as the tool does.
    std::optional<SettingsPhysics> physics;

    // Bytes after the last field: the end of an older, longer save that the tool
    // did not truncate. Not part of the tool's data. Clear it to write the file a
    // truncating save would have produced.
    std::vector<uint8_t> stale_tail;
};
} // namespace lu::assets
