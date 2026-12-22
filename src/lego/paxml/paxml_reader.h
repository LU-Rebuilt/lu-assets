#pragma once
#include "lego/paxml/paxml_types.h"

#include <span>

namespace lu::assets {

// Throws PaxmlError if the file is not a <PAXML> document.
PaxmlFile paxml_parse(std::span<const uint8_t> data);

} // namespace lu::assets
