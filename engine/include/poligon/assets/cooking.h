#pragma once

#include <string>
#include <vector>

#include "poligon/assets/assets.h"

namespace poligon {

// The tool side of the asset system, in the library poligon_assets_cook (linked by
// poligon_engine): the asset list, cooking sources into cooked files, packing them into an
// archive. A game only loads (poligon/assets/assets.h).

// The asset list, in the style of the render settings file:
//
//     poligon-assets 1
//
//     # A ground texture.
//     texture ground/forest_floor
//     source polyhaven/textures/forrest_ground_01/forrest_ground_01_diff_2k.jpg
//     format bc1
//
//     # A tree with two simpler levels and a baked impostor.
//     model trees/pine
//     source generated/pine/pine.gltf
//     lod lods/pine/lod1/pine.gltf
//     lod lods/pine/lod2/pine.gltf
//     impostor impostors/pine.impostor
//
//     # A tree whose impostor the cooker bakes, with the material shaders below.
//     model trees/aspen_far
//     source veg/aspen.gltf
//     impostor bake
//     impostor_frames 8
//     impostor_size 128
//     impostor_keep_origin 1
//
//     # How the model is used as a plant (PlantSettings, poligon/world/plants.h), read by the
//     # level's land (poligon/world/level_land.h); kept in NAME.pplant beside the model.
//     plant_distances 28 70 150 1700
//     plant_collider trunk
//     plant_trunk_radius 0.4
//
//     # A material shader built by poligon_shader_tool (docs/en/shaders.md).
//     shader leaves
//     source C:/game/build/bin/shaders/leaves.pshader
//
//     # A tree whose leaves use it: settings of the material named "Leaves" in the file.
//     model trees/aspen
//     source veg/aspen.gltf
//     material Leaves
//     material_shader leaves
//     parameter translucency_color 2.9 3.0 1.9
//     material_texture thickness from normal channels a format bc4 color 0
//
// A line "texture NAME", "model NAME", "shader NAME" or "sound NAME" starts an asset; the lines after it, up
// to the next such line, set it. Within a model, "material NAME" (a material of the file, * for
// all) starts the settings of that material, up to the next "material" line or asset. Paths are
// relative to the source folder (a shader's may also be absolute). Names use / and no spaces.

// A sound (a .wav or .ogg file, "source PATH" its only setting) is copied as it is into
// NAME.wav or NAME.ogg; a game reads it with AssetLibrary::ReadFile and gives the bytes to
// AudioSystem::LoadSoundFromMemory (poligon/audio/audio.h).
enum class AssetKind { Texture, Model, Shader, Sound };

// One texture of a material shader, set in a model's material block:
//     material_texture NAME from SLOT|file PATH [channels CHANNELS] [format F] [color 0|1]
// SLOT is one of the material's own images in the model file (base_color, normal, orm,
// emissive, occlusion); PATH an image file. CHANNELS picks, for the texture's red, green, blue
// and alpha in order, a channel of the image (r, g, b, a) or 0 or 1; those not given are 0
// (1 for alpha). The format defaults by the channels given: 1 bc4, 2 bc5, 4 bc3, else bc1.
struct MaterialTextureSetting {
    std::string name;
    std::string from;   // the slot, or empty when `file` is used
    std::string file;
    std::string channels;
    TextureFormat format = TextureFormat::Bc1;
    bool has_format = false;
    bool is_color = false;
    bool has_color = false;
    int line = 0;
};

// One parameter of a material shader: its values as written, as many as its type has
// components (a float3 takes three numbers; arrays are set from code).
struct MaterialParameterSetting {
    std::string name;
    std::vector<std::string> values;
    int line = 0;
};

// A model's material block: which material of the file, its shader, parameters and textures.
// Textures of the shader named like the material's own images (base_color, normal, orm,
// emissive, occlusion) get those images unless a material_texture line says otherwise.
struct MaterialSettings {
    std::string material;  // "*" = all
    std::string shader;    // a "shader" asset of the list
    std::vector<MaterialParameterSetting> parameters;
    std::vector<MaterialTextureSetting> textures;
    int line = 0;
};

struct AssetEntry {
    AssetKind kind = AssetKind::Texture;
    std::string name;
    std::string source;
    // --- Texture ---
    TextureFormat format = TextureFormat::Bc1;
    bool is_color = true;
    float coverage_cutoff = 0.0f;  // see TextureOptions::coverage_cutoff
    int max_size = 0;              // 0 = keep the source's size
    std::string channels;          // see MaterialTextureSetting; empty = as the image has them
    // --- Model ---
    // Simpler levels of detail, most detailed first: files whose nodes are named like the
    // full model's (a simpler level of node "Leaves" replaces node "Leaves").
    std::vector<std::string> lods;
    // "keep_joint NAME" lines: joints of the file to keep in the skeleton though no vertex
    // follows them (a camera's place, a weapon's grip), with what clips do to them; "keep_joint *"
    // keeps every joint of the file's skins and every node a clip moves. A NAME the file has no
    // node of is an error.
    std::vector<std::string> keep_joints;
    bool keep_all_joints = false;
    // A baked impostor file (impostor_baker), drawn as the farthest level.
    std::string impostor;
    // "impostor bake": the cooker bakes the impostor itself, after cooking, from the cooked
    // model as AssetLibrary loads it (its material shaders, parameters and textures of the
    // list), on a renderer of its own; it is baked again whenever the model is cooked again.
    // `impostor_frames` pictures per side (2 to 32), each `impostor_size` pixels (frames times
    // size at most 8192), `impostor_keep_origin` as impostor_baker's --keep-origin.
    bool bake_impostor = false;
    int impostor_frames = 8;
    int impostor_size = 128;
    bool impostor_keep_origin = false;
    // Root motion of the model's clips (RootMotionSettings in poligon/animation/animation_build.h):
    // "root_motion JOINT" takes it from that joint; "root_motion_vertical 1" also up and down,
    // "root_motion_turn 0" no turns. Empty: the clips play as the file has them.
    std::string root_motion_joint;
    bool root_motion_vertical = false;
    bool root_motion_turn = true;
    // Largest size of the model's textures (0 = keep).
    int texture_max_size = 0;
    // Given to all the model's materials (ModelMaterial::occlusion_direct), 0 to 1.
    float occlusion_direct = 0.0f;
    // Materials the file marks as "blend" that are cooked as cut-outs at 0.5 instead (leaves:
    // blending thousands of leaf cards one by one would be enormously dear), by name; "*" = all.
    std::vector<std::string> blend_as_cutout;
    // "plant_..." lines as written (docs/en/assets.md, Plants from models): how the model is
    // used as a plant. CookAssets writes them to NAME.pplant beside the model file, which does
    // not depend on them.
    std::vector<std::string> plant_lines;
    // Material shaders for the model's materials (see MaterialSettings).
    std::vector<MaterialSettings> materials;
    // The line in the list file where the asset starts, for error messages.
    int line = 0;
};

struct AssetList {
    std::vector<AssetEntry> entries;
    const AssetEntry* Find(const std::string& name) const;
};

// Reads an asset list. An unknown word, a missing source or a name used twice is an error
// that names the line; nothing is returned then.
bool LoadAssetList(const char* path, AssetList& list, std::string& error);
bool ParseAssetList(const std::string& text, AssetList& list, std::string& error);

// --- Cooking ---

struct CookReport {
    int cooked = 0;    // assets written
    int up_to_date = 0;  // assets whose cooked file was newer than their sources
    std::vector<std::string> errors;
    // "asset: material" for each blended material of the models cooked now (not those up to
    // date): each is drawn one object at a time, so a leaf among them is a mistake to catch
    // here and turn into a cut-out with blend_as_cutout.
    std::vector<std::string> blended_materials;
    // Impostors baked by the cooker ("impostor bake") for the models cooked now.
    int impostors_baked = 0;
    // Models' textures (see CookAssets): images compressed and written now, images of the
    // models cooked now whose texture was there already, and textures no model file of the
    // cooked folder names any more, deleted.
    int textures_cooked = 0;
    int textures_reused = 0;
    int textures_removed = 0;
    // The textures all the list's models use (cooked now or up to date), with the bytes of
    // their files, which is also what they take on the graphics card; and the bytes they would
    // take with a copy for each model that uses them.
    int shared_texture_count = 0;
    std::uint64_t shared_texture_bytes = 0;
    std::uint64_t texture_bytes_as_copies = 0;
};

// Cooks every asset of the list whose cooked file is missing or older than its sources
// (or the list itself). `source_folder` holds the sources, `cooked_folder` receives one
// file per asset, named after it ("trees/pine" becomes trees/pine.pmodel). A failed asset
// is reported and the others go on.
//
// Models' images are not kept in their .pmodel files: each image is compressed once, with the
// settings its use needs (format, color or data, cut-out coverage, the model's max_size), into
// a texture file of its own in shared_textures/ of the cooked folder, named by hashes of the
// pixels and those settings; the model file names the textures it uses. An image that several
// models use, from one file or from copies under other names, or inside the model files, is
// cooked and loaded once. A model is recooked when one of its image files changes, as when its
// model file does. Shared textures that no model file in the cooked folder names any more are
// deleted (several lists may be cooked into one folder; other files, such as a land's
// patches, are left alone).
//
// Impostors of "impostor bake" models are baked on `renderer` when one is given (outside
// BeginFrame/EndFrame; a program that has a renderer passes it, since one process should not
// make a second while the first lives, and Direct3D 12 refuses a device with its debug layer
// after one without), otherwise on a headless renderer made for them and closed after.
CookReport CookAssets(const AssetList& list, const char* list_path, const char* source_folder, const char* cooked_folder,
                      Renderer* renderer = nullptr);

// Packs a cooked folder into one archive file: a table of hashed names (FNV-1a, 64 bits)
// and the files' bytes, not encrypted. AssetLibrary reads it like the folder.
bool PackAssets(const char* cooked_folder, const char* archive_path, std::string& error);

} // namespace poligon
