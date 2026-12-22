#pragma once

#include "netdevil/common/ldf/ldf_types.h"
#include "common/binary_writer/binary_writer.h"

#include <string>
#include <vector>

namespace lu::assets {

// The value text an entry is written with: raw_value, after checking that `value` is
// what raw_value parses to. An entry whose two disagree (one was edited, the other not)
// throws std::invalid_argument instead of silently writing one and dropping the other.
std::string ldf_value_text(const LdfEntry& e);

// Serialize LDF entries back to the text format used in LVL config strings
// ("key=type:value" lines), each value as ldf_value_text gives it. Throws
// std::invalid_argument for a line break, or '=' in a key.
std::string ldf_write_text(const std::vector<LdfEntry>& entries);

// Write binary LDF config (LUZ waypoint format): u32 count + (u1_wstr key + u1_wstr value) pairs.
void ldf_write_binary(BinaryWriter& w, const LdfConfig& config);

} // namespace lu::assets
