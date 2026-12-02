#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "poligon/assets/model.h"
#include "poligon/render/renderer.h"
#include "poligon/core/texture_compression.h"

namespace poligon {

// Assets: every texture and model a game uses has a name in one list, the asset list (a
// text file kept in the repository), with its source file and settings. The cooker
// (CookAssets, tools/asset_cooker) turns the sources into files that load fast: textures
// block-compressed with all their mipmaps, models with their meshes, simpler levels and
// materials in one file, and their textures, compressed, in files that every model using the
// same image shares. A game then loads everything by name
// through one AssetLibrary, from the cooked folder or from an archive made of it.
//
// The asset list, cooking and packing are the tool side: poligon/assets/cooking.h.

// --- Loading ---

// A model loaded from the cooked files: its render model, the model data (meshes,
// instances, skeleton, clips; vertices are kept for physics and placement), the simpler
// levels and the impostor.
struct LoadedModel {
    // A cooked model has no clips here (model.animations is empty): they come built, in
    // `animations`.
    Model model;
    RenderModel render;
    // The skeleton and clips ready to play, loaded from the cooked ozz-animation archive
    // without building; null when the model has no clips. Shared by every character of the model.
    std::shared_ptr<const AnimationSet> animations;
    // One entry per simpler level: its model data (vertices only, no textures) and meshes
    // on the graphics card. Its materials are the full model's, matched by name.
    std::vector<Model> lod_models;
    std::vector<std::vector<MeshHandle>> lod_meshes;
    ImpostorHandle impostor;
};

// How far loading requested models has got (AssetLibrary::RequestModels), for a loading bar.
// Counts every model requested since the library was opened, each once (once more when it is
// requested again after UnloadModel).
struct ModelLoadProgress {
    int model_count = 0;
    // Uploaded to the graphics card, or failed.
    int models_done = 0;
    int failed_count = 0;
    // Sizes of the cooked files: of all requested models and of those done. A model's own
    // file counts, and the texture files it uses that are neither on the graphics card nor
    // counted with a model requested before it.
    std::uint64_t byte_count = 0;
    std::uint64_t bytes_done = 0;
    bool IsDone() const { return models_done == model_count; }
};

// The textures of loaded models (AssetLibrary::GetModelTextureStats). Cooked models share
// their textures: an image that several models use is one texture on the graphics card.
struct ModelTextureStats {
    // Textures on the graphics card that loaded models use, and their bytes there.
    int texture_count = 0;
    std::uint64_t bytes = 0;
    // The sum over those textures of the number of loaded models that use each, and the bytes
    // they would take with a copy for each such model.
    int uses = 0;
    std::uint64_t bytes_as_copies = 0;
};


class AssetLibrary {
public:
    AssetLibrary();
    ~AssetLibrary();
    AssetLibrary(const AssetLibrary&) = delete;
    AssetLibrary& operator=(const AssetLibrary&) = delete;

    // Opens cooked assets: a folder made by CookAssets, or an archive made by PackAssets.
    bool Open(const char* path, std::string& error);
    // Opens several cooked folders or archives as one library: a file is taken from the first
    // of them that has it. Models of all of them share their textures (an image cooked into
    // two folders has the same texture name in both, so it is loaded once).
    bool Open(const std::vector<std::string>& paths, std::string& error);
    bool Exists(const std::string& name) const;

    // Loads by name; a second call gives the same object. Return an empty handle / nullptr
    // and set `error` when the asset is missing or broken.
    TextureHandle LoadTexture(Renderer& renderer, const std::string& name, std::string& error);
    const CompressedImage* LoadImage(const std::string& name, std::string& error);
    const LoadedModel* LoadModel(Renderer& renderer, const std::string& name, std::string& error);
    // A material shader cooked from the list's "shader" asset (NAME.pshader), made into
    // pipelines by Renderer::CreateMaterialShader once; later calls give the same handle.
    // Models whose materials name a shader load it themselves. Main thread only.
    MaterialShaderHandle LoadMaterialShader(Renderer& renderer, const std::string& name, std::string& error);
    // Reads a loaded shader's file again, when it was built anew: everything with its handle is drawn by the
    // new one, and the materials of loaded models keep the values that still fit, by name. True (and nothing
    // done) when it is not loaded. Outside BeginFrame and EndFrame.
    bool ReloadMaterialShader(Renderer& renderer, const std::string& name, std::string& error);

    // The raw bytes of a cooked file ("trees/pine.pmodel"). Safe from any thread.
    bool ReadFile(const std::string& file_name, std::vector<std::uint8_t>& bytes) const;
    // Where a cooked file lies on disk, for reading it bit by bit while it is used (a long sound played as it is
    // read: AudioSystem::LoadStreamedSound): a file of its own (offset 0, its whole size), or a part of an
    // archive. False when no source has it. Safe from any thread.
    bool FindFileOnDisk(const std::string& file_name, std::string& path, std::uint64_t& offset, std::uint64_t& size) const;


    // --- Loading many models in the background ---
    //
    // RequestModels starts reading and unpacking models on loading threads. The main thread
    // calls UploadLoadedModels once a frame: it sends the models that are read to the graphics
    // card, in the order they were requested, at most `max_bytes` of upload a call (a model
    // larger than that goes alone). GetLoadProgress feeds a loading bar; FinishLoading does all
    // of it at once, for programs without one.
    //
    //     library.RequestModels({"trees/pine", "trees/oak", "rocks/boulder"});
    //     while (!library.GetLoadProgress().IsDone()) {
    //         library.UploadLoadedModels(renderer, 32 * 1024 * 1024);
    //         const ModelLoadProgress progress = library.GetLoadProgress();
    //         DrawLoadingBar(float(progress.bytes_done) / float(progress.byte_count));
    //     }
    //     const LoadedModel* pine = library.FindModel("trees/pine");
    //
    // A model is loaded once, whichever way is used: LoadModel on a requested model waits for
    // it (or reads it itself if no thread has begun it) and uploads it at once; later calls of
    // LoadModel and FindModel give the same object. Renderer handles follow the order of the
    // requests, whatever order the threads finish in: a program that creates nothing else on
    // the renderer between its UploadLoadedModels calls gets the same handles every run.
    // A model that fails does not stop the others; its error names it (GetLoadErrors).

    // How many loading threads RequestModels starts (1 to 16, default 4). Takes effect for
    // threads not started yet.
    void SetLoadingThreadCount(int count);
    // Adds models to load in the background; names requested before are left out.
    void RequestModels(const std::vector<std::string>& names);
    ModelLoadProgress GetLoadProgress() const;
    // Uploads read models in request order, up to `max_bytes` (image levels, vertices,
    // indices) unless the first one alone is larger. Returns the bytes uploaded.
    std::uint64_t UploadLoadedModels(Renderer& renderer, std::uint64_t max_bytes);
    // Waits for every requested model and uploads it. False when any failed.
    bool FinishLoading(Renderer& renderer);
    // Errors of the requested models that failed, in request order, each naming its model.
    const std::vector<std::string>& GetLoadErrors() const;
    // A model already loaded (by LoadModel or UploadLoadedModels); nullptr otherwise.
    const LoadedModel* FindModel(const std::string& name) const;

    // --- Textures and freeing ---
    //
    // A cooked model's textures are shared with every other loaded model that uses the same
    // image cooked the same way (see CookAssets): each is read and sent to the graphics card
    // once, when the first model that uses it is uploaded, and counts the loaded models using
    // it. UnloadModel frees a model's meshes, simpler levels and impostor, and the textures no
    // other loaded model uses. Its LoadedModel and handles must not be used after that (a
    // Vegetation or a plant kind made from it must go first). Call it outside BeginFrame and
    // EndFrame. False when the model is not loaded; a model requested and not uploaded yet is a
    // fatal error (finish loading first). It can be requested or loaded again afterwards.
    // Models cooked before textures were shared (.pmodel versions 2 to 5) have textures of their
    // own, freed with them.
    bool UnloadModel(Renderer& renderer, const std::string& name);
    // Frees a texture loaded by LoadTexture (and an image by LoadImage), so that it is read again when it is
    // next asked for: its file was cooked anew. Nothing may be drawn with it afterwards. Outside BeginFrame
    // and EndFrame. False when it is not loaded.
    bool UnloadTexture(Renderer& renderer, const std::string& name);
    ModelTextureStats GetModelTextureStats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// One mesh of a cooked model with its simpler levels, for Renderer::DrawMesh or
// DrawSkinnedMesh with levels of detail (an animal, a building far away): level 0 is the mesh
// that model.model.instances[instance] draws, then each simpler level's mesh of the node with
// the same name. `distances` says where each level ends, full model first, one per level
// (levels without a distance are left out; an empty list gives an empty group); a simpler
// level without that node is left out and the level before it reaches as far. Draw it with the instance's transform and the material of
// its mesh (model.render.mesh_material_index). Skinned simpler levels use the full model's
// skeleton: their joints are matched by name when the model loads.
MeshLodGroup MakeMeshLodGroup(const LoadedModel& model, int instance, const std::vector<float>& distances);

} // namespace poligon
