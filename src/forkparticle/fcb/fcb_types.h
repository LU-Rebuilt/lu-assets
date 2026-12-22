#pragma once

#include "forkparticle/psb/psb_types.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct FcbError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// One force: its name in the editor and the 0x20-byte point force a .psb also stores.
struct FcbForce {
    // char[32]: the name, its NUL, then whatever was in the editor's stack buffer (code
    // and heap addresses in every shipped file). Kept so the file comes back unchanged.
    std::array<uint8_t, 32> name_raw{};
    PsbForce force;

    std::string name() const;
    void set_name(const std::string& s);  // zero-fills the rest; throws FcbError past 31 bytes
};

// Fork Particle force export (.fcb): the point forces of one effect, saved from the
// particle editor. The client has no ".fcb" string and never reads these files; the
// forces it uses are the ones inside each .psb.
struct FcbFile {
    std::vector<FcbForce> forces;

    // The editor writes the file in text mode, so on disk every 0x0A byte of the data is
    // preceded by a 0x0D. False only for a file that holds a bare 0x0A, i.e. one that was
    // written as plain binary.
    bool text_mode = true;
};

} // namespace lu::assets
