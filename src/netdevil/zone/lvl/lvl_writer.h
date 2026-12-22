#pragma once

#include "netdevil/zone/lvl/lvl_types.h"
#include <vector>
#include <cstdint>
#include <string>

namespace lu::assets {

std::vector<uint8_t> lvl_write(const LvlFile& lvl);

// The config string that is written for `config`: `text`, the string as it was read, while
// it still parses to `config`, else one rebuilt from `config` ("key=type:value" lines).
// Throws std::invalid_argument for a value the client would read differently.
std::string lvl_config_text(const std::string& text, const std::vector<LdfEntry>& config);

} // namespace lu::assets
