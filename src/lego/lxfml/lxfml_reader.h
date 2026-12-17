#pragma once
#include "lego/lxfml/lxfml_types.h"

namespace lu::assets {

struct XmlDocument;

// Parse LXFML from raw XML data (UTF-8 encoded). Throws LxfmlError when the XML is
// malformed or the root is not <LXFML>. Content the typed model doesn't hold is listed
// in LxfmlFile::unmodeled rather than dropped silently.
LxfmlFile lxfml_parse(std::span<const uint8_t> data);

// The same, from a lossless XML tree (common/xml/xml_doc.h). An editor that must keep
// a file's exact formatting edits that tree; lxfml_write regenerates the file instead.
LxfmlFile lxfml_parse(const XmlDocument& doc);

} // namespace lu::assets
