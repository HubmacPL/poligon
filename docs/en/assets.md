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
- Model settings: `source` (any format Assimp reads), `lod` (simpler levels, most detailed first; their nodes are matched to the full model's by name), `impostor` (a file baked by `impostor_baker`), `max_size` (largest size of the model's textures), `occlusion_direct` (0 to 1, given to all the model's materials: how much of their occlusion maps also darkens direct light, see `Material::occlusion_direct` in [rendering.md](rendering.md)).
- `blend_as_cutout NAME` (model, may repeat): a material the file marks as glTF `BLEND` is cooked as a cut-out at 0.5 instead, by name (the rest of the line, spaces included; `*` for all). Many files mark leaves as `BLEND`, and blended parts are drawn one at a time, sorted, so leaves must not blend. A name the model does not have is an error.
- An unknown word, a missing source, a name used twice or a setting of the wrong kind is an error that names the line (`LoadAssetList`, `ParseAssetList`).

## Cooking

- `CookAssets(list, list_path, source_folder, cooked_folder)` writes one file per asset, named after it (`trees/pine` becomes `trees/pine.pmodel`, `ground/forest_floor_color` becomes `ground/forest_floor_color.ptex`). An asset is cooked again only when its cooked file is missing or older than the list or any of its sources, or when the cooker itself changed (`kCookVersion` in `cook_version.txt`). A failed asset is reported and the others go on. `forest_scene` cooks on start: 31 assets in 15 s the first time, nothing after that.
- `asset_cooker LIST SOURCE_FOLDER COOKED_FOLDER [--level LEVEL [--terrain-cache FOLDER]] [--pack ARCHIVE]` does the same from the command line; `--level` also cooks the streamed world the level names (`CookLevelWorld`, see [streaming.md](streaming.md)): the land is generated (kept in the terrain cache), its ground layer weights made from the level's `ground` blocks, and both cut into patch files `NAME/X_Z.ppatch` with a description `NAME.pworld`. It is cooked again only when the generator's settings, the ground layers or the patch size change.
- Textures (`.ptex`, `SaveCompressedImage`): block-compressed with stb_dxt (public domain / MIT) with every mipmap, computed as `Renderer::CreateTexture` computes them (coverage-preserving for cut-outs); block-compressed chains end at 4 x 4, because Direct3D 12 cannot copy smaller levels of them. Sizes must be multiples of 4.
- Models (`.pmodel`): meshes, instances, materials, the skeleton, the animation clips built by ozz-animation and stored as its archive (`AnimationSet::SaveArchive`; a game loads them ready to play, without building, as `LoadedModel::animations`, and `model.animations` stays empty), each material's values (emission and the occlusion map's uv set included) and five images compressed (color BC1, or BC3 for cut-outs; normal map BC5; occlusion-roughness-metallic BC1; emission BC1; occlusion BC4), the simpler levels' meshes and the impostor's two pictures (BC3). Normal maps keep x and y only; shaders rebuild z (`mesh.frag.hlsl`, `terrain.frag.hlsl`), which works for uncompressed maps too.
- Format 3 of `.pmodel` (cook version 4): vertices carry the second set of texture coordinates (`uv1`), materials an occlusion image of their own and its uv set. Format 2 files still load: their vertices get `uv1 = uv`, their materials no occlusion image, their impostors no occlusion. The importer takes glTF `occlusionTexture` (Assimp's lightmap texture, or ambient occlusion in other formats) with the set it reads (`AI_MATKEY_UVWSRC`, checked on a file by `tests/render/occlusion_map_test.cpp`): in the ORM image and read with the first set it is that image's red (`occlusion_in_orm`), otherwise an image of its own (`ModelMaterial::occlusion_texture`, `occlusion_uv_set`); sets above 1 are left out with a warning. Before, an occlusion image other than the ORM image was ignored.
- Format 4 of `.pmodel` (cook version 5): materials carry `occlusion_direct`. Format 3 and 2 files still load with 0.
- Format 5 of `.pmodel` (cook version 6): materials carry `blend`. Older files still load, as they were cooked: a glTF `BLEND` material in them stays a cut-out at 0.5 until it is cooked again, which the new cook version does by itself for anything listed in an asset list.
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
- `GetLoadProgress()` counts requested models and the sizes of their cooked files, done and in all; `GetLoadErrors()` lists failed models, each error naming its model. A failed model does not stop the others.
- A model is loaded once whichever way: `LoadModel` on a model that is requested waits for it (or reads it itself when no thread has begun it) and uploads it at once, ahead of the queue; afterwards `LoadModel` and `FindModel` give the same object. Requesting a model loaded before counts it as done.
- Determinism: renderer handles follow the request order, whatever order the threads finish in, and the data is the same (`tests/assets/model_loading_test.cpp`: 1 and 4 threads, folder and archive). How many models one call uploads depends on timing, so a program that creates other renderer resources between its `UploadLoadedModels` calls (streamed land, say) may see handles in another order from run to run; `FinishLoading` before such work keeps them fixed.
- Threads read ahead until 512 MB of read models wait for the card, then only the next one in line, so that a long list is not held in memory at once.
- `AssetLibrary::ReadFile` (and so loading from a folder or a `POLIPAK1` archive) is safe from several threads at once: an archive is opened anew for every read. The rest of `AssetLibrary` is for the main thread.
- Measured on 2026-10-28 (release, GTX 980, SATA SSD) with the port's 73 plant models (229 MB, leaves 1024 x 1024): `LoadModel` one after another took 3.6 s from a folder and 1.66 s from an archive before (folder files were read byte by byte, uploads went one command buffer per mip level); now `FinishLoading` takes 0.53 to 0.59 s with the files in the system's cache and 0.76 to 0.82 s from a cold disk (4 threads; 1 thread 1.2 to 1.3 s cold, `LoadModel` in turn 1.6 to 1.8 s cold). The upload on the main thread is about 0.47 s of it, roughly 20 ms per 32 MB. `examples/assets/model_loading` measures any cooked folder: `example_model_loading OUT --assets COOKED [--archive FILE] [--threads N] [--limit MB] [--sequential]` (`--limit 0`: FinishLoading). Cold-disk numbers were taken after opening every file once with `FILE_FLAG_NO_BUFFERING`, which makes Windows drop its cached pages (no administrator rights needed; reading the 219 MB archive went from 0.10 s to 0.72 s).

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

## The level file

```
poligon-level 1

terrain.seed 1               # any TerrainGeneratorSettings by name
terrain.relief 110
render_settings look.txt     # optional, relative to this file
player_start lake            # or: player_start X Z TURN (meters on the map, degrees)
object rocks/boulder 3538 5112 40 2.2    # asset, map x, z, turn, scale
world worlds/forest          # optional: the land is streamed from this cooked world
world.patch_size 512
world.background_spacing 64

ground ground/forest_floor   # a ground layer: its textures NAME_color and NAME_normal
tile 3                       # meters after which they repeat
strength 0.35
moisture 0 0.45 0.15         # conditions on the maps, as in plant rules
patch 45 0.45
```

- `LoadLevel`, `ParseLevel`, `SaveLevel` (`poligon/world/level.h`). Unknown words and bad values are errors that name the line; lines whose first word another reader takes (for example the plant rules) are kept in `Level::other_lines`.
- `player_start lake` uses `FindLakeViewpoint` (`poligon/world/terrain_generator.h`): gentle ground 150 to 500 m from the largest lake, as high above it as possible with its middle in view.
- `SetTerrainGeneratorSetting` / `GetTerrainGeneratorSettings` read and write generator settings by name; `terrain_tool generate` uses the same names.
- Ground layers (`ParseGroundLayers`, `poligon/world/terrain.h`) are blocks like plant rules, at most eight, numbered in the order of the file; the two readers pass over each other's blocks. They choose where each ground texture covers the land (`TerrainLayerRule`); a streamed world bakes their weights into its patches.
- `forest_scene` reads `tools/forest_scene/forest.level`: the default land, the start above the lake, three boulders put by hand, 7 ground layers, 18 plant rules, and the streamed world it is cooked into (`worlds/forest`).
