# Editor: what is still to be done

The author's accepted plan (2026-11-30) for a full editor of Poligon, as convenient for a person as for an AI agent. What exists is in [editor.md](editor.md), [project.md](project.md) and [scene.md](scene.md). Remove a point from here when it is done and describe it in its topic file.

## Goal

A game is made, run, corrected and packed without leaving the editor. The editor has one layer of commands; its windows and the AI are two equal ways of using it.

## Facts the plan stands on

Read in the code on 2026-11-30, except the two marked as history.

- The engine's libraries are static; flecs, SDL3, SDL3_mixer, Jolt, ozz-animation and Assimp are DLLs. Dear ImGui and ImGuizmo are static. A game's DLL would therefore get its own copy of the engine and of Dear ImGui.
- There are no scripts: logic is a component and a flecs system in C++, compiled into the game and its editor.
- `ModelRenderer` has only `model` and `visible`. A material or shader cannot be set on an entity; the asset list gives the shader.
- For hot reload of resources there are `UnloadModel`, `DestroyTexture`, `DestroyMaterialShader` and undo by reading the level's text. The scene keeps `LoadedModel` pointers by name, so an unloaded model must also be forgotten there.
- The sun and the look of a new game are written in the template's `main.cpp`; the editor reads a `render_settings` file but does not edit it.
- Add land sets the player's start to (512, 512), the middle of the 1 km land, and leaves the entities where they were: in the map's corner (0, 0).
- A land's `_cache` folder grows (about 360 MB for each set of settings at 6 x 6 km) and nothing clears it.
- History: `model_loading_test_d3d12` under ASan once hung for 12 hours, cause unknown ([building.md](building.md)).
- History: the editor of step B passed its tests without a window and stopped with one ([editor.md](editor.md)).
- The trial game: `build/moja_gra` (outside the repository).

## The author's decisions

1. Scripts in C++ only to begin with. Lua later.
2. Dear ImGui with docking. Before the change: check the license, the vcpkg option for our pinned version and ImGuizmo, and report.
3. The engine as a DLL only in development builds, and only if the trial of stage 0 succeeds. A released game stays linked statically.
4. Play in a separate process stays beside Play in the window.
5. Outside the plan: a node graph for shaders, visual scripts, a modeling editor, many users at once, an editor of a game's user interface.

Checked for decision 2 (2026-11-30): the pinned vcpkg catalog's imgui 1.92.9 has the feature `docking-experimental` (tag `v1.92.9b-docking` of the same release, MIT). ImGuizmo 1.10 (MIT) includes `imgui_internal.h` and has code for the docking branch (`IMGUI_HAS_VIEWPORT`); vcpkg rebuilds it against the changed Dear ImGui. Not built yet: the source archive must be downloaded first.

## Rules for people and AI working together

1. A button, a shortcut and the command line call the same command (`entity.add`, `prefab.apply`, `build.run`). A test refuses a button without a command.
2. A running editor is driven by `poligon editor-command`, locally only and not reachable from the network. The same works without a window and from a script. An MCP server may come later as a layer over this; not now.
3. Levels, prefabs, materials and brush strokes are text, written stably, with small differences in git. New formats in the style of the existing files; no mini-language.
4. `describe` lists commands, components, members, ranges and descriptions; the same descriptions are the windows' tooltips.
5. A result says what changed. An error gives the file, line, reason and allowed values. Console text for a person, JSON for an AI.
6. The AI sees the scene: a picture from any camera, a picture with entities labeled, what is under a pixel, numbers, before and after compared.
7. One command checks a level: missing assets, entities under the ground, overlapping colliders, wrong values.
8. The history names who made a change. One Ctrl+Z takes back a series of the AI's. An entity a person is dragging is locked for the AI.
9. A recorded series of commands makes the same level again.

## Stages (hours of our sessions, about 125 to 185 in all)

0. Hot reload trial (4 to 6): a small game as a DLL, the engine as a DLL, 20 reloads in a row, also after adding, removing and retyping a component's member. flecs types and ids, Dear ImGui's context and allocators, Jolt, global state, PDB files blocking a build, ASan. Outside the ordinary build and not on `main` until the author decides. Then stop: result, cost, recommendation. Fallback: the game as a separate process, restarted quickly with the scene restored.
1. Shell (12 to 16, plus 10 to 15 for the AI's layer in stages 1 to 3 and 6): command layer, local connection, describe, history; docked windows with a remembered layout, the scene in a window, a file browser with thumbnails and dragging, a console, the system's file dialog, a command list on Ctrl+P, autosave and recovery after a crash.
2. Scripts and Build (6 to 9): "New script" makes a file with a component and a system; assigned in the inspector; Build in the background with the installed Build Tools, errors as data and a list that opens the file at the line; Play builds by itself; the game template gets a short CLAUDE.md.
3. Convenience (10 to 14): Add land corrected (entities to the middle of the land and to its height, one undo step), many entities at once, outline, copy and paste, snapping to a grid and the ground, search, colliders, lights and cameras shown, labeled pictures, questions about the scene, the level check.
4. Prefabs (8 to 12): an entity saved as a prefab, editing, nesting, variants, Apply and Revert, changed children.
5. Materials and shaders (12 to 18): a material as an asset, a window with a preview on a sphere, an override on an entity, choosing the shader and its parameters, "New shader", compile errors with their line.
6. Hot reload and Play in the window (20 to 30): shaders, textures, models and prefabs, then the game's code; Play, pause, a step of one tick, choosing values to keep; driven by commands: start, N ticks, input, state and picture dumps.
7. Land and look (20 to 28): brushes for terrain, ground layers and plants, clearings; strokes as text in a file of their own beside the level; only touched patches recomputed; a land build that can be stopped; clearing `_cache`; sun, time of day, fog and water in the editor. Water and moisture maps stay the generator's (a named simplification).
8. Missing windows and components (15 to 25): import and model settings, animation preview, particles, triggers, sounds, paths, navigation mesh, keys, profiler. Recast/Detour is a new dependency: stop and ask.
9. Release from the editor (8 to 12): cooking and the game's package by one command, icon, version, a test of the package.

## Hot reload: rules

- A reload: the scene to text, the code exchanged, the text read. Members of the same name and type stay.
- A failed build changes nothing.
- Off while recording and replaying.
- The first version does not keep bodies' velocities or state outside components; say so in the documentation.

## Every stage is done when

- Every function is carried out and checked without a mouse, with a test and an example.
- The editor was also run in a real window; the test with a window covers the new windows.
- Full `tools\check.ps1`: `CHECK PASSED`; documentation in English and Polish; a commit in English without a Co-Authored-By line.
- A short report: what works, simplifications, what the author should click (at most 5 points). Convenience in the window is not called confirmed until the author confirms it.

## Limits

- Nothing is pushed; no releases.
- The theHunter port is not changed or built without consent and must not start linking `poligon_scene`. The engine's API is only extended; the model format and the cook version change only after asking.
- Determinism and the ordinary static builds keep working; default pictures unchanged.
- A new dependency, a download or a change outside the project folder: stop and ask. The trial game's folder in `build/` is fine.
- Parallel agents only after asking and naming the cost.
- The card's load is raised in small steps; tests run with `SDL_ASSERT=break`.
