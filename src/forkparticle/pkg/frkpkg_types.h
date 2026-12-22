#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct FrkPkgError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

enum class FrkPkgType : uint32_t {
    Peb = 1,      // the effect, as a .peb file
    Model = 4,    // a DirectX .x model
    Texture = 7,  // a .tga image
};

struct FrkPkgEntry {
    // char[32]: the file name, its NUL, then leftovers of the editor's buffer.
    std::array<uint8_t, 32> name_raw{};
    FrkPkgType type = FrkPkgType::Peb;
    // The file, with the padding up to the next multiple of 32 bytes. The package does not
    // store the file's own length.
    std::vector<uint8_t> data;

    std::string name() const;
    void set_name(const std::string& s);  // zero-fills the rest; throws past 31 bytes

    // The file without its padding, for extracting it: text models end at their last
    // character, .tga files at their footer. Other data is returned as stored.
    std::vector<uint8_t> file() const;
};

// Fork Particle package (.pkg): an effect saved from the particle editor together with the
// textures and models it uses. Not read by the client.
struct FrkPkgFile {
    std::vector<FrkPkgEntry> entries;  // the .peb first, then models, then textures
};

} // namespace lu::assets
