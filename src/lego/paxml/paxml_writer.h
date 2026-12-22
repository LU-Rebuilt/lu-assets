#pragma once
#include "lego/paxml/paxml_types.h"

#include <vector>

namespace lu::assets {

// Writes one tag per line. The shipped files are laid out by hand, so the text differs; the content does not. To keep the text as it is, edit the XmlDocument (common/xml) instead.
std::vector<uint8_t> paxml_write(const PaxmlFile& f);

} // namespace lu::assets
