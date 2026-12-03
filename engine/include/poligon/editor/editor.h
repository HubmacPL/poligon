#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "poligon/scene/scene.h"
#include "poligon/world/land_strokes.h"
#include "poligon/world/level.h"
#include "poligon/world/plant_rules.h"
#include "poligon/world/terrain.h"

namespace poligon {

class AssetLibrary;
class LevelLand;
class Renderer;

// The level editor (docs/en/editor.md): a level file with its entities and its things put by hand,
// changed through operations that can be undone, and saved back as text. EditorDocument holds the
// operations and knows nothing of windows, so a test or the agent drives it from code exactly as
// the editor's windows do; RunEditor puts the windows (Dear ImGui and ImGuizmo) on top.
//
//     poligon::EditorDocument document(services, prefab_source);
//     document.Open("levels/reserve.level", error);
//     const flecs::entity crate = document.AddPrefab("props/crate", poligon::Transform({3.0, 0.0, 2.0}), error);
//     document.SetMember(crate, "Transform.position", "3 0.5 2", error);
//     document.Undo();
//     document.Save(error);

// What a step of the history was: the command (poligon/editor/commands.h), who made it, and the series
// whose steps one undo takes back together (empty: the step stands alone).
struct EditorStep {
    std::string label;
    std::string author = "person";
    std::string series;
    // The commands that make the step again, one per line; empty when it was made another way.
    std::vector<std::string> commands;
};

// What can be selected: an entity, or a thing put by hand in the level (Level::objects[index]).
struct EditorSelection {
    flecs::entity entity;
    int object = -1;
    bool IsEmpty() const { return !entity && object < 0; }
};

// A ray from the camera through a point of the picture, for picking.
struct EditorRay {
    glm::dvec3 origin{0.0};
    glm::vec3 direction{0.0f, 0.0f, -1.0f};
};

class EditorDocument {
public:
    // `services`: a renderer and assets to show and measure models (physics and audio are not
    // used: the editor does not simulate). `register_components` is called on every new scene
    // world: a game registers its own components there (Scene::RegisterComponent) so that its
    // levels load and its components can be edited.
    EditorDocument(const SceneServices& services, PrefabSource prefabs,
                   std::function<void(Scene&)> register_components = nullptr,
                   std::vector<std::string> level_words = {});
    ~EditorDocument();
    EditorDocument(const EditorDocument&) = delete;
    EditorDocument& operator=(const EditorDocument&) = delete;

    // --- The file ---

    // An empty level (no entities, no objects).
    void New();
    bool Open(const std::string& path, std::string& error);
    bool OpenText(const std::string& text, std::string& error);
    // Saves to the file it was opened from or last saved to; false without one, and, unless
    // `overwrite`, when another program changed the file since (IsChangedOnDisk). The file's comments
    // and blank lines stay (KeepLevelComments).
    bool Save(std::string& error, bool overwrite = false);
    bool SaveAs(const std::string& path, std::string& error);
    // The whole level as its file would hold it (the level's lines, then the entity blocks).
    std::string GetText() const;
    // The same without the file's comments.
    std::string GetLevelText() const;
    // Exchanges the game's components, as when its module is built anew: the scene and its world are
    // destroyed, `exchange` is called (nothing of the game's code is in use then), and everything is made
    // again with the new components and read back from its text. The history stays. Lines the new code
    // does not know are named in `left_out` and are gone from the level (the step before still has
    // them, if the old code comes back).
    void ExchangeComponents(const std::function<void()>& exchange, std::function<void(Scene&)> register_components,
                            std::vector<std::string>& left_out);
    // Replaces the level by another text (a recovered copy). When it does not read, nothing changes.
    bool ReplaceText(const std::string& text, std::string& error);
    const std::string& GetPath() const;
    // Changed since it was opened or saved.
    bool IsDirty() const;
    // Whether the file holds something else now than when it was opened or saved (an agent or a text
    // editor wrote it), and its text as it is there.
    bool IsChangedOnDisk() const;
    bool IsChangedOnDisk(std::string& text) const;
    // Reads the changed file, as one step that Undo takes back. When it does not read, nothing changes.
    bool Reload(std::string& error);
    // Knows about the change on disk and goes on with what is here: the next Save writes over it.
    void KeepOverDisk();

    Scene& GetScene();
    flecs::world& GetWorld();
    Level& GetLevel();

    // --- Entities by path ---

    // Names from the top down joined by / ("tower/flag"); an entity without a name is #N, the N-th
    // such among its siblings, from 0. 0 when there is none.
    flecs::entity FindEntity(const std::string& path) const;
    std::string GetEntityPath(flecs::entity entity) const;

    // --- Selection ---

    // The entity or thing selected last: the one the inspector and the handle show.
    const EditorSelection& GetSelection() const;
    // Every selected entity (the one above among them), in the level's order.
    std::vector<flecs::entity> GetSelectedEntities() const;
    bool IsSelected(flecs::entity entity) const;
    void Select(flecs::entity entity);
    // Several at once; the last one is the one shown.
    void SelectEntities(const std::vector<flecs::entity>& entities);
    // Selects it too, or not any more.
    void ToggleSelection(flecs::entity entity);
    void SelectObject(int index);
    void ClearSelection();
    // The nearest entity or object the ray hits (by the box around its model or shape; entities
    // with neither by a 0.5 m ball around them); an empty selection when none.
    EditorSelection Pick(const EditorRay& ray);

    // --- Changes (each can be undone) ---

    flecs::entity AddEntity(const std::string& name, flecs::entity parent = flecs::entity());
    flecs::entity AddPrefab(const std::string& prefab, const Transform& transform, std::string& error);
    // Deletes the selected entities (with their children) or object.
    void DeleteSelection();
    // A copy of each selected entity (with its children) in its place, or of the object, next to it, and
    // selects the copies.
    void DuplicateSelection();
    // Entities as text, where they are in the world, and entities made from such text at the top of
    // the level (and selected): copy and paste, also between levels and editors.
    std::string CopyText(const std::vector<flecs::entity>& entities) const;
    std::vector<flecs::entity> Paste(const std::string& text, std::string& error);
    bool SetMember(flecs::entity entity, const std::string& member_path, const std::string& value, std::string& error);
    // With the components it needs (Scene::RequireComponent).
    void AddComponent(flecs::entity entity, flecs::entity_t component);
    void RemoveComponent(flecs::entity entity, flecs::entity_t component);
    bool Rename(flecs::entity entity, const std::string& name);
    // Puts `entity` under `parent` (0: at the top), keeping where it is in the world.
    bool Reparent(flecs::entity entity, flecs::entity parent);
    // --- Prefabs (docs/en/scene.md) ---

    // Whether the open file is a prefab's: one entity with what is under it. What is made at the top then
    // goes under that entity; there are no land and no things put by hand.
    bool IsPrefab() const;
    // Where the scene's materials come from; kept when the scene is made again (ExchangeComponents).
    void SetMaterialSource(MaterialSource source);
    // Where prefabs' files are, and the name of one of them ("props/crate"; empty for another file).
    void SetPrefabFolder(const std::string& folder);
    const std::string& GetPrefabFolder() const;
    std::string GetPrefabName(const std::string& path) const;
    // Writes an entity as a prefab's file: one made from a prefab as a variant of it. With `replace` the
    // entity is made from the new one then, as a step to undo. The file itself is not taken back by Undo.
    bool SavePrefab(flecs::entity entity, const std::string& name, bool replace, std::string& error);
    // Puts changes of an entity made from a prefab into the prefab's file (Scene::MakeAppliedPrefab), or
    // takes them back (Scene::RevertToPrefab); "": all of them. The children are other entities afterwards.
    bool ApplyPrefab(flecs::entity entity, const std::string& change, std::string& error);
    bool RevertPrefab(flecs::entity entity, const std::string& change, std::string& error);
    // Makes it an ordinary entity, saved whole.
    void UnpackPrefab(flecs::entity entity);
    // Prefabs' files were changed beside: everything made from them is made anew. When one does not read,
    // the old ones stay.
    bool RefreshPrefabs(std::string& error);

    int AddObject(const LevelObject& object);
    void SetObject(int index, const LevelObject& object);
    // The level's land (poligon/world/level_land.h); each is refused (with nothing changed) when the
    // value is wrong. The land itself is made again by whoever shows it.
    bool SetTerrainSetting(const std::string& name, const std::string& value, std::string& error);
    // Where the land comes from (Level::land_source), and one of its "land.NAME" settings from text
    // (SetLevelLandSetting: "size" "2048 1024", "map" "forest masks/forest.png", "map" "forest" takes it away).
    void SetLandSource(LevelLandSource source);
    bool SetLandSetting(const std::string& name, const std::string& values, std::string& error);
    bool SetWaterSetting(const std::string& name, const std::string& values, std::string& error);
    // The streamed world's name (empty: the level has no land), patch size and background spacing.
    // Where the map's first point is; a player's start at a place goes along.
    void SetWorldOrigin(const glm::dvec3& origin);
    bool SetWorldSettings(const std::string& world, double patch_size, float background_spacing, std::string& error);
    void SetPlayerStart(bool at_lake, const glm::dvec2& position, float turn_degrees);
    std::vector<GroundLayer> GetGroundLayers() const;
    bool SetGroundLayers(const std::vector<GroundLayer>& layers, std::string& error);
    std::vector<PlantRule> GetPlantRules() const;
    bool SetPlantRules(const std::vector<PlantRule>& rules, std::string& error);
    // Strokes painted on the land, in a file of their own beside the level (LEVEL.strokes), saved with it.
    const LandStrokes& GetStrokes() const;
    void AddStroke(const LandStroke& stroke);
    bool RemoveStroke(int index);
    void ClearStrokes();
    bool SetStrokes(const std::string& text, std::string& error);
    // Lakes drawn as shapes ("poligon-water 1", poligon/world/land_import.h) in the file land.water names, saved
    // with the level (a level without one gets LEVEL.water beside it). As the file's text: what it holds, or
    // will hold when the level is saved; empty: no file. Until then the land is cooked with it (Level::held_files,
    // as the strokes). SetWaterText is one step to undo, refused when the text does not read or the land does
    // not come from heights.
    const std::string& GetWaterText() const;
    bool SetWaterText(const std::string& text, std::string& error);
    // Changes that the editor's windows make while a slider or a handle is dragged: BeginChange
    // remembers the document once, the changes in between are made directly (SetTransform,
    // SetObject, SetMember), EndChange makes them one step to undo.
    void BeginChange();
    void BeginChange(const EditorStep& step);
    void EndChange();
    // Takes back what was done since BeginChange, without a step.
    void CancelChange();
    // Says what the change going on is, once it is known better than at BeginChange.
    void LabelChange(const EditorStep& step);
    bool IsChanging() const;
    void SetTransform(flecs::entity entity, const Transform& transform);

    // Undo and Redo (a whole series at once) read the whole level back from its text, so entity handles taken before them
    // belong to deleted entities: find entities again afterwards (Scene::FindEntity, GetSelection).
    bool CanUndo() const;
    bool CanRedo() const;
    bool Undo();
    bool Redo();
    // The steps that can be undone, oldest first, and those that can be done again, the next first.
    std::vector<EditorStep> GetHistory() const;
    std::vector<EditorStep> GetRedoHistory() const;
    // How many of the newest steps one Ctrl+Z takes back: all of their series, or one.
    int CountUndoSeries() const;
    int CountRedoSeries() const;
    // Takes back (or does again) that many steps at once.
    bool UndoSteps(int count);
    bool RedoSteps(int count);

    // Where an entity is in the world (WorldTransform worked out now, without running the
    // scene's systems).
    WorldTransform GetWorldTransform(flecs::entity entity) const;
    // Sets every entity's WorldTransform from the Transforms (Scene::Draw reads them), without
    // running the scene's or the game's systems: the editor shows the level, it does not play it.
    void UpdateWorldTransforms();
    // The land shown, on which things put by hand stand; nullptr: at height 0. It must outlive its
    // use here: call with nullptr before it goes.
    void SetLand(const LevelLand* land);
    // Where a level object stands.
    Transform GetObjectTransform(int index) const;
    // The box around what an entity draws, in its own space; false for one that draws nothing.
    bool GetDrawnBounds(flecs::entity entity, glm::vec3& low, glm::vec3& high) const;
    // The box around an entity (with what is under it) in the world, aligned with its axes; false when
    // nothing of it is drawn (it is then the entity's place).
    bool GetWorldBounds(flecs::entity entity, glm::dvec3& low, glm::dvec3& high) const;
    // The land's height at a place of the map; 0 without a land shown.
    double GetGroundHeight(double x, double z) const;
    // The height of the highest thing under a place: the land (or height 0 without one) and the boxes
    // around entities, those of `without` left out.
    double FindSurface(const glm::dvec3& place, const std::vector<flecs::entity>& without) const;

private:
    void NameStrokes();

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// What the editor program starts with.
struct EditorConfig {
    std::string title = "Poligon editor";
    // The game's project file (poligon/scene/project.h), looked for in the program's folder and the
    // folders above it; a path on the command line replaces it. It fills in what is left empty
    // below, and its asset list is cooked at start and whenever it changes.
    std::string project;
    // Cooked asset folders or archives; the asset list (its names fill the asset browser).
    std::vector<std::string> asset_paths;
    std::string asset_list;
    std::string prefab_folder;
    // The folder of the material files (NAME.material; poligon/assets/material_asset.h).
    std::string material_folder;
    // Where the level's land is cooked (poligon/world/level_land.h). Empty: the cooked land is only
    // read, from the asset paths, and cannot be built again.
    std::string land_folder;
    // Where the editor keeps the windows' layout and the copies it saves by itself. Empty: the folder
    // .poligon_editor of the project, or beside the program without one.
    std::string data_folder;
    // The level opened at start; empty = a new one.
    std::string level;
    // The game started by "Play": the program and the arguments before "--level FILE" (the level
    // saved to a file next to the edited one, ending in ".play.level").
    std::string game_program;
    std::vector<std::string> game_arguments;
    // The game's own components (Scene::RegisterComponent) and level words.
    std::function<void(Scene&)> register_components;
    std::vector<std::string> level_words;
};

// Runs the editor with a window (or, with --headless --ticks N, without one, for tests). Command
// line: a project file, the standard options and --level, --assets, --asset-list, --prefabs, --land, --game,
// --data, --commands FILE (a script of commands run at start) and --serve (without a window: answers
// poligon editor-command until editor.quit). Returns the program's exit code.
int RunEditor(const EditorConfig& config, int argc, char** argv);

} // namespace poligon
