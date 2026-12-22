#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>
#include <stdexcept>

namespace lu::assets {

// LU Triggers XML parser.
// Zone trigger volumes reference XML files that define enter/exit/etc events
// and the commands those events execute (update missions, play effects, etc).
//
// Format:
//   <triggers nextID="5">
//     <trigger id="4" enabled="1">
//       <event id="OnEnter">
//         <command id="updateMission" target="target" args="exploretask,1,1,1,AG_POI_RESEARCH" />
//       </event>
//     </trigger>
//   </triggers>

struct LuTriggersError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Read by the client's LWOTriggerCommand::ReadFromXml (0x0107f370): id and target are
// required (the command is dropped without them); targetName and args are optional.
struct LuTriggerCommand {
    std::string id;
    std::string target;
    bool has_target_name = false;  // 687/3921 corpus commands
    std::string target_name;
    bool has_args = true;          // absent on 188/3921
    std::string args;

    bool operator==(const LuTriggerCommand&) const = default;
};

struct LuTriggerEvent {
    std::string id;
    std::vector<LuTriggerCommand> commands;

    bool operator==(const LuTriggerEvent&) const = default;
};

struct LuTrigger {
    uint32_t id = 0;
    bool enabled = false;  // the client reads an integer; non-zero is enabled
    std::vector<LuTriggerEvent> events;

    bool operator==(const LuTrigger&) const = default;
};

// LevelTriggerManager::ReadTriggersXml (0x01089780) reads nextID, then each <trigger>
// through LWOTriggerDefinition::ReadFromXml (0x010867f0: id, enabled, <event>s).
struct LuTriggersFile {
    uint32_t next_id = 0;
    std::vector<LuTrigger> triggers;

    // What the source held that this model does not (element and attribute paths,
    // text, bad numbers). Empty for every corpus file; lutriggers_write drops these.
    std::vector<std::string> unmodeled;

    bool operator==(const LuTriggersFile&) const = default;
};
} // namespace lu::assets
