# Level editor

A program that opens a level file, shows its entities ([scene.md](scene.md)) and its things put by hand, lets them be added, moved, turned, scaled and changed member by member, undoes and redoes, and saves the level back as the same text the agent reads and writes. Every operation of its windows is a function of `EditorDocument`, so a test or the agent does from code what the author does with the mouse, and the result is the same file.

Header: `poligon/editor/editor.h`. Library: `poligon_editor` (area `editor`, tool side: a released game does not link it). Program: `tools/editor` (`editor.exe`). Example: `examples/editor/editor`. Test: `tests/editor/editor_test.cpp`; the program itself is run without a window on every check (`editor_runs_headless`).

**State (2026-11-17): built** as step B of the author's plan. Handles: ImGuizmo 1.10 (MIT, Cedric Guillemet; depends on Dear ImGui only; from vcpkg), approved by the author on 2026-11-17 over handles of our own.

## The program

```
editor PROJECT.poligon                                  (game projects: project.md)
editor --level PATH --assets COOKED[;COOKED] --asset-list assets.txt --prefabs FOLDER --land FOLDER --game GAME.exe
```

- Windows: **Level** (the entities as a tree: click selects, dragging one onto another puts it under it, onto "drop here: top level" takes it out; below, the things put by hand), **Inspector** (the selected entity's name, its prefab, every component with a widget per member: numbers and vectors drag, bools tick, enums and assets are lists, rotations are shown as angles in degrees, colors as a color picker, everything else as text; the cross on a component removes it, "add a component" adds one; a thing put by hand has x, z, turn and scale), **Assets** (prefabs from the folder and models from the asset list: a click adds an entity, Shift+click a thing put by hand, 6 m ahead or where the view meets the ground), a status line with the file, `*` when it is changed, and the last message.
- **Land**: the level's land ([assets.md](assets.md), The level's land). *Terrain*: the world's name (which gives the level a land), patch size, the player's start, every setting of the generator. *Ground*: the ground layers. *Plants*: the plant and cover rules. *Water*: the lakes' look. Water and plants change at once (plants when the mouse is let go); terrain and ground layers when **Build** is pressed: the land is generated on a thread of its own with the old one still shown, then it goes while the new one is cooked into patches. Settings no land can be made of are refused with a message. A level without a world has **Add land** instead: a world named after the level's file, 1 x 1 km of hills with a hollow, grass and flowers, built at once, as one step to undo (save the level first). The project's `land` folder or `--land` is where it is cooked; without either the cooked land is only read, from `--assets`. Entities and things put by hand are added where the view meets the ground.
- In the picture: a click selects what is under the cursor (the box around a model or a shape; entities that draw nothing are small blue cubes, the selected one yellow); the handle moves (W), turns (E) or scales (R) the selection, in the world or in the entity's own axes (menu Handle). A thing put by hand moves along x and z, turns about y and scales evenly.
- Keys: with the right mouse button held over the picture the mouse looks around and W/S/A/D fly, E and Q up and down; the middle button only looks; the wheel goes forward and back; the arrow keys (or I/J/K/L, U and O) fly without a button; Shift faster. Ctrl+Z undo, Ctrl+Y redo, Ctrl+S save, Ctrl+D duplicate, Del delete.
- File: New project, Open project, Cook assets ([project.md](project.md)), New level, Open level, Save, Save as (a path typed in; no system file dialog). What would lose unsaved changes asks first, closing the window too. **Play** saves the level beside the edited one as `NAME.play.level` and starts the game given by `--game` with `--level` that file (and `--land`).
- A level changed on disk by another program (an agent, a text editor) is noticed within about a second: read again at once when nothing here is unsaved (one step, Ctrl+Z takes it back), else asked about: read the file, or keep what is here. Saving over a changed file asks too. A file that does not read changes nothing and the status line says why.
- Comments and blank lines of the file stay when it is saved: each before the line it stood before, found by what the line is (`KeepLevelComments`); those of a line that is gone go to the next one.
- `--camera X,Y,Z,TURN,TILT` places the view (degrees as the free camera's: turn 0 looks along -Z, 90 along -X); a Y beginning with + is meters above the ground: `editor hunt.poligon --headless --ticks 2 --camera 512,+2,512,90,-5 --dump-frame view.png`.
- The editor does not run the scene's systems or the game's: nothing falls or plays while editing; skinned models stand in their rest pose, children on joints at the joint's rest place.
- A game with components of its own builds its own editor: a program that calls `RunEditor` with `EditorConfig::register_components` (and `level_words` for the lines it reads itself).

## EditorDocument

```cpp
poligon::EditorDocument document(services, poligon::MakePrefabFolderSource("prefabs"), register_game_components);
document.Open("levels/reserve.level", error);
const flecs::entity crate = document.AddPrefab("props/crate", poligon::Transform({3.0, 0.0, 2.0}), error);
document.SetMember(crate, "Transform.position", "3 0.5 2", error);
document.Undo();
document.Save(error);
```

- File: `New`, `Open`, `OpenText`, `Save`, `SaveAs`, `GetText` (the whole file as it would be saved, its comments kept), `IsDirty`, `IsChangedOnDisk`, `Reload` (the changed file, as one step), `KeepOverDisk`; `Save` refuses a file another program changed unless told to overwrite.
- Selection: `Select`, `SelectObject`, `ClearSelection`, `Pick(ray)` (the nearest entity or thing put by hand the ray hits).
- Changes, each one step to undo: `AddEntity`, `AddPrefab`, `DeleteSelection`, `DuplicateSelection` (in the same place, under the same parent, with a free name), `SetMember` (text as in a level file), `AddComponent`, `RemoveComponent` (not `Transform`), `Rename` (refused when a sibling has the name, or for a space, dot or colon), `Reparent` (keeps the place in the world; refused under itself), `AddObject`, `SetObject`, `SetTransform`, `SetTerrainSetting`, `SetWaterSetting`, `SetWorldSettings`, `SetPlayerStart`, `SetGroundLayers`, `SetPlantRules`. `BeginChange` and `EndChange` make all changes between them one step: a drag of a slider or a handle.
- `Undo`, `Redo`, `CanUndo`, `CanRedo`. A step keeps the whole level as text (and what was selected): an undo reads that text back, so entity handles taken before an undo or redo belong to deleted entities (find them again by name or through the selection). Simple and exact; it costs a read of the level per undo (fine for hundreds of entities, slow for tens of thousands).
- `GetWorldTransform`, `UpdateWorldTransforms` (places without running systems), `GetObjectTransform`.

## Checked

- `editor_test`: a level opens unchanged; a prefab is added and selected and written with its prefab and its two changed members (one of them a game's own component); a wrong value is refused; two undos give the text as opened to the byte, two redos give it back with the selection; ten moves inside one change are undone at once; an entity moved to the top keeps its place in the world (to 1e-9 m) and cannot be put under itself; a duplicate gets `flag_2` in the same place; delete; a ray straight down picks the flag above the ground, beside it the ground, over the boulder the boulder; a thing put by hand is changed and duplicated 1 m beside; the saved level read into a second document gives the same text.
- `editor_runs_headless`: the program opens the scene example's level with no window and draws it (`--headless --ticks 2 --dump-frame`).
- `editor_shows_land`: a level with land is cooked and drawn without a window. `editor_runs_in_a_window`: with a window for some seconds (`--show-all`): every window and tab, the handles on an entity and on a thing put by hand, and the land built on its thread. It exists because step B was committed with an editor that stopped in its first frame with a window (ImGuizmo used before the frame began): runs without a window leave Dear ImGui out.
- `example_editor`: adds a crate and a lamp under it to the scene example's level, moves the sign and undoes it, saves.

## Simplifications (named)

- No system file dialog: paths are typed.
- No marking of the selection in the picture beyond the handle (and the yellow cube of entities without a shape).
- Bodies are not shown (no collider outlines).
- Prefabs are placed as instances; a prefab file is not edited in the editor (it is a text file).
- What a kind of plant is like (distances, wind, what blocks the player) is in the asset list, not in the editor.
- No preview of terrain settings: Build makes the whole land (a smaller `size` is quicker). A build cannot be stopped; closing the editor waits for it.
- Every combination of generator settings built leaves its file in `FOLDER_cache` (about 360 MB for 6 x 6 km); nothing removes them.
- A comment before an entity that is renamed goes to the next line (the entity is another one by its name), and comments before equal lines (two rules of one kind) follow their order.
- A level is written with every setting of the generator, also those the file did not name.
- Without a window the file is not watched.
