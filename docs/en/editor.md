# Level editor

A program that opens a level file, shows its entities ([scene.md](scene.md)) and its things put by hand, lets them be added, moved, turned, scaled and changed member by member, undoes and redoes, and saves the level back as the same text the agent reads and writes. Everything it does is a command: its windows and an agent run the same ones, with the same result.

Headers: `poligon/editor/editor.h` (the document and the program), `poligon/editor/commands.h` (the commands), `poligon/editor/connection.h` (a running editor driven by another program). Library: `poligon_editor` (area `editor`, tool side: a released game does not link it). Programs: `tools/editor` (`editor.exe`), `tools/project_tool` (`poligon.exe`, with `editor-command`). Examples: `examples/editor/editor`, `examples/editor/commands`.

**State (2026-11-30): built** as step B of the author's plan (2026-11-17) and stage 1 of [editor_roadmap.md](editor_roadmap.md): the command layer, the local connection, docked windows, files, console, history, the command list, recovery after a crash. Handles: ImGuizmo 1.10 (MIT, Cedric Guillemet; depends on Dear ImGui only; from vcpkg), approved by the author on 2026-11-17 over handles of our own. Docked windows: Dear ImGui's docking branch (MIT), approved on 2026-11-30.

## The program

```
editor PROJECT.poligon                                  (game projects: project.md)
editor --level PATH --assets COOKED[;COOKED] --asset-list assets.txt --prefabs FOLDER --land FOLDER --game GAME.exe
editor PROJECT.poligon --headless --commands script.txt --ticks 1        (a script, then the end)
editor PROJECT.poligon --headless --serve                                (answers poligon editor-command until editor.quit)
```

- Windows are docked, moved and closed with the mouse; the layout is kept in `layout.ini` of the editor's data folder (`--data FOLDER`; by default `.poligon_editor` of the project, or beside the program without one). Windows, Reset layout puts them back.
- **Scene**: the picture, drawn into a render target of the window's size. A click selects what is under the cursor (the box around a model or a shape; entities that draw nothing are small blue cubes, the selected one yellow); the handle moves (W), turns (E) or scales (R) the selection, in the world's axes or the entity's own (menu View). A thing put by hand moves along x and z, turns about y and scales evenly.
- **Level**: the entities as a tree: click selects, dragging one onto another puts it under it, onto "drop here: top level" takes it out; below, the things put by hand.
- **Inspector**: the selected entity's name, its prefab, every component with a widget per member (numbers and vectors drag, bools tick, enums and assets are lists, rotations are angles in degrees, colors a color picker, everything else text), the cross on a component removes it, "add a component" adds one. A member's description and range are its tooltip. A model or sound dropped on an asset member sets it.
- **Files**: the project's levels, prefabs, models and sounds, and its folder, with small pictures of prefabs, models and image files. A level is opened by a double click; the others are dragged into the scene (where the cursor meets the ground) or put in the middle of the view by a double click; with Shift a model becomes a thing put by hand.
- **Console**: what commands did and what failed, those of other programs too, and a line to type a command in (up and down bring back what was typed). **Problems**: the errors of the last build, a click opens the file ([project.md](project.md)). **History**: the steps with who made them; a click goes back or forward to one. **Ctrl+P**: every command, found by typing; its arguments are asked for.
- **Land**: the level's land ([assets.md](assets.md), The level's land). *Terrain*: the world's name (which gives the level a land), patch size, the player's start, every setting of the generator. *Ground*: the ground layers. *Plants*: the plant and cover rules. *Water*: the lakes' look. Water and plants change at once (plants when the mouse is let go); terrain and ground layers when **Build** is pressed: the land is generated on a thread of its own with the old one still shown, then it goes while the new one is cooked into patches. A level without a world has **Add land** instead: a world named after the level's file, 1 x 1 km of hills with a hollow, grass and flowers, built at once, as one step to undo. The project's `land` folder or `--land` is where it is cooked; without either the cooked land is only read, from `--assets`.
- Keys: with the right mouse button held over the scene the mouse looks around and W/S/A/D fly, E and Q up and down; the middle button only looks; the wheel goes forward and back; the arrow keys (or I/J/K/L, U and O) fly without a button; Shift faster. The commands' shortcuts are in the menus and in Ctrl+P (Ctrl+Z, Ctrl+Y, Ctrl+S, Ctrl+D, Del, F, F5...).
- What would lose unsaved changes asks first, closing the window too. A command that needs a file and has none asks for it with the system's file dialog. **Play** (`play.run`) builds the game's code, saves the level beside the edited one as `NAME.play.level` and starts the project's module (or the game given by `--game`) with `--level` that file (and `--land`).
- A level changed on disk by another program is noticed within about a second: read again at once when nothing here is unsaved (one step, Ctrl+Z takes it back), else asked about. Saving over a changed file asks too. A file that does not read changes nothing.
- **Recovery**: while there are unsaved changes a copy of the level is written to `autosave/` of the data folder every 30 seconds (not while something is being dragged). An editor that ends cleanly, or saves, deletes it. The next editor that opens the level and finds the copy of one that is not running any more asks: take the copy (one step, Ctrl+Z goes back to the file) or throw it away.
- Comments and blank lines of the file stay when it is saved: each before the line it stood before (`KeepLevelComments`).
- `--camera X,Y,Z,TURN,TILT` places the view (degrees as the free camera's: turn 0 looks along -Z, 90 along -X); a Y beginning with + is meters above the ground.
- The editor does not run the scene's systems or the game's: nothing falls or plays while editing; skinned models stand in their rest pose, children on joints at the joint's rest place.
- A project's components come from its module, which the editor builds, loads and exchanges ([project.md](project.md)). A game without a project builds its own editor: a program that calls `RunEditor` with `EditorConfig::register_components` (and `level_words` for the lines it reads itself). `Scene::Describe("Deer.speed", "Meters per second.", 0, 20)` gives a member its tooltip and range.

## Commands

```
poligon editor-command entity.add_prefab prefab=crate position="3 0.5 2"
poligon editor-command --json entity.set entity=sign member=Transform.position value="-3 2.5 -8"
poligon editor-command describe name=entity.
poligon editor-command view.picture path=shot.png position="0 +2 8" turn=0 tilt=-5
```

- A command has a name and named arguments, `NAME=VALUE`; a value with spaces stands in quotes (`\"`, `\\` and `\n` inside). The same line works in the console, in a script, from `poligon editor-command` and from code (`EditorCommands::Run`). Entities are named by their path, `tower/flag`; an entity without a name is `#N` among its siblings. What is left out is taken from the selection.
- `describe` lists commands with their arguments and components with their members, types, defaults, values, ranges and descriptions; `describe name=Light` or `name=entity.` only those. Every command is also a tooltip of its button.
- A result says what changed, member by member, before and after. An error gives the reason, the argument, the file and line if there are any, and what would have been right. Text for people; with `--json` one line of JSON: `ok`, `command`, `message`, `error` (`reason`, `argument`, `file`, `line`, `allowed`), `changes` (`what`, `where`, `before`, `after`), `data`. A command that fails changes nothing.
- Kinds: *change* (a step of the history, recorded), *view* (selection, camera, windows), *file*, *query*. Numbers out of a member's range are refused by `entity.set` (levels may hold them).
- **Authors and series.** The history keeps who made each step: `person` (the windows), `ai` (the default of `editor-command`; `--author NAME` another), `script`, `another program` (a file changed on disk). Steps of one author who is not a person, one after another, are one series, and one Ctrl+Z (`history.undo`) takes it back whole; `history.new_series` or `--series NAME` begins another; `history.undo steps=N` takes back N steps. Nobody can be `person` from outside.
- **An entity a person holds** (a slider or a handle being dragged) is refused to everybody else, with what is above and below it. Another entity is not: the person's drag is then two steps, one before and one after.
- **Scripts.** `history.save_commands path=FILE` writes the commands of the history's steps (`poligon-commands 1`, then one per line); run on the level as it was opened (`commands.run_script`, or `--commands FILE`) they give the same level to the byte. A drag is recorded as where it ended.
- What can be seen: `view.picture` (a PNG from the view or from anywhere, 8 frames by default so that exposure settles), `view.pick` (the entity or thing under a point of the picture, and the ground there), `window.picture` (the whole window), `entity.get`, `entity.list`, `object.list`, `land.get`, `land.status`, `level.text`, `editor.info`.
- **The connection** is a named pipe of Windows, `\\.\pipe\poligon-editor-PROCESS`, that only the user who runs the editor can open and that refuses the network. An editor with a window always has one, one without a window with `--serve`. With several editors `--pid` or `--project` chooses; `--list` shows them. Exit code of `editor-command`: 0 done, 1 the command failed, 2 no editor or a wrong command line. One request is answered at a time, at the beginning of a frame.

Adding one: `commands.Add({name, title, description, kind, parameters, shortcut, run})` in `document_commands.cpp` (needs only a document) or `app_commands.cpp` (needs the program). A button of it is `ui_.Button("name", {arguments})` (`command_ui.h`); the test `editor_buttons_have_commands` refuses a plain ImGui button, list entry or key press that does not say on its line which command it runs, or that it only changes what is shown.

## EditorDocument

```cpp
poligon::EditorDocument document(services, poligon::MakePrefabFolderSource("prefabs"), register_game_components);
document.Open("levels/reserve.level", error);
poligon::EditorCommands commands(document);
const poligon::CommandResult result = commands.Run("entity.add name=crate position=\"3 0.5 2\"", "script");
```

The commands stand on the document's functions, which can be called directly too (such a step has no command, and `history.save_commands` says so):

- File: `New`, `Open`, `OpenText`, `Save`, `SaveAs`, `GetText` (the whole file as it would be saved, its comments kept), `GetLevelText`, `ReplaceText`, `IsDirty`, `IsChangedOnDisk`, `Reload` (the changed file, as one step), `KeepOverDisk`; `Save` refuses a file another program changed unless told to overwrite.
- Entities by path: `FindEntity`, `GetEntityPath`. Selection: `Select`, `SelectObject`, `ClearSelection`, `Pick(ray)` (the nearest entity or thing put by hand the ray hits).
- Changes, each one step to undo: `AddEntity`, `AddPrefab`, `DeleteSelection`, `DuplicateSelection` (in the same place, under the same parent, with a free name), `SetMember` (text as in a level file), `AddComponent`, `RemoveComponent` (not `Transform`), `Rename` (refused when a sibling has the name, or for a space, dot or colon), `Reparent` (keeps the place in the world; refused under itself), `AddObject`, `SetObject`, `SetTransform`, `SetTerrainSetting`, `SetWaterSetting`, `SetWorldSettings`, `SetPlayerStart`, `SetGroundLayers`, `SetPlantRules`. `BeginChange` and `EndChange` make all changes between them one step (`EditorStep`: label, author, series, commands); `CancelChange` takes them back.
- `Undo`, `Redo` (a series at once), `UndoSteps`, `RedoSteps`, `GetHistory`, `GetRedoHistory`. A step keeps the whole level as text (and what was selected): an undo reads that text back, so entity handles taken before an undo or redo belong to deleted entities (find them again by path or through the selection). Simple and exact; it costs a read of the level per undo (fine for hundreds of entities, slow for tens of thousands).
- `GetWorldTransform`, `UpdateWorldTransforms` (places without running systems), `GetObjectTransform`.

## Checked

- `editor_test`: a level opens unchanged; add, change, two undos give the text as opened to the byte, two redos give it back with the selection; ten moves inside one change are undone at once; an entity moved to the top keeps its place in the world (to 1e-9 m); duplicate, delete, picking, things put by hand; the saved level read into a second document gives the same text.
- `commands_test`: calls as text and back with any value; what changed; every kind of error with what is allowed, none of them changing anything; authors, series, a held entity; 22 commands and a drag recorded and run again give the same level; every command, argument, component and member of the engine is described.
- `editor_command_headless`, `editor_command_window`: a running editor driven by `poligon editor-command` (changes, errors, exit codes, a picture, picking, scripts, saving, a level changed on disk, a level that does not read), killed with unsaved changes and recovered by the next, the pipe's access list, broken requests. The second with a window, which starts minimized.
- `editor_buttons_have_commands`: no button without a command.
- `editor_runs_headless`, `editor_shows_land`: a level, and one with land, drawn without a window. `editor_runs_in_a_window`: with a window for some seconds (`--show-all`): every window and tab in turn, the command list, the handles on an entity and on a thing put by hand, and the land built on its thread.
- `editor_camera_test`: the mouse and keys of the view. `example_editor`, `example_commands`.
- Seen in pictures of the window (`window.picture`, 2026-11-30): the layout, the scene with a handle, the inspector, the history, the command list, pictures of 23 models of `forest_scene` and of an image file. Not checked by a test: dragging with the mouse, and the system's file dialogs (what they lead to are commands, which are).

## Simplifications (named)

- No marking of the selection in the picture beyond the handle (and the yellow cube of entities without a shape).
- Bodies are not shown (no collider outlines).
- Prefabs are placed as instances; a prefab file is not edited in the editor (it is a text file).
- What a kind of plant is like (distances, wind, what blocks the player) is in the asset list, not in the editor.
- No preview of terrain settings: Build makes the whole land (a smaller `size` is quicker). A build cannot be stopped; closing the editor waits for it.
- Every combination of generator settings built leaves its file in `FOLDER_cache` (about 360 MB for 6 x 6 km); nothing removes them.
- A comment before an entity that is renamed goes to the next line (the entity is another one by its name), and comments before equal lines (two rules of one kind) follow their order.
- A level is written with every setting of the generator, also those the file did not name.
- Without a window the file is not watched (`level.reload` reads it).
- The history and the undo steps are gone when the level is opened again or the editor ends.
- Pictures of models load the models, which stay on the card; they are made one per frame and are not kept on disk. A level and a sound have no picture.
- Which windows are closed is not kept (they are open again at the next start).
- What `land.build` or an undo does to the land's files is not a step.
