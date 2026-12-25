#pragma once
#include "lego/lxfml/lxfml_types.h"

#include <string>

namespace lu::assets {

// Regenerate LXFML XML text from the typed model, in the style most files use: v4/v5
// floats with 17 significant digits, the usual attribute order per element, two-space
// indentation, and the file's line ending ("\r\n", or "\r\r\n" when
// uses_double_cr_line_endings). v2 Models files use fixed 8-decimal floats and
// alphabetical attributes, matching all 6 corpus samples.
//
// Of 4,342 different files of all clients, 3,601 come back byte for byte; the rest come back with the
// same content in another spelling (attribute order, tabs, " />", numbers by hand). To keep
// a file's exact bytes, edit its XmlDocument (common/xml) instead. Content listed in
// LxfmlFile::unmodeled is not written.
std::string lxfml_write(const LxfmlFile& lxfml);

} // namespace lu::assets
