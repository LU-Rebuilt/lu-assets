#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace lu::assets {

// Translate an LDraw placement document (including MPD) to LXFML 5.0.
// mapping_xml is a trusted ldraw.xml table, or empty for basic bricks only.
// The callback receives slash-separated model paths relative to the source
// root. The caller enforces filesystem containment and throws if unavailable.
// No DAT part geometry is loaded. Resolve designs against the client separately.
// Supplying on_decal allows mapped printed parts to use their bare geometry.
// Called once per placement with the original DAT name and output part reference.
// Throws std::runtime_error if the model cannot be represented faithfully.
std::string ldraw_convert(std::string_view source, std::string_view mapping_xml,
                          std::function<std::string(std::string_view)> read_submodel = {},
                          std::function<void(std::string_view, unsigned)> on_decal = {});

} // namespace lu::assets
