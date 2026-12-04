# Assets and levels

How a game names, prepares and loads its textures and models, how plants are made from models, and the level file.

Headers: `poligon/assets/assets.h` (loading), `poligon/assets/cooking.h` (the list, cooking, packing; tool side), `poligon/core/texture_compression.h`, `poligon/world/plants.h`, `poligon/world/level.h`. Tool: `asset_cooker`. Examples: `examples/assets/assets`, `examples/core/texture_compression`, `examples/world/level`. Test: `tests/assets/assets_test.cpp`.

**State (decided on 2026-10-14, built from 2026-10-15 to 2026-10-17, all of it):** one list names every asset with its source and settings; the cooker turns sources into fast-loading files with compressed textures; a game loads by name through one library, from the cooked folder or from an archive; plants are made from model assets by the engine; a level file holds the land's settings, the player's start, things put by hand and the plant rules ([vegetation.md](vegetation.md)). Animation clips are cooked built, as an ozz-animation archive. The data folder was split into its source and cooked halves on 2026-10-16 (see below).

## The data folder

Game data lives outside the repository, in `poligon-assets` next to the project folder, in two halves:

- `source/`: what the asset list's `source` lines point at, relative to it. Downloads (`polyhaven/`, `ambientcg/`, `sketchfab/`, `khronos/`), files made by our tools (`generated/` trees, `lods/` simpler levels, `impostors/`, `prepared/` repaired textures) and the elevation data (`terrain/`).
- `cooked/`: what the cooker writes and the game loads. It can be deleted at any time; the next start cooks it again.

Next to them are work folders that are not game data: `previews/` and `thumbnails/` (pictures for judging), `tools/` (EZ-Tree and three.js for make_tree.mjs), `superseded/` (old versions kept for comparison). The generated land of `forest_scene` is a cache in `build/terrain_cache`.

## The asset list

Material shaders (`shader` assets, `material` blocks of models with `material_shader`, `parameter`, `material_texture`) and texture `channels` are in [shaders.md](shaders.md), Asset list and textures. Sounds (`sound NAME` with `source FILE.wav` or `.ogg`, copied as they are) are in [audio.md](audio.md).

A text file in the repository, in the style of the render settings file (`tools/forest_scene/assets.txt` is the example):

```
poligon-assets 1

texture ground/forest_floor_color
source polyhaven/textures/forrest_ground_01/forrest_ground_01_diff_2k.jpg
format bc1

model trees/pine
source generated/pine/pine.gltf
lod lods/pine/lod1/pine.gltf
lod lods/pine/lod2/pine.gltf
impostor impostors/pine.impostor
```

- A line `texture NAME` or `model NAME` starts an asset; the lines after it set it. Names are made of letters, digits, `_ - . /` and cannot leave the folder; paths are relative to the source folder.
- Texture settings: `source`, `format` (`bc1` color, `bc3` color with transparency, `bc4` one channel, `bc5` normal map, `rgba8` no compression), `color 0|1` (sRGB colors or data), `cutout` (the alpha cutoff, for coverage-preserving mipmaps), `max_size` (larger images are halved until they fit).
- Model settings: `source` (any format Assimp reads), `lod` (simpler levels, most detailed first; their nodes are matched to the full model's by name), `impostor` (a file baked by `impostor_baker`, or `impostor bake`: the cooker bakes it itself, see below), `max_size` (largest size of the model's textures), `root_motion JOINT` (root motion of its clips taken from that joint, the rest of the line; with `root_motion_vertical 1` also up and down, `root_motion_turn 0` without turns; see [animation.md](animation.md)), `occlusion_direct` (0 to 1, given to all the model's materials: how much of their occlusion maps also darkens direct light, see `Material::occlusion_direct` in [rendering.md](rendering.md)), `keep_joint NAME` or `keep_joint *` (joints no vertex follows kept in the skeleton: a camera's place, a weapon's grip; see [animation.md](animation.md)).
- `blend_as_cutout NAME` (model, may repeat): a material the file marks as glTF `BLEND` is cooked as a cut-out at 0.5 instead, by name (the rest of the line, spaces included; `*` for all). Many files mark leaves as `BLEND`, and blended parts are drawn one at a time, sorted, so leaves must not blend. A name the model does not have is an error.
- An unknown word, a missing source, a name used twice or a setting of the wrong kind is an error that names the line (`LoadAssetList`, `ParseAssetList`).


### Impostors baked by the cooker

```
model veg/aspen
source veg/aspen/lod0.gltf
material Leaves
material_shader leaves
material_texture thickness from normal channels a format bc4 color 0
impostor bake
impostor_frames 8           # pictures per side, 2 to 32 (default 8)
impostor_size 128           # pixels of each, 8 to 4096, frames times size at most 8192 (default 128)
impostor_keep_origin 1      # as impostor_baker's --keep-origin (default 0)
```

- `impostor bake` has the cooker bake the impostor itself, so that it is baked with the material shaders, parameters and textures (channels included) the list gives the model: `impostor_baker` reads the model file alone and bakes with its plain materials. After every asset of the list is cooked, the cooker loads each such model from the cooked folder as a game does (`AssetLibrary::LoadModel`), bakes it on a headless renderer (`BakeModelImpostor` in `poligon/assets/model.h`, which `impostor_baker` uses too) and writes the impostor into the model file. A material shader with custom values gets the third picture ([shaders.md](shaders.md), Impostors).
- It is baked again whenever the model is cooked again: when the model file, a simpler level, an image or a shader of its materials, or the list changes. No `.impostor` file is kept in the sources. A model whose bake fails is deleted from the cooked folder and reported, so the next cook makes it again.
- What a shader's `Surface` makes is fixed at the bake, from the list's parameters or the shader's `kMaterialDefaults`: values given later (`PlantSettings::shader_parameters`, `Renderer::SetMaterialShaderParameter`) do not reach the pictures. What its `Light` reads is read when the impostor is drawn, so those values do reach it.
- `CookAssets` takes the program's renderer, if it has one (`forest_scene` passes its own), and bakes on it; otherwise it makes one for the bake and closes it. One process should not hold two renderers, and Direct3D 12 refuses a device with its debug layer after one without it in the same process.
- Test: `tests/world/impostor_cook_test.cpp` (a box with a material shader and a parameter of the list: the cooked impostor is lit by the shader's `Light` with the same custom value as the mesh; a second cook bakes nothing).

## Cooking

- `CookAssets(list, list_path, source_folder, cooked_folder)` writes one file per asset, named after it (`trees/pine` becomes `trees/pine.pmodel`, `ground/forest_floor_color` becomes `ground/forest_floor_color.ptex`). An asset is cooked again only when its cooked file is missing or older than the list or any of its sources, or when the cooker itself changed (`kCookVersion` in `cook_version.txt`). A failed asset is reported and the others go on. `forest_scene` cooks on start: 31 assets in 15 s the first time, nothing after that.
- `asset_cooker LIST SOURCE_FOLDER COOKED_FOLDER [--level LEVEL [--terrain-cache FOLDER]] [--pack ARCHIVE]` does the same from the command line; `--level` also cooks the streamed world the level names (`CookLevelWorld`, see [streaming.md](streaming.md)): the land is generated (kept in the terrain cache), its ground layer weights made from the level's `ground` blocks, and both cut into patch files `NAME/X_Z.ppatch` with a description `NAME.pworld`. It is cooked again only when the generator's settings, the ground layers or the patch size change.
- Textures (`.ptex`, `SaveCompressedImage`): block-compressed with stb_dxt (public domain / MIT) with every mipmap, computed as `Renderer::CreateTexture` computes them (coverage-preserving for cut-outs); block-compressed chains end at 4 x 4, because Direct3D 12 cannot copy smaller levels of them. Sizes must be multiples of 4.
- Models (`.pmodel`): meshes, instances, materials, the skeleton, the animation clips built by ozz-animation and stored as its archive (`AnimationSet::SaveArchive`; a game loads them ready to play, without building, as `LoadedModel::animations`, and `model.animations` stays empty), each material's values (emission and the occlusion map's uv set included) and which of the model's textures its five images are (color BC1, or BC3 for cut-outs; normal map BC5; occlusion-roughness-metallic BC1; emission BC1; occlusion BC4), the simpler levels' meshes and the impostor's two pictures (BC3). Normal maps keep x and y only; shaders rebuild z (`ApplyNormalMap` in `poligon/material.hlsli`, `SampleTerrainLayers` in `poligon/terrain.hlsli`), which works for uncompressed maps too.
- Format 3 of `.pmodel` (cook version 4): vertices carry the second set of texture coordinates (`uv1`), materials an occlusion image of their own and its uv set. Format 2 files still load: their vertices get `uv1 = uv`, their materials no occlusion image, their impostors no occlusion. The importer takes glTF `occlusionTexture` (Assimp's lightmap texture, or ambient occlusion in other formats) with the set it reads (`AI_MATKEY_UVWSRC`, checked on a file by `tests/render/occlusion_map_test.cpp`): in the ORM image and read with the first set it is that image's red (`occlusion_in_orm`), otherwise an image of its own (`ModelMaterial::occlusion_texture`, `occlusion_uv_set`); sets above 1 are left out with a warning. Before, an occlusion image other than the ORM image was ignored.
- Format 4 of `.pmodel` (cook version 5): materials carry `occlusion_direct`. Format 3 and 2 files still load with 0.
- Format 5 of `.pmodel` (cook version 6): materials carry `blend`. Older files still load, as they were cooked: a glTF `BLEND` material in them stays a cut-out at 0.5 until it is cooked again, which the new cook version does by itself for anything listed in an asset list.
- Format 6 of `.pmodel` (cook version 7, 2026-11-03): models share their textures. A model file holds no image any more: each image of a model is compressed once into a texture file of its own, `shared_textures/` followed by 32 hex digits and `.ptex`, the name made of two 64-bit hashes (FNV-1a byte by byte, and MurmurHash3's finalizer over 8-byte words) of the cook version, the compression settings (format, color or data, cut-out coverage, `max_size`) and the decoded pixels. The same image cooked the same way therefore has one name whichever model uses it: from one file, from a copy under another name, or from inside a model file (GLB, data URIs); two different images get one name only if both hashes collide. The same image as a cut-out and as an opaque color gets two textures, as their compression differs. The model file starts with a head (`ModelFileHead`, `asset_format.h`): the textures it uses and the image files they were cooked from, relative to the source folder; each material slot keeps an index into that list. Format 5 and older files still load, with their images inside them, as textures of their own.
- What is recooked: a model also when one of its image files is newer than its cooked file, and when one of its texture files is missing. A texture that is cooked already is not compressed again; it is written under a temporary name and renamed, so that a cook stopped halfway leaves no broken texture. After cooking, the textures no `.pmodel` of the cooked folder names any more (left from images that changed) are deleted; textures of models of other lists cooked into the same folder stay, as do the land's patches. Asset names may not start with `shared_textures/`.
- `CookReport` and `asset_cooker`'s log: `textures_cooked` (compressed now), `textures_reused` (found cooked: by another model of this run or an earlier run), `textures_removed`; `shared_texture_count` and `shared_texture_bytes` for all the list's models, and `texture_bytes_as_copies`, what they would take with a copy for each model that uses them. The bytes of a texture file are what it takes on the graphics card (the file's header aside).
- A blended material (`ModelMaterial::blend`, from glTF `alphaMode` `BLEND`, cutoff 0): alpha is `baseColorFactor`'s times the texture's; its color image is BC3, also when the alpha comes from the factor alone, and its mipmaps are plain (coverage-preserving ones are for cut-outs). Other formats have no alpha mode: FBX and OBJ textures with transparency are still taken as cut-outs ([rendering.md](rendering.md)).
- `CookReport::blended_materials` and `asset_cooker`'s log name every blended material of the models cooked in that run (`asset_cooker: blended material: huts/hut: Window`) and their number; models that were up to date are not listed. All `poligon-assets` sources were counted on 2026-11-02: 56 glTF files, no `BLEND` material, so nothing in `forest_scene` changes.
- Sizes: the 31 assets of `forest_scene` take 225 MB cooked. Compressed ground layers made 2048-pixel layer textures affordable again, and the frame got faster (15.3 to 13.9 ms at the start in high), because the card reads less memory.
- `PackAssets(cooked_folder, archive)` packs the folder into one file for a released game: `POLIPAK1`, a table of (FNV-1a 64-bit hash of the name, offset, size), then the files. Names are not stored and nothing is encrypted (the author's choice of 2026-10-14: it keeps casual hands out, as theHunter's archives do). It copies the files one by one, and `AssetLibrary` reads only the table when it opens an archive and each file when it is asked for (since 2026-10-26; before, the whole archive was held in memory, which a streamed world's hundreds of megabytes of patches rule out). Reads may come from several threads at once.

## Loading by name

```cpp
poligon::AssetLibrary library;
library.Open("../poligon-assets/cooked", error);  // a cooked folder or an archive
const poligon::LoadedModel* pine = library.LoadModel(renderer, "trees/pine", error);
poligon::TextureHandle floor = library.LoadTexture(renderer, "ground/forest_floor_color", error);
const poligon::CompressedImage* layer = library.LoadImage("ground/litter_color", error);  // e.g. for texture arrays
```

- A second load of the same name gives the same object. A missing or broken asset returns nothing and sets `error`.
- `LoadedModel` holds the model data (vertices for physics and placement, skeleton, clips), its `RenderModel`, the simpler levels' meshes (skinned ones too, posed by the full model's skeleton) and the impostor. `MakeMeshLodGroup(loaded, instance, distances)` turns one mesh and its simpler levels into a `MeshLodGroup` for `Renderer::DrawMesh` or `DrawSkinnedMesh` (see rendering.md).
- `Renderer::CreateTexture(const CompressedImage&)` and `CreateTextureArray(const CompressedImage*, count)` take cooked images as they are; `CreateImpostor` has an overload for compressed pictures.
- `Open({folder_or_archive, ...}, error)` opens several cooked folders or archives as one library: a file is taken from the first that has it. Models of all of them share their textures, since a shared texture has the same name in every folder it was cooked into (a game whose plants and objects are cooked from two lists into two folders opens both in one library).

### Shared textures and freeing models

- A loaded model's textures are shared with every loaded model that uses the same cooked texture: the materials of both hold the same `TextureHandle`. A texture is read once, by the loading thread (or `LoadModel`) that first needs it, sent to the card with the first model in request order that uses it, and counts the loaded models using it.
- `UnloadModel(renderer, name)` frees a model's meshes, simpler levels and impostor, and those of its textures that no other loaded model uses; a texture that a requested model still waits for stays on the card for it. The `LoadedModel` and its handles must not be used afterwards (a `Vegetation` or plant kind made from it goes first); not between `BeginFrame` and `EndFrame`. It returns false for a model that is not loaded, and a model requested and not uploaded yet is a fatal error. An unloaded model can be requested or loaded again. A game that moves to another level frees the old level's models this way; before, every loaded model stayed on the card for the library's life.
- `GetModelTextureStats()`: the textures on the card that loaded models use, their bytes, the sum of their uses and the bytes they would take as copies. `examples/assets/shared_textures` shows it on three boxes; `example_model_loading OUT --assets A --assets B` prints it for whole cooked folders opened as one library. The renderer's own count, `FrameStats::texture_bytes`, took BC4 textures (occlusion images) for RGBA8 until 2026-11-03, 8 times their size: card memory measured with it before then is too high where models have occlusion images.
- The cooker also rewrites `shared_textures/models.txt`, the folder's index: every model file of it with the textures it names and their file sizes (text: `model NAME COUNT`, then `TEXTURE BYTES` lines). `Open` reads the index of each source, so that `RequestModels` knows what a model needs without opening its file; reading the first 4 KB of every requested file instead cost 45 ms for a game's 320 objects with the files in the system's cache and 1.3 s from a cold disk, on the main thread, before the loading threads could start. A model the index does not list (a folder without an index, an older cooker's files) has its textures found by the loading thread that reads it.
- `ModelLoadProgress::byte_count` counts a model's own file and the texture files it brings: those neither on the card nor counted with a model requested before it. Textures found by the loading threads (models missing from the index) are added when found, so `byte_count` can grow during loading for those.
- Measured on 2026-11-03 (release, GTX 980) with a large game's data. Objects, 320 models: 487 textures, 313 MB on the card (1366 MB if each model kept its own copy), files 407 MB; `FinishLoading` with the files in the system's cache 2.7 s (8.0 s with a copy for each model). Plants, 690 models: 377 textures 371 MB (2161 MB with a copy for each model), impostors aside; files 1.1 GB (3.0 GB); 4.7 s. Both in one library: 803 textures 626 MB (58 MB fewer than two libraries), 8.5 s. Cooking anew took 74 s and 136 s; with nothing changed 0.4 to 5 s.
- `tests/assets/shared_textures_test.cpp` (both backends): six models of three textures cook three files (one image from one file, from a copy and from inside a model file; the same image as a cut-out; another image); model files hold no image; cooked again nothing changes; a changed image recooks the one model that uses it and its old texture goes; a lost texture file recooks its model; the models load with one handle per texture and the renderer's own count of texture bytes equals the textures once; the pictures are those of the images; unloading frees a texture with its last model only, every model unloaded leaves no texture; an unloaded model loads again and draws as before; one loading thread and four give the same handles; `LoadModel` ahead of a request and of a model never requested share too; two folders, or a folder and an archive, opened as one library share; a missing texture fails its model by name and the others load.

### Loading many models in the background

```cpp
library.RequestModels({"trees/pine", "trees/oak", "rocks/boulder"});  // starts the loading threads
while (!library.GetLoadProgress().IsDone()) {                        // the loading screen's frame loop
    library.UploadLoadedModels(renderer, 16 * 1024 * 1024);           // at most 16 MB to the card this frame
    const poligon::ModelLoadProgress progress = library.GetLoadProgress();
    DrawLoadingBar(float(progress.bytes_done) / float(progress.byte_count));
    renderer.BeginFrame(camera, sun, environment); /* ... */ renderer.EndFrame();
}
for (const std::string& failure : library.GetLoadErrors()) { /* "trees/oak: ..." */ }
const poligon::LoadedModel* pine = library.FindModel("trees/pine");
```

- `RequestModels(names)` adds models to a queue that loading threads (`BackgroundWorker`s, 4 by default, `SetLoadingThreadCount`) read and unpack, the earliest requested first. Nothing of the renderer is touched off the main thread.
- `UploadLoadedModels(renderer, max_bytes)`, once a frame on the main thread, sends the models that are read to the graphics card in the order they were requested, until `max_bytes` (image levels, vertices, indices) would be passed; a single model larger than that goes alone. It returns the bytes sent. `FinishLoading(renderer)` does all of it at once (no loading bar); it returns false when a model failed.
- `GetLoadProgress()` counts requested models and the sizes of their cooked files (with the textures they bring), done and in all; `GetLoadErrors()` lists failed models, each error naming its model. A failed model does not stop the others.
- A model is loaded once whichever way: `LoadModel` on a model that is requested waits for it (or reads it itself when no thread has begun it) and uploads it at once, ahead of the queue; afterwards `LoadModel` and `FindModel` give the same object. Requesting a model loaded before counts it as done.
- Determinism: renderer handles follow the request order, whatever order the threads finish in, and the data is the same (`tests/assets/model_loading_test.cpp`: 1 and 4 threads, folder and archive). How many models one call uploads depends on timing, so a program that creates other renderer resources between its `UploadLoadedModels` calls (streamed land, say) may see handles in another order from run to run; `FinishLoading` before such work keeps them fixed.
- Threads read ahead until 512 MB of read models wait for the card, then only the next one in line, so that a long list is not held in memory at once.
- `AssetLibrary::ReadFile` (and so loading from a folder or a `POLIPAK1` archive) is safe from several threads at once: an archive is opened anew for every read. `FindFileOnDisk(name, path, offset, size)` (any thread too) says where a cooked file lies: a file of its own, or a part of an archive, for reading it bit by bit while it is used (a streamed sound, [audio.md](audio.md)). The rest of `AssetLibrary` is for the main thread.
- Measured on 2026-10-28 (release, GTX 980, SATA SSD) with a game's 73 plant models (229 MB, leaves 1024 x 1024): `FinishLoading` takes 0.53 to 0.59 s with the files in the system's cache and 0.76 to 0.82 s from a cold disk (4 threads; 1 thread 1.2 to 1.3 s cold, `LoadModel` in turn 1.6 to 1.8 s cold). The upload on the main thread is about 0.47 s of it, roughly 20 ms per 32 MB. `examples/assets/model_loading` measures any cooked folder: `example_model_loading OUT --assets COOKED [--archive FILE] [--threads N] [--limit MB] [--sequential]` (`--limit 0`: FinishLoading). Cold-disk numbers were taken after opening every file once with `FILE_FLAG_NO_BUFFERING`, which makes Windows drop its cached pages (no administrator rights needed; reading the 219 MB archive went from 0.10 s to 0.72 s).

## The release asset archive

`tools\package_assets.ps1` makes `poligon-VERSION-assets.zip` for a release: the assets of
`tools\forest_scene\assets.txt` without those named in `-Exclude` (assets whose license does
not allow them to be given away; by default `animals/fox`, whose license is unclear), cooked
fresh from `poligon-assets\source` with the land of `forest.level` and packed into
`poligon-assets\cooked\assets.pak`, with `ATTRIBUTION.md` (from `tools\assets\ATTRIBUTION.md`:
author, title, link and license of every asset) and `README.txt`. Without `-Zip` it stops after
the folder, so the list can be checked first.

A released copy has no sources: `forest_scene` and `model_viewer` find `poligon-assets` in
their own folder or a folder above it, see that `source` is missing and open
`cooked\assets.pak` as it is; `forest_scene` then neither cooks assets nor generates the land,
and reads `assets.txt` and `forest.level` next to itself. `model_viewer` without arguments
shows the models that `assets.txt` next to it names.

## Plants from models

`MakePlantKind(model, settings, vegetation)` (`poligon/world/plants.h`) turns a loaded model into a kind of plant, rock or dead wood and adds its variants to a `Vegetation`:

- `split_variants`: a file that holds a row of different plants gives one variant per group of meshes whose boxes overlap seen from above (trunk and leaves of one tree stay together); each is moved so that the middle of its foot is at the origin, unless `keep_origin`.
- Levels: the full model, each simpler level (meshes of nodes named like the variant's), then the impostor, at `level_distances`; a level the asset lacks is skipped and the one before it reaches its distance; without an impostor the last mesh level reaches `distance_without_impostor`.
- `wind_bend` and `wind_flutter` go to the materials (flutter to cut-out ones only); `shadow_distance` and `shadow_level_bias` to the species.
- `AddPlantCollider(physics, kind, variant, foot, turn, scale)` adds what blocks the player: `PlantCollider::Trunk` (an upright cylinder of `trunk_radius`, at most 8 m tall), `Block` (a box a little smaller than the variant) or nothing.

This moved the variant grouping, the search for simpler levels and impostors by folder, and the choice of collider out of `forest_scene`; the planting loop became the plant rules (`poligon/world/plant_rules.h`).

What a model is like as a plant can stand with it in the asset list, for the level's land (below) to read by name (`LoadPlantSettings`); the cooker checks the lines and writes them into `NAME.pplant` beside the model, which is not cooked again for them when the list is otherwise unchanged (the cook version and the `.pmodel` format did not change):

```
model trees/pine
source generated/pine/pine.gltf
plant_keep_origin 1               # keep_origin; plant_split 1 = split_variants
plant_distances 28 70 150 1700    # level_distances, each further than the one before
plant_distance_without_impostor 450
plant_shadow_distance 110
plant_shadow_bias 1
plant_wind 1 1                    # bend, flutter
plant_collider trunk              # none, trunk, block
plant_trunk_radius 0.4
# also: plant_normal_up, plant_casts_ambient_occlusion, plant_occlusion_direct, plant_parameter NAME VALUES
```

## The level file

```
poligon-level 1

land heights                 # the land's source: heights (flat, a file, masks, water) or generator
land.size 1024               # land.NAME: the heights' settings (terrain.md, Land from heights)
terrain.seed 1               # with "land generator", or without a "land" line: TerrainGeneratorSettings by name
terrain.relief 110
render_settings look.txt     # optional, relative to this file
player_start lake            # or: player_start X Z TURN (world meters, degrees)
object rocks/boulder 3538 5112 40 2.2    # asset, world x, z, turn, scale
world worlds/forest          # optional: the land is streamed from this cooked world
world.patch_size 512
world.background_spacing 64
world.origin -512 0 -512     # optional: where the map's first corner is in the world
water.wave_strength 0.15    # optional: the lakes' look, WaterMaterial by name

ground ground/forest_floor   # a ground layer: its textures NAME_color and NAME_normal
tile 3                       # meters after which they repeat
strength 0.35
moisture 0 0.45 0.15         # conditions on the maps, as in plant rules
patch 45 0.45
```

- `LoadLevel`, `ParseLevel`, `SaveLevel` (`poligon/world/level.h`). Unknown words and bad values are errors that name the line; lines whose first word another reader takes (for example the plant rules) are kept in `Level::other_lines`. `LoadLevel` keeps the file's folder (`Level::folder`, not written), which the land's files are relative to (`Level::GetPath`).
- `land heights` or `land generator` says where the land comes from (`Level::land_source`); a level without the line, as every level before 2026-12-03, has the generator's land and reads and writes back as it did. `land.NAME` lines set `LevelLandHeights` (`SetLevelLandSetting`, `GetLevelLandSettings`); `WriteLevel` writes them for a land of heights and the `terrain.` lines for a generated one.
- `player_start lake` uses `FindLakeViewpoint` (`poligon/world/terrain_generator.h`): gentle ground 150 to 500 m from the largest lake, as high above it as possible with its middle in view.
- `SetTerrainGeneratorSetting` / `GetTerrainGeneratorSettings` read and write generator settings by name; `terrain_tool generate` uses the same names.
- Ground layers (`ParseGroundLayers`, `poligon/world/terrain.h`) are blocks like plant rules, at most eight, numbered in the order of the file; the two readers pass over each other's blocks. They choose where each ground texture covers the land (`TerrainLayerRule`); a streamed world bakes their weights into its patches.
- `forest_scene` reads `tools/forest_scene/forest.level`: the default land, the start above the lake, three boulders put by hand, 7 ground layers, 18 plant rules, and the streamed world it is cooked into (`worlds/forest`).

## The level's land

`LevelLand` (`poligon/world/level_land.h`) puts together everything a level's lines say about its land and streams it: terrain with ground layers and the land's color (terrain.md, The land's color), lakes, plants, ground cover, what hills and crowns hide of the sky, bodies. It needs neither the scene nor flecs; `Application` ([scene.md](scene.md)) and the editor ([editor.md](editor.md)) use it. Example: `examples/scene/scene_land`. Test: `tests/world/level_land_test.cpp`.

```cpp
poligon::LevelLand land;
poligon::LevelLandSettings settings;
settings.folder = "data/land";             // cooked there when missing or out of date
land.Open({&renderer, &assets, &physics}, level, settings, error);
land.RequirePatches(positions);            // before every tick: bodies, by positions only
land.Update(camera.position, quality);     // every frame before BeginFrame
land.Draw(camera);                         // between BeginFrame and EndFrame
```

- A level has land when it names a world (`world NAME`). The map lies in the world from `world.origin X Y Z` on (`Level::world_origin`, 0 0 0 when left out; half the size below zero puts its middle at 0 0): a world position less that is a place on the map. Nothing is cooked again for another origin. The player's start and things put by hand are in the world; strokes, plant rules and conditions on the map.
- `LevelLandSettings::folder`: the cooked world; the generated land is kept beside it in `FOLDER_cache`. Empty: the world is read from the assets as it is (a released game). It is cooked there when missing or out of date only by `LevelLandSettings::cooker` (`&CookLevelLand`, tool side: the editor, examples, tools); without one, or with `cook` false, a world that is missing or out of date is an error saying how to cook it (the editor, `poligon release`, `asset_cooker --level`). `CookLevelLand`, `GenerateLevelTerrain` (the slow part; nothing for land from heights) and `IsLevelLandCooked` do it apart; both run on any thread.
- `CheckLevelLand` says what is wrong with settings no land can be made of (sizes and spacings that do not fit); `GenerateTerrain` and the patches themselves end the program for those, so everything here checks first.
- Kinds of plants: a model with its `plant_` lines, or one made by the engine (`procedural/reed`, `cattail`, `water_lily`, `short_grass`, `meadow_grass`, `flowers`). A model or texture that is missing is left out and named in `GetWarnings`; without ground textures the land is plain earth.
- `RebuildPlants(level, error)` takes new rules: plants, cover, crowns and plant bodies are made again (they have a streamer of their own), the land stays. `ReadLevelLand` and `WriteLevelLand` read and write the rules and layers among a level's lines; a rule keeps its seed, so taking one away moves no other rule's plants.
- Two streamers mean two loading threads. Without a renderer there are heights and the land's bodies only.
- **Strokes** (`poligon/world/land_strokes.h`): what was painted on the land with brushes, in a text file of its own beside the level (`strokes NAME.strokes` in the level): `raise`, `flatten`, `smooth`, `ground` (a layer), `clear` (plants and ground cover away), `plant` (a kind). A stroke with `amounts` (the seconds it was held at each point; `strength` is then meters a second, or how fast) is one of a brush that works while it is held; without them it acts once along its line. They are put over the cooked patches as those are read (`LandWithStrokes`), so nothing is cooked again and only touched patches are computed; neighbors meet to the bit and the same strokes always give the same land, bodies included. `LevelLandSettings::strokes` (the level's file by `LoadLandStrokes`; `Application` does it), `LevelLand::SetStrokes` while it is open. The far background keeps the strokes it was opened with; water, moisture, flow, sediment and rock stay the generator's (a raised place in a lake becomes an island, a dug one beside it stays dry); at most 8 ground layers can be painted; painted plants are plant kinds, not ground cover. Test: `land_strokes_test`.
- `GenerateTerrain` can be stopped from another thread; `GetLevelLandCacheSize` and `ClearLevelLandCache` see to the generated lands kept beside the folder.
- Checked: `forest.level` opened in the editor has 54 patches, 10 lake surfaces and 73254 plants around the start; `forest_scene` has 54, 10 and 72932 (it keeps a clearing towards the lake free, in its own code).

Not in it: the far forest (`FarForest`), the trample map, footprints and clearings (`forest_scene` has its own); a game adds them through `GetTerrain`, `GetLandSource` and the others.
