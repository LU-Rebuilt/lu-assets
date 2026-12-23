#pragma once
// nif_texture.h — the pictures of a NIF: those inside it, the files it names, and how they lie on a shape.

#include "gamebryo/nif/nif_scene_anim.h"
#include "microsoft/dds/dds_pixels.h"

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace lu::assets {

// The picture in a NiPixelData or NiPersistentSrcTextureRendererData block (NifTextureRef::pixel_data_ref).
// Throws NifError for a block of another kind, a palette, and pixel formats LU's files don't have.
DdsImage nif_embedded_texture(const NifFile& nif, int32_t block);

// Finds the files. A NIF names a texture by its file name alone. Here that is the file of this name beside
// the model or in its textures folder, else the one below `res` whose folder is closest to the model's; a
// name with another ending is also tried as .dds. (Upper and lower case count as equal.)
class NifTextureFinder {
public:
    // root: the client's res folder, or anything; found by itself above a model when it is empty.
    explicit NifTextureFinder(std::filesystem::path root = {}) : root_(std::move(root)) {}
    std::optional<std::filesystem::path> find(const std::filesystem::path& model, const std::string& name);

private:
    std::filesystem::path root_;
    bool listed_ = false;
    std::multimap<std::string, std::filesystem::path> files_;  // by lower-case name
};

// How texture coordinates change: u' = m[0] u + m[1] v + m[2], v' = m[3] u + m[4] v + m[5]
// (NiTextureTransform::UpdateMatrix 0x0123cce0). `moved`: what a controller sets, or nullptr.
std::array<float, 6> nif_texture_matrix(const NifTextureTransform& transform, const NifGeometryState::Texture* moved = nullptr);

} // namespace lu::assets
