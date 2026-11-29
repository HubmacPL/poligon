#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/physics/physics.h"
#include "poligon/world/land.h"
#include "poligon/world/streaming.h"
#include "poligon/world/vegetation.h"

namespace poligon {

// Plants, rocks, stumps and fallen trunks made from model assets (poligon/assets/assets.h), ready
// for the vegetation system and the physics world.
//
// A model file can hold one plant or a row of different ones; with split_variants each
// group of meshes whose boxes overlap seen from above (trunk and leaves of one tree, not
// neighbors in a row) becomes its own variant, moved so that the middle of its foot is at
// the origin. Each variant's levels of detail come from the asset: the full model, its
// simpler levels (nodes matched by name) and its impostor as the farthest level.

// What blocks the player and thrown things.
enum class PlantCollider {
    None,   // walked through (grass, ferns, shrubs)
    Trunk,  // an upright cylinder where the trunk is; the crown does not block
    Block,  // a box somewhat smaller than the whole thing (rocks, stumps, fallen trunks)
};

// A material shader's parameter given to a kind of plant (PlantSettings::shader_parameters):
// its name in MaterialParameters and its components (1 for a float, 3 for a float3, 16 for a
// float4x4 column by column; an int or uint parameter takes the numbers rounded).
struct PlantShaderParameter {
    std::string name;
    std::vector<float> values;
};

struct PlantSettings {
    // The file holds several plants side by side; each becomes a variant.
    bool split_variants = false;
    // Keep the file's origin sideways instead of the middle of the foot (a tree's trunk
    // stands at the origin while its crown may lean to one side).
    bool keep_origin = false;
    // How far each level is used (meters): the full model, each simpler level, then the
    // impostor. A level the asset lacks is skipped and the one before it reaches its
    // distance. When the asset has no impostor, the last mesh level reaches
    // distance_without_impostor instead (0 = its own distance).
    std::vector<float> level_distances{150.0f};
    float distance_without_impostor = 0.0f;
    // See VegetationSpecies.
    float shadow_distance = 0.0f;
    int shadow_level_bias = 0;
    // See Material::wind_bend and wind_flutter; flutter goes to cut-out (leaf) materials only.
    float wind_bend = 0.0f;
    float wind_flutter = 0.0f;
    // Given to all the model's materials: see Material::normal_up and
    // casts_ambient_occlusion. Grass: 1 and false; ferns and other low plants: about 0.5
    // and false (screen-space ambient occlusion makes thin leaves and the ground under
    // them far too dark).
    float normal_up = 0.0f;
    bool casts_ambient_occlusion = true;
    // Given to all the model's materials when larger than theirs: see
    // Material::occlusion_direct (1 for leaves whose occlusion map darkens the inside of the
    // crown in sunlight too). Impostors take the largest of the materials'.
    float occlusion_direct = 0.0f;
    // Parameters of material shaders, given to every material of the model whose shader has
    // one of that name (docs/en/shaders.md): one model can be a tree and a shrub with values of
    // its own for each. A material keeps them over Renderer::SetMaterialShaderParameter. The
    // fields above apply to the standard material only; a shader reads what is given here.
    // MakePlantKind stops the program for a name no material's shader has, or values that do
    // not fit it.
    std::vector<PlantShaderParameter> shader_parameters;
    PlantCollider collider = PlantCollider::None;
    // For PlantCollider::Trunk: the trunk's radius before scaling, meters.
    float trunk_radius = 0.3f;
};

// Plant settings as text: the asset list's "plant_..." lines, cooked into NAME.pplant.
//
//     poligon-plant 1
//     plant_split 1                     # split_variants
//     plant_keep_origin 1
//     plant_distances 28 70 150 1700    # level_distances
//     plant_distance_without_impostor 450
//     plant_shadow_distance 110
//     plant_shadow_bias 1               # shadow_level_bias
//     plant_wind 1.3 1                  # wind_bend, wind_flutter
//     plant_normal_up 0.5
//     plant_casts_ambient_occlusion 0
//     plant_occlusion_direct 1
//     plant_collider trunk              # none, trunk, block
//     plant_trunk_radius 0.4
//     plant_parameter sway 1 0.5        # a material shader's parameter (shader_parameters)
bool ParsePlantSettings(const std::string& text, PlantSettings& settings, std::string& error);
// The settings cooked with a model; the defaults when the list gave none (true). False when the
// file is broken.
bool LoadPlantSettings(const AssetLibrary& library, const std::string& model, PlantSettings& settings, std::string& error);

struct PlantVariant {
    VegetationSpecies species;
    // Its number in the Vegetation it was added to.
    int species_id = -1;
    // Height, and half of its width along x and z, before scaling.
    float height = 0.0f;
    glm::vec2 half_width{0.0f};
};

struct PlantKind {
    std::vector<PlantVariant> variants;
    PlantSettings settings;
};

// Makes the variants of a kind from a loaded model and adds each to `vegetation`.
PlantKind MakePlantKind(const LoadedModel& model, const PlantSettings& settings, Vegetation& vegetation);

// Adds the body that blocks movement for one placed plant whose foot is at `foot`, turned
// `turn` radians around the vertical and scaled by `scale`. Nothing for PlantCollider::None
// (the handle's id is then 0).
BodyHandle AddPlantCollider(PhysicsWorld& physics, const PlantKind& kind, const PlantVariant& variant, const glm::dvec3& foot,
                            float turn, float scale);

// --- Plants of a streamed world (poligon/world/streaming.h, poligon/world/land.h) ---

// One plant a planter puts on a patch.
struct PlacedPlant {
    const PlantKind* kind = nullptr;
    int variant = 0;          // into kind->variants
    glm::dvec3 foot{0.0};     // world position of its foot
    float turn = 0.0f;        // radians around the vertical
    float scale = 1.0f;
    float brightness = 1.0f;  // multiplies its color (see Vegetation::AddInstance)
};

// What a game plants on one patch of land: every plant whose place lies in the rectangle
// [low, high) of map coordinates (meters from the land's first point), placed from `land`
// (usually by PlacePlantGroupInRectangle). It is called on the loading thread and on the
// main thread, for the same patch by several sources: it must only read, and give the same
// plants every time.
using Planter = std::function<void(const LandPatch& land, glm::vec2 low, glm::vec2 high, std::vector<PlacedPlant>& plants)>;

// The plants of a streamed world as drawn: a Background source. The vegetation's cells must
// fit the patches (Vegetation::SetCellOrigin at the land's world origin, and a patch size that
// is a whole number of cells), so that a patch's plants leave with it.
class PlantPatchSource : public PatchSource {
public:
    PlantPatchSource(Vegetation& vegetation, LandSource& land, Planter planter);
    std::unique_ptr<PatchData> Load(PatchCoord patch) override;
    void Attach(PatchCoord patch, std::unique_ptr<PatchData> data) override;
    void Detach(PatchCoord patch) override;

private:
    Vegetation& vegetation_;
    LandSource& land_;
    Planter planter_;
};

// The bodies of the same plants (trunks, rocks): an Immediate source, since the player and
// the animals stand and bump into them.
class PlantColliderSource : public PatchSource {
public:
    PlantColliderSource(PhysicsWorld& physics, LandSource& land, Planter planter);
    std::unique_ptr<PatchData> Load(PatchCoord patch) override;
    void Attach(PatchCoord patch, std::unique_ptr<PatchData> data) override;
    void Detach(PatchCoord patch) override;
    int GetBodyCount() const;

private:
    PhysicsWorld& physics_;
    LandSource& land_;
    Planter planter_;
    std::map<PatchCoord, std::vector<BodyHandle>> bodies_;
};

} // namespace poligon
