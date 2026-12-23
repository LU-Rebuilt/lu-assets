#pragma once
// nif_scene_anim.h — a model in motion: the animations a NIF carries itself (time controllers on its
// nodes and properties, which the game runs as soon as the model is there), sequences of .kf files, and
// skins that follow their bones.
//
// Timing is NiTimeController's in the 1.10.64 client: ComputeScaledTime 0x0116e590, and
// DontDoUpdate 0x0040fc60 for which controllers run. What they set: NiVisController::Update
// 0x012441c0, NiMaterialColorController::Update 0x01246a20, NiAlphaController::Update 0x011c69e0,
// NiTextureTransformController::Update 0x01244880.

#include "gamebryo/nif/nif_geometry.h"
#include "gamebryo/nif/nif_types.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace lu::assets {

// The time fields every controller has.
struct NifControllerClock {
    enum class Cycle { Loop = 0, Reverse = 1, Clamp = 2 };  // Reverse: there and back
    uint16_t flags = 0;
    float frequency = 1, phase = 0, start = 0, stop = 0;

    Cycle cycle() const { return static_cast<Cycle>(flags >> 1 & 3); }
    bool backwards() const { return flags & 0x10; }
    // Not one that waits for a controller manager (0x20), which plays it from a .kf file
    bool runs() const { return (flags & 0x08) && !(flags & 0x20); }
    // The time in the keys, `seconds` after the controller started. (With flag 1 clear it follows the
    // game's own clock instead: the same motion at another point.)
    float key_time(float seconds) const;
    float length() const;           // of one round in seconds; 0 when it stands still
};

// What the controllers make of one NiTriShape or NiTriStrips.
struct NifGeometryState {
    std::array<float, 16> world{};  // from the geometry's own space to the model's; column by column
    bool visible = true;            // by the flags of the node and of all above it
    bool has_material = false;
    bool material_moves = false;    // a controller sets a color or the alpha
    std::array<float, 3> ambient{}, diffuse{}, specular{}, emissive{};
    float alpha = 1;
    struct Texture {
        uint32_t slot = 0;          // as in NiTexturingProperty: 0 base, 1 dark, 2 detail, 3 gloss, 4 glow, ...
        bool shader_map = false;    // the slot is one of the shader maps instead
        // Not set: as in the file. See nif_texture_matrix (nif_texture.h). turn: radians
        std::optional<float> move_u, move_v, turn, scale_u, scale_v;
    };
    std::vector<Texture> textures;  // the ones a controller moves
};

struct NifPose {
    std::map<uint32_t, NifGeometryState> geometry;   // by the geometry node (NifExtractedMesh::node_block)
    std::map<uint32_t, std::array<float, 16>> nodes; // every node's own space to the model's
};

class NifScenePlayer {
public:
    explicit NifScenePlayer(const NifFile& nif);

    // Play a sequence of a .kf file on top of the file's own animations. It finds its nodes by name.
    // Returns the names it does not find. Throws NifError when there is no such sequence.
    std::vector<std::string> play(const NifFile& kf, size_t sequence = 0);
    void stop();                              // back to the file's own animations

    bool animated() const { return !tracks_.empty() || !sequence_.empty(); }
    float length() const { return sequence_.empty() ? length_ : sequence_length_; }  // of a round, in seconds
    // How many controllers run, by kind, for people: "transform", "visibility", "material color",
    // "transparency", "texture"
    const std::map<std::string, int>& kinds() const { return kinds_; }
    // Controllers that run in the game and are not played here
    const std::vector<std::string>& left_out() const { return left_out_; }

    NifPose at(float seconds) const;

private:
    struct Track {
        enum class Sets { Transform, Visibility, Color, Alpha, Texture } sets = Sets::Transform;
        NifControllerClock clock;
        uint32_t target = 0;        // the block of the node or property
        int which = 0;              // Color: 0 ambient, 1 diffuse, 2 specular, 3 emissive; Texture: the operation
        uint32_t slot = 0;
        bool shader_map = false;
        // Values without keys; not set: the target keeps its own
        std::optional<Vec3> translation;  // also a color
        std::optional<Quat> rotation;
        std::optional<float> scale;       // also alpha, visibility and a texture's value
        std::optional<NifTransformData> transform;
        uint32_t key_type = 0;
        std::vector<NifKeyVec3> vectors;
        std::vector<NifKeyFloat> floats;
        bool moves() const { return !floats.empty() || !vectors.empty() || transform; }
    };
    // False for a kind that is not played
    static bool read(Track& track, const std::string& type, const NifFile& file, int64_t interpolator);
    static std::string kind_of(const Track& track);
    std::vector<Track> tracks_, sequence_;    // the second goes over the first
    std::vector<NifNode> nodes_;
    std::vector<NifMaterial> materials_;
    std::map<uint32_t, size_t> node_at_;      // by block
    std::map<uint32_t, uint32_t> parent_;
    std::set<uint32_t> texturing_;            // blocks of all texturing properties
    std::map<std::string, int> kinds_;
    std::vector<std::string> left_out_;
    float length_ = 0, sequence_length_ = 0;
};

// A skin in a pose: its vertices and normals (three numbers each) in the model's space. `mesh` comes from
// extractNifRenderGeometry of nif_without_transforms. Each vertex follows its bones by their weights:
// bone to model * NiSkinData's skin to bone * vertex. Returns false for a mesh without a skin.
bool nif_skin(const NifFile& nif, const NifRenderMesh& mesh, const NifPose& pose, std::vector<float>& vertices, std::vector<float>& normals);

// The file with every node where its parent is: extractNifGeometry of it gives each mesh in its own
// space, for NifGeometryState::world.
NifFile nif_without_transforms(const NifFile& nif);

} // namespace lu::assets
