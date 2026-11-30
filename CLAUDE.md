# Poligon

A game engine for PC (Windows) built for work with an AI agent. The name is deliberate ("poligon" is Polish for a proving ground): it is where the agent proves that its code works.
This file is the table of contents and the rule book. Details live in topic files linked from here.

## Table of contents

- Building, presets, the quick check, tests in parallel, keeping tests cheap, dependencies, adding tests and examples: [docs/en/building.md](docs/en/building.md)
- Game loop, tick and frame, headless mode, command line: [docs/en/game_loop.md](docs/en/game_loop.md)
- Renderer, graphics quality presets (low to ultra), render targets, blended transparency, ground strips (roads), point and spot lights, the sky from the atmosphere and the time of day, the sky's own brightness, water surfaces, volumetric clouds, sky light and haze, math conventions, textures and materials, HLSL shaders, backends, frame dumps and image comparison: [docs/en/rendering.md](docs/en/rendering.md)
- A game's own shaders: material shaders (Vertex, Surface, Light, Ambient) on every pass and draw path, the public HLSL library, render passes at seven points of the frame, `poligon_shader_tool` and the CMake functions, shaders in the asset list, texture channels, what poligon-dev holds: [docs/en/shaders.md](docs/en/shaders.md)
- Rendering work agreed but not done yet (FSR 2, stopped: how much it would cost): [docs/en/rendering_roadmap.md](docs/en/rendering_roadmap.md)
- ECS (flecs): rules, changes during a system, JSON state dump, state hash, repeatability test: [docs/en/ecs.md](docs/en/ecs.md)
- Level editor: one command layer for windows, scripts and agents (`poligon editor-command`, `describe`, results that say what changed, history with authors), `EditorDocument`, the `editor` program with docked ImGui windows and ImGuizmo handles, Play, recovery after a crash, a game's own editor: [docs/en/editor.md](docs/en/editor.md)
- The full editor: the author's plan in stages, all done 2026-11-30, with its decisions and rules: [docs/en/editor_roadmap.md](docs/en/editor_roadmap.md)
- Game projects: the project file the editor opens and the game reads, `poligon new`, scripts, the game's code as a DLL the editor builds and exchanges (`poligon_dev.dll`, `poligon_add_game`), Build and Play, a build folder as a package, releases (`poligon release`, version, icon): [docs/en/project.md](docs/en/project.md)
- Scene and Application: entities with models, bodies, lights, sounds and cameras run by the scene's systems, levels and prefabs as text, `RunApplication` (a layer over the engine, not in `poligon_runtime`): [docs/en/scene.md](docs/en/scene.md)
- Input as actions, bindings, recording and replay, recording file format: [docs/en/input.md](docs/en/input.md)
- Determinism: what is guaranteed, how to compare two runs and find the tick where they diverge, what breaks it: [docs/en/determinism.md](docs/en/determinism.md)
- Crashes: report with call stack, program exit codes, how to read a report: [docs/en/crashes.md](docs/en/crashes.md)
- Debug windows (Dear ImGui), render settings file, debug views, free camera: [docs/en/debug_tools.md](docs/en/debug_tools.md)
- Skeletal animation: skeleton and clips from model files, skinned meshes, joint matrices, layers by body part and additive clips: [docs/en/animation.md](docs/en/animation.md)
- Physics: bodies, characters, rays, bone shapes that rays hit, how it stays deterministic, the pattern for flecs: [docs/en/physics.md](docs/en/physics.md)
- Sound: sounds in the world on SDL3_mixer, the listener, distance and delay, mixing into memory for tests, sounds in the asset list: [docs/en/audio.md](docs/en/audio.md)
- Particles: the emitter in the world module (repeatable for a seed, state dump), drawing them in the renderer, why no library: [docs/en/particles.md](docs/en/particles.md)
- Vegetation: instancing, levels of detail and fading between them, impostors, ground cover made on the fly, plant rules that read the terrain maps, water and shore plants, grass and flowers made by code, trampled paths, cells, making simpler tree meshes, what shadows cost: [docs/en/vegetation.md](docs/en/vegetation.md)
- Assets and levels: the asset list, the cooker and texture compression, loading by name from a folder or an archive, textures shared between models and freeing models, plants made from models and their settings in the list, the level file, the level's land (`LevelLand`): [docs/en/assets.md](docs/en/assets.md)
- World streaming: patches, the window around the camera, background loading, what keeps it deterministic, patches computed from the whole land: [docs/en/streaming.md](docs/en/streaming.md)
- Terrain: the terrain generator (uplift, erosion, lakes, maps), ground layers chosen by the maps, height maps, real elevation data from Geoportal and its pitfalls, the terrain tool, the Batorz map: [docs/en/terrain.md](docs/en/terrain.md)
- Layout: `engine/` (libraries per area: core, ecs, render, animation, physics, audio, assets, world, debug, scene, editor, all linked by `poligon_engine`; headers in `engine/include/poligon/<area>/`, sources in `engine/src/<area>/<module>/`; layers and how to add code: [docs/en/building.md](docs/en/building.md)), `game/` (toy game `toy`), `examples/<area>/` and `tests/<area>/` (grouped like the engine), `tools/` (scripts, `image_compare`, `state_compare`, `model_viewer`, `forest_scene`, `image_tool`, `terrain_tool`, `impostor_baker`, `asset_cooker`, `shader_tool`, `editor`, `game_host`, `project_tool`, `package_dev`), `cmake/`, `docs/en/` and `docs/pl/`.
- While working run the quick check `powershell -ExecutionPolicy Bypass -File tools\check.ps1 -Quick`; before every commit run the full `powershell -ExecutionPolicy Bypass -File tools\check.ps1` (author's decision of 2026-11-01). Only `CHECK PASSED` from the full check means it works. Exception for the stages of [docs/en/editor_roadmap.md](docs/en/editor_roadmap.md) only (author's decision of 2026-11-30): a stage is committed on `tools\check.ps1 -Presets dev,analyze`, and the full check with AddressSanitizer is run after stages 4, 6 and 9.

## Project state

Details, measurements and limits of every feature are in the topic files; history is in `git log`. Only what tells where things stand is kept here.

- Milestones 1 to 6 are complete: the verification layer (headless runs with a fixed step, input recording and replay, JSON state dump and hash, PNG frame dumps, determinism test, crash reports), models and textures, scene look, in-game tools, skeletal animation, physics.
- Milestones 7 and 8 (terrain, vegetation, water) are done as far as the goal scene needs: a terrain generator simulating uplift and erosion (6 x 6 km at 1 m, bit-identical for a seed, with water, moisture, flow, sediment and rock maps), streamed land in 512 m patches with double world positions, `Vegetation` with levels of detail, impostors and dithered fades, ground cover, planting by rules from the maps, grass made by code, a trample map, water surfaces, volumetric clouds, the atmosphere sky with the time of day, `FarForest` beyond the plants' patches. `forest_scene` runs on all of it.
- Graphics presets low to ultra; medium is the GTX 980 target (at most 16.7 ms at 1920 x 1080 in every measured view). Last measured over 800 frames in the four views of `forest_scene`: low 3.5 to 4.9 ms, medium 6.1 to 8.6, high 8.7 to 13.2, ultra 18.6 to 35.3. Every change to the renderer is measured against medium.
- Release 0.1.0 (2026-10-26): MIT license, holder Hubmac; public repository https://github.com/HubmacPL/poligon with GitHub Release v0.1.0 (program zip and asset archive; only CC0, CC-BY and approved assets, `tools\assets\ATTRIBUTION.md`). The development package `poligon-dev` (`tools\package_dev.ps1`) lets a game build without Poligon's source or vcpkg.
- Since 2026-10-25 the work follows the author's list of gaps for a theHunter Classic port, kept in `docs/ENGINE_GAPS.md` of the port's repository (`..\thehunter-classic-port`). That file's table is the record of what is done (as of 2026-11-16: 1 to 5, 7, 8, 14, 17, 19 to 22, 24, 26 to 39, 41 to 43, 47 to 50, 53 done, 9 closed on the port's side; 6, 10 to 13, 15, 16, 18, 23, 25, 40, 44 to 46, 51, 52 open). The latest: a game's own shaders (31, `docs/en/shaders.md`), material shader values at run time and on impostors (32), impostors baked by the cooker (33) and lit as their meshes (34), root motion and the animation player's state as values (35), skeletons made of weighted joints only (36) and a full model's skeleton holding every joint of its simpler levels (37), shadows focused ahead of the camera (41, `Environment::shadow_focus_ahead`) and the sun's own highlight color with ambient light from two given colors in a game's shader (38, `DirectionalLight::specular_color`, `HemisphereAmbient`, shader contract 1.2), casters cut at the focus plane pixel by pixel with a soft fade (43, `Environment::shadow_focus_fade`), `bloom` and `exposure` for a game's final pass (39), contrast adaptive sharpening (42, `PostSettings::adaptive_sharpening`), animation layers by body part and additive clips (47, `AnimationPlayer::AddLayer`), bone shapes that rays hit (48, `PhysicsWorld::AddBoneShapes`), view models (49, `Renderer::BeginViewModel`), sound (50, `poligon/audio/audio.h`, SDL3_mixer) and joints no vertex follows kept by the asset list (53, `keep_joint`, `AnimationPlayer::GetJointModelMatrices`). Cook version 12. After a gap the port gets the steps it must take (rebuild, recook).
- SDL 3.4.18 is used from our overlay port `ports/sdl3` with two Direct3D 12 descriptor heap patches (`docs/en/rendering.md`, Backend); SDL issue 16369 is open.
- `forest_scene` is a showcase and measuring tool, not a product: it holds only the scene's data and choices. Mechanisms that appear there are debt to be moved into the engine (the land's is `LevelLand` since 2026-11-29; the scene keeps its own code as the reference). Test animal: the Khronos "Fox" sample (`poligon-assets/source/khronos/fox`, CC0 model, CC-BY 4.0 animations); a realistic animal model is still to be found or bought by the author.
- The real Batorz terrain (6 x 6 km from Geoportal, `poligon-assets/source/terrain/batorz`), the TIFF reader and `HeightMap` stay, though `forest_scene` runs on generated terrain since 2026-10-15.
- Git: branch `main`, remote `origin` (public). Push only when the author asks. The toy game is a test bed for the engine, not a product.

## Roadmap

Goal scene: about 1 km² of terrain with forest and a lake, one animal species, a player walking in first person. It should look impressive. The milestones that lead there (2 to 8) are behind us; what remains is the port's gap list and the open points below.

Since 2026-11-17 the author's plan "a layer over the API plus an editor": A the scene and `Application` (done, [docs/en/scene.md](docs/en/scene.md)), B an editor of entities and level objects (done, [docs/en/editor.md](docs/en/editor.md)), C the land, plants and water of a level (`LevelLand`) in `Application` and the editor with their settings (done 2026-11-29, [docs/en/assets.md](docs/en/assets.md), The level's land), D brushes for terrain and plants (done 2026-11-30 as stage 7 of the editor), E game projects: a project file the editor and the game read, and `poligon new` (done 2026-11-29, before D by the author's decision, [docs/en/project.md](docs/en/project.md)). The full editor (stages 0 to 9 of [docs/en/editor_roadmap.md](docs/en/editor_roadmap.md): prefabs, materials and shaders, Play in the window with hot reload, brushes, navigation, animation and other windows, releases) is done 2026-11-30; the author has yet to try it by hand. The port must not be affected: it does not link `poligon_scene`.

Sound is in (gap 50, 2026-11-16). Networking, Lua scripting and gamepad come after milestone 8.

## What this is

- A C++ framework/library on which a game is written in code. The level editor is a separate program.
- For the author only, for now. Nothing is built for outside users yet, but publishing must stay possible.
- Target games: open terrain, vegetation, animated animals and humanoids (theHunter Classic, a fishing game, an open-world survival). Mostly 3D, 2D possible.
- The key part of our own is the verification layer for the agent: headless runs, frame dumps, game state dumps, input recording and deterministic replay (same machine, same executable). Anything that lets the agent find out by itself whether a change works matters more than convenience of writing by hand.

## Standing rules

1. **Library first.** Before writing any non-trivial code, look for an existing library that does it and fits the license rules. If there is one, use it and say so; write our own only when nothing suitable exists, and say why. The author asked for this explicitly: less code of our own is better.
2. **Licenses.** Dependencies of the engine and the game: MIT, BSD, Apache 2.0, zlib, Boost, MPL 2.0 only. No GPL or LGPL. Check the license of every new dependency (and of what it pulls in) at the source and report it before adding. Tools that run as separate programs (Blender, shader compiler) may have any license.
3. **Verify, do not remember.** State of libraries and licenses is checked online or in the repository. When something is from memory, say so.
4. **No silent shortcuts.** If there is a cheaper way, describe it with the cost of both versions and wait for a decision. In the report, name every simplification.
5. **Clean history.** No third-party assets, unlicensed code, passwords or private paths in the repository. Downloaded models and textures live outside the repository.
6. **Engine and game are separate.** The game knows the engine; the engine never includes game code.
7. **Boring API.** The agent does not know this engine from training. So: one small runnable example per engine feature, built and run on every check; predictable names as in well-known engines; no mini-languages or clever macros. Libraries (flecs, GLM) are used directly, not wrapped.
8. **Hardware.** Must run on Windows 10 with a GTX 980 (Direct3D 12 feature level without ray tracing, Vulkan 1.3, 4 GB). No technique may require what that card lacks: no ray tracing, no mesh shaders. Check before proposing a rendering technique. Since 2026-10-15 quality is no longer fitted to this card: it is scaled by the graphics presets (low to ultra), and the card is the target for medium.
9. **Documentation.** `CLAUDE.md` is in English. Topic docs exist in English (`docs/en/`) and Polish (`docs/pl/`) with the same file names; change both in the same commit.

## Working mode

- Conversation with the author is in Polish. Code, comments and commit messages are in English.
- Work in whole milestones, not step by step. Commit after every green check. Report at the end of a milestone, briefly; the author dislikes long reports.
- Stop and ask only for: a new dependency, a change outside the project folder, a download, a departure from the plan, or something only the author's eyes can judge. If the author seems to have forgotten a decision, ask.
- Estimates in hours of our sessions. So far real time has been about a tenth of the estimates.
- Ask before starting parallel agents and give the token cost.
- For a large step: approvals collected in one list up front, look-only judgments not waited for (screenshots of fixed views in every preset into one folder), a short report after every point.
- Do not create plan or analysis documents unless asked. This file is the exception.
- The author knows C++. Explain game-engine terms on first use.

## Decisions made (do not reopen)

- Language: C++. Rust with Bevy was rejected.
- Our own core assembled from separate libraries. Wicked Engine as a base was rejected.
- MSVC from Visual Studio 2022 Build Tools, x64, CMake, command-line builds. The Visual Studio installation is not changed (compiler messages stay Polish).
- vcpkg: the copy bundled with Build Tools, manifest mode, package catalog pinned to a commit in `vcpkg.json`. The author's separate vcpkg copy outside the project is not touched.
- Renderer: our own, on SDL3 GPU (zlib). SDL3 also provides the window, input and audio. Plain HLSL shaders compiled at build time. bgfx and Filament were rejected. Diligent Engine (with its ready-made PBR, shadows and post-processing) was considered twice and rejected both times, the second time on 2026-10-13 after a detailed review; do not raise it again.
- Graphics backend: Direct3D 12 by default, because its debug layer works on this machine out of the box. Vulkan is built and tested as the second backend; every image test runs on both. Image comparisons between backends use a wider tolerance (drivers differ in anisotropic filtering).
- Shader compiler DXC (NCSA license, not on the list) is allowed only as a build-time tool. Shipping `dxcompiler.dll` with a game would be a new dependency and a separate decision. poligon-dev carries `dxcompiler.dll` for building a game's shaders, never Microsoft's `dxil.dll` (2026-11-03).
- Math: GLM (under MIT), used directly, always through `poligon/core/math.h`.
- Images: `stb_image` and `stb_image_write` from the stb package.
- Level editor handles: ImGuizmo 1.10 (MIT), approved on 2026-11-17 over handles of our own; tool side only (`poligon_editor`).
- Debug windows: Dear ImGui (MIT) with its SDL3 and SDL GPU backends, from vcpkg. Used directly (`ImGui::` calls in game code); never active in headless mode. The docking branch since 2026-11-30, for the editor's windows. Every setting a window can change must also be settable from code or from a file, so the agent can reproduce what the author set by hand.
- Skeletal animation: ozz-animation (MIT), approved on 2026-10-14 over a player of our own because blending by body part and foot placement come with it. Built as DLLs from our own vcpkg port in `ports/ozz-animation`, since the vcpkg catalog does not have it. Hidden behind `poligon/animation/animation.h`, like Assimp behind `model.h`.
- Sound: SDL3_mixer 3.2.4 (zlib, in vcpkg, WAV and OGG through its own stb_vorbis), approved on 2026-11-16; miniaudio was the other candidate (its licence, Unlicense or MIT-0, is not on the list). Hidden behind `poligon/audio/audio.h`.
- Physics: Jolt Physics 5.6.0 (MIT, in vcpkg, a DLL), approved on 2026-10-14. Bullet was considered and rejected (no development for games since 2022, determinism not a goal); writing our own was rejected. Hidden behind `poligon/physics/physics.h`. Single-threaded on purpose. Jolt's own code is not to be modified; if a need arises that it does not cover, stop and ask.
- Navigation: Recast and Detour 1.6.0 (zlib, in vcpkg, static), approved on 2026-11-30, license read at the source. Hidden behind `poligon/world/navigation.h`.
- Model import: Assimp (BSD-3), linked into the engine, behind `poligon/assets/model.h`. Any format Assimp reads is accepted. cgltf was approved earlier and then dropped in favor of Assimp.
- Models for the goal scene: the agent searches (Poly Haven is CC0), presents candidates with pictures from `model_viewer`, the author chooses. Every download is shown first (file, source, size). Downloaded files live in `poligon-assets/source` next to the project folder, outside the repository; cooked files in `poligon-assets/cooked`.
- ECS: flecs (MIT). Typed C++ API only; query strings and flecs script are forbidden. Every component registers its members. All systems are created at startup, before any entity is deleted, each with an explicit phase (flecs orders systems by id, and a recycled id breaks the order). Single-threaded. The flecs REST server only in development builds. EnTT was rejected.
- Archives of a released game: our own format with hashed names and no encryption (2026-10-14; keeps casual hands out, encryption judged not worth it).
- Cheaper shadows were judged not worth it (about 1 ms, 2026-10-14).
- Sharpening after TAA: AMD FidelityFX CAS (MIT), its two shader headers kept unchanged in `engine/src/render/shaders/third_party/fidelityfx_cas` (2026-11-14). A game's final grade of the picture is a render pass at `BeforeToneMapping` reading `bloom` and `exposure`, not a separate kind of shader (2026-11-14).
- The terrain generator stays a simulation of the whole land, run when the land is cooked into patches (2026-10-26).
- State dump is our own (`poligon/ecs/state_dump.h`), because flecs' `world.to_json()` truncates floating-point numbers.
- Determinism: identical state JSON from two replays is a hard requirement. PNG frames are compared with a tolerance.
- The editor has one layer of commands; every button runs one (2026-11-30, `docs/en/editor_roadmap.md`). The engine as a DLL in development builds only, for hot reload; a released game is linked statically.
- Memory safety is the verification layer's job: AddressSanitizer preset, warnings as errors, static analysis, crash reports with call stacks.
- The engine does not force ECS on a game: every module has a plain C++ API, and flecs is for the game's living state (player, animals, items), where it gives the state dump, the state hash and a repeatable order of systems. Static masses (trees, grass, rocks, terrain) are never entities.
- Scripting comes after milestone 8. Decided on 2026-10-15: no language of our own (the agent would not know it, and it would cost years), no Python translated to C++ (no mature tool, two languages to debug). The main candidate is an embedded Lua for game logic; Python stays on the tool side (Blender scripts).
- Module names are plain English words as in well-known engines (`wind`, `vegetation`, `terrain`), never brand names, because the agent must understand a name without looking it up (rule 7). Brand names, if ever wanted, go into one list in the docs at publication, not into the code.

## Library candidates (not yet added)

None at the moment.

## Open

- Clearings in the plant rules; moving `forest_scene` onto `LevelLand` (it stays as the reference for now).
- Loading a state dump back (save games; replaying a bug from the tick before it): not done; comes with the first save-game feature.
- Waiting for the author's decision: the text for SDL issue 16369 (not sent); what to do about 16 point and spot lights costing 0.7 to 2.1 ms (0.5 ms was asked for); a shared or background-built shape for convex hulls (`docs/en/physics.md`); shadows, the sky light map, fog and exposure for a game's own render passes; moon, stars and the night sky.
- A game without physics not linking Jolt would need `poligon_world` split further (plants make colliders). A 32 km land would need a tiled terrain generator.
