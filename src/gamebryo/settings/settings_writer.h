#pragma once
#include "gamebryo/settings/settings_types.h"

#include <vector>

namespace lu::assets {

// Serialize a SettingsFile in the Animation Tool's layout (see settings_types.h).
// Every field is written from the struct; stale_tail is appended last, so a file
// from settings_parse comes back byte for byte. Throws SettingsError for a
// version older than 2.2.2, a root of the wrong type, or a node type outside 0..10.
std::vector<uint8_t> settings_write(const SettingsFile& settings);

} // namespace lu::assets
