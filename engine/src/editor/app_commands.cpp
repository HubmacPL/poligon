// The commands that need the editor program: files, the view, the land, projects, play, recovery.
#include "editor_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "json_writer.h"
#include "poligon/core/image.h"
#include "poligon/editor/project_template.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;
using R = CommandResult;

CommandParameter Argument(const std::string& name, const std::string& type, const std::string& description, bool required = false,
                          const std::string& initial = "") {
    CommandParameter parameter;
    parameter.name = name;
    parameter.type = type;
    parameter.description = description;
    parameter.required = required;
    parameter.initial = initial;
    return parameter;
}

const CommandParameter kDiscard = Argument("discard", "bool", "1: changes that are not saved may be lost", false, "0");

// An error of a level, prefab or list file ("FILE: line N: ...") in its parts.
void FailWithFile(R& result, const std::string& file, const std::string& error) {
    result.Fail(error);
    result.error.file = file;
    if (error.compare(0, file.size() + 2, file + ": ") == 0) {
        result.error.reason = error.substr(file.size() + 2);
    }
    const size_t at = error.find("line ");
    result.error.line = at == std::string::npos ? 0 : std::atoi(error.c_str() + at + 5);
}

std::string FormatVector(const glm::dvec3& value) {
    char buffer[100];
    std::snprintf(buffer, sizeof(buffer), "%.4f %.4f %.4f", value.x, value.y, value.z);
    return buffer;
}

} // namespace

void EditorApp::AddCommands() {
    AddFileCommands();
    AddViewCommands();
    AddProgramCommands();
    AddBuildCommands();
    AddReleaseCommands();
    AddInputCommands();
    AddSceneCommands();
    AddMaterialCommands();
    AddPlayCommands();
    AddBrushCommands();
    AddWaterCommands();
    AddLookCommands();
    AddAssetCommands();
    AddGameToolCommands();
    AddUiCommands();
}

void EditorApp::AddFileCommands() {
    // Whether the level may be left: nothing unsaved, or told that it may be lost.
    const auto may_leave = [this](const CommandCall& call, R& result) {
        if (document_.IsDirty() && !call.GetBool("discard")) {
            result.Fail("the level has changes that are not saved", {"level.save first", "discard=1"});
            return false;
        }
        return true;
    };
    commands_.Add({"level.new", "New level", "An empty level.", CommandKind::File, {kDiscard}, "", [this, may_leave](CommandCall& call, R& result) {
                       if (may_leave(call, result)) {
                           RemoveAutosave();
                           document_.New();
                           LevelChanged();
                           result.message = "a new level";
                       }
                   }});
    commands_.Add({"level.open", "Open level", "Opens a level.", CommandKind::File,
                   {Argument("path", "path", "the file; in a project from its levels folder; .level is added", true), kDiscard}, "",
                   [this, may_leave](CommandCall& call, R& result) {
                       if (!may_leave(call, result)) {
                           return;
                       }
                       const std::string path = LevelPath(call.Get("path"));
                       std::ifstream file(path);
                       if (!file) {
                           ReadAssetNames();
                           std::vector<std::string> there;
                           for (const std::string& level : levels_) {
                               there.push_back(level);
                           }
                           result.Fail("there is no " + path, there);
                           result.error.argument = "path";
                           return;
                       }
                       file.close();
                       const std::string old_text = document_.GetText();
                       const std::string old_path = document_.GetPath();
                       std::string error;
                       if (!document_.Open(path, error)) {
                           FailWithFile(result, path, error);
                           // The level that was open is read again: nothing is lost.
                           if (!old_path.empty()) {
                               document_.Open(old_path, error);
                           } else {
                               document_.New();
                           }
                           if (document_.GetText() != old_text) {
                               document_.ReplaceText(old_text, error);
                           }
                           LevelChanged();
                           return;
                       }
                       LevelChanged();
                       result.message = "opened " + path;
                   }});
    commands_.Add({"prefab.open", "Open prefab", "Opens a prefab instead of the level, to change it as one changes a level; prefab.close goes back.", CommandKind::File,
                   {Argument("prefab", "text", "the prefab's name", true), kDiscard}, "", [this, may_leave](CommandCall& call, R& result) {
                       if (!may_leave(call, result)) {
                           return;
                       }
                       const std::string path = (fs::path(config_.prefab_folder) / (call.Get("prefab") + ".prefab")).string();
                       std::error_code ec;
                       if (config_.prefab_folder.empty() || !fs::exists(path, ec)) {
                           ReadAssetNames();
                           result.Fail("no prefab named \"" + call.Get("prefab") + "\"", prefabs_);
                           result.error.argument = "prefab";
                           return;
                       }
                       const bool from_level = !document_.IsPrefab();
                       const std::string level = document_.GetPath();
                       const std::string before = document_.GetText();
                       std::string error;
                       if (!document_.Open(path, error)) {
                           FailWithFile(result, path, error);
                           std::string ignored;
                           if (level.empty() || !document_.Open(level, ignored)) {
                               document_.OpenText(before, ignored);
                           }
                           return;
                       }
                       if (from_level) {
                           level_below_ = level;
                           camera_below_ = camera_;
                       }
                       document_.SelectEntities(document_.GetScene().GetRoots());
                       LevelChanged();
                       // All of it in view.
                       if (!document_.GetScene().GetRoots().empty()) {
                           commands_.Run("view.focus", "editor");
                       }
                       result.message = "opened " + path;
                   }});
    commands_.Add({"prefab.close", "Back to the level", "Goes back from a prefab to the level that was open before.", CommandKind::File, {kDiscard}, "",
                   [this, may_leave](CommandCall& call, R& result) {
                       if (!document_.IsPrefab()) {
                           result.Fail("no prefab is open");
                           return;
                       }
                       if (!may_leave(call, result)) {
                           return;
                       }
                       RemoveAutosave();
                       std::string error;
                       if (level_below_.empty()) {
                           document_.New();
                       } else if (!document_.Open(level_below_, error)) {
                           FailWithFile(result, level_below_, error);
                           return;
                       }
                       LevelChanged();
                       camera_ = camera_below_;
                       result.message = level_below_.empty() ? "a new level" : "opened " + level_below_;
                   }});
    commands_.Add({"level.save", "Save", "Saves the level to its file.", CommandKind::File,
                   {Argument("overwrite", "bool", "1: also when another program changed the file meanwhile", false, "0")}, "Ctrl+S",
                   [this](CommandCall& call, R& result) {
                       std::string error;
                       if (!document_.Save(error, call.GetBool("overwrite"))) {
                           result.Fail(error, document_.GetPath().empty() ? std::vector<std::string>{"level.save_as"} : std::vector<std::string>{"overwrite=1", "level.reload"});
                           result.error.file = document_.GetPath();
                           return;
                       }
                       RemoveAutosave();
                       result.message = "saved " + document_.GetPath();
                   }});
    commands_.Add({"level.save_as", "Save as", "Saves the level to another file, which is its file from then on.", CommandKind::File,
                   {Argument("path", "path", "the file; in a project from its levels folder; .level is added", true)}, "", [this](CommandCall& call, R& result) {
                       // A prefab that is open is saved as another prefab, named as in prefab.save.
                       const std::string path = document_.IsPrefab() ? (fs::path(config_.prefab_folder) / (call.Get("path") + ".prefab")).string() : LevelPath(call.Get("path"));
                       std::error_code ec;
                       fs::create_directories(fs::path(path).parent_path(), ec);
                       RemoveAutosave();
                       std::string error;
                       if (!document_.SaveAs(path, error)) {
                           result.Fail(error);
                           result.error.file = path;
                           return;
                       }
                       ReadAssetNames();
                       result.message = "saved " + path;
                   }});
    commands_.Add({"level.reload", "Read again", "Reads the level's file again when another program changed it, as one step.", CommandKind::File, {}, "",
                   [this](CommandCall&, R& result) {
                       std::string error;
                       if (document_.IsChanging() || !document_.Reload(error)) {
                           FailWithFile(result, document_.GetPath(), error.empty() ? "a person is changing something just now" : error);
                           refused_text_ = seen_text_;
                           return;
                       }
                       LoadLookOfLevel();
                       land_.LevelReloaded();
                       result.message = "read again: the level was changed on disk (Ctrl+Z takes it back)";
                   }});
    commands_.Add({"level.keep", "Keep mine", "Goes on with what is here although the file was changed: the next save writes over it.", CommandKind::File, {}, "",
                   [this](CommandCall&, R& result) {
                       document_.KeepOverDisk();
                       result.message = "kept: saving writes over the changed file";
                   }});
    commands_.Add({"level.autosave", "Copy now", "Writes the copy that would be recovered after a crash now (it is written every 30 seconds by itself).", CommandKind::File, {}, "",
                   [this](CommandCall&, R& result) {
                       std::string error;
                       if (!Autosave(error)) {
                           result.Fail(error);
                           return;
                       }
                       result.message = "copied to " + AutosaveFile();
                       result.data = JsonWriter().BeginObject().Key("path").Text(AutosaveFile()).EndObject().GetText();
                   }});
    commands_.Add({"recovery.restore", "Take the copy", "Puts the copy an editor left that did not end cleanly in place of the level, as one step.", CommandKind::Change, {}, "",
                   [this](CommandCall& call, R& result) {
                       if (recovered_file_.empty()) {
                           result.Fail("there is no copy of this level");
                           return;
                       }
                       std::ifstream file(recovered_file_, std::ios::binary);
                       std::ostringstream stream;
                       stream << file.rdbuf();
                       file.close();
                       std::string error;
                       if (!document_.ReplaceText(stream.str(), error)) {
                           FailWithFile(result, recovered_file_, error);
                           return;
                       }
                       std::ifstream strokes(recovered_file_ + ".strokes", std::ios::binary);
                       if (strokes) {
                           std::ostringstream strokes_text;
                           strokes_text << strokes.rdbuf();
                           strokes.close();
                           if (!document_.SetStrokes(strokes_text.str(), error)) {
                               FailWithFile(result, recovered_file_ + ".strokes", error);
                               return;
                           }
                       }
                       std::ifstream water(recovered_file_ + ".water", std::ios::binary);
                       if (water) {
                           std::ostringstream water_text;
                           water_text << water.rdbuf();
                           water.close();
                           if (!document_.SetWaterText(water_text.str(), error)) {
                               FailWithFile(result, recovered_file_ + ".water", error);
                               return;
                           }
                       }
                       // Recorded as what it does: the copy will be gone.
                       call.name = "level.set_text";
                       call.arguments = {{"text", stream.str()}};
                       std::error_code ec;
                       fs::remove(recovered_file_, ec);
                       fs::remove(recovered_file_ + ".path", ec);
                       fs::remove(recovered_file_ + ".strokes", ec);
                       fs::remove(recovered_file_ + ".water", ec);
                       recovered_file_.clear();
                       land_.LevelReloaded();
                       result.message = "the copy is taken (Ctrl+Z goes back to the file)";
                   }});
    commands_.Add({"recovery.discard", "Throw the copy away", "Deletes the copy an editor left that did not end cleanly.", CommandKind::File, {}, "", [this](CommandCall&, R& result) {
                       if (recovered_file_.empty()) {
                           result.Fail("there is no copy of this level");
                           return;
                       }
                       std::error_code ec;
                       fs::remove(recovered_file_, ec);
                       fs::remove(recovered_file_ + ".path", ec);
                       fs::remove(recovered_file_ + ".strokes", ec);
                       fs::remove(recovered_file_ + ".water", ec);
                       recovered_file_.clear();
                   }});
    commands_.Add({"commands.run_script", "Run commands", "Runs the commands of a file until one fails.", CommandKind::File, {Argument("path", "path", "the script's file", true)}, "",
                   [this](CommandCall& call, R& result) {
                       std::ifstream file(call.Get("path"), std::ios::binary);
                       if (!file) {
                           result.Fail("cannot open " + call.Get("path"));
                           result.error.argument = "path";
                           return;
                       }
                       std::ostringstream stream;
                       stream << file.rdbuf();
                       script_waits_ = stream.str();
                       script_path_ = call.Get("path");
                       script_author_ = call.author == "person" ? "script" : call.author;
                   }});
    commands_.Add({"project.new", "New project", "Makes a new game project and opens it in another editor.", CommandKind::File,
                   {Argument("path", "path", "the new game's folder, named as the game", true), kDiscard,
                    Argument("open", "bool", "0: only makes it", false, "1")},
                   "", [this, may_leave](CommandCall& call, R& result) {
                       const bool open = call.GetBool("open", true);
                       if (open && !may_leave(call, result)) {
                           return;
                       }
                       std::string file;
                       std::string error;
                       std::error_code ec;
                       const std::string folder = fs::absolute(call.Get("path"), ec).lexically_normal().string();
                       if (!CreateProject(folder, ProjectNameOfFolder(folder), FindPoligonPackage(program_), file, error) || (open && !OpenProject(file, error))) {
                           result.Fail(error);
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "made " + file;
                       result.data = JsonWriter().BeginObject().Key("path").Text(file).EndObject().GetText();
                   }});
    commands_.Add({"project.open", "Open project", "Opens a project in another editor and ends this one.", CommandKind::File,
                   {Argument("path", "path", "the project's file, NAME.poligon", true), kDiscard}, "", [this, may_leave](CommandCall& call, R& result) {
                       std::string error;
                       if (may_leave(call, result) && !OpenProject(call.Get("path"), error)) {
                           result.Fail(error);
                           result.error.argument = "path";
                       }
                   }});
    commands_.Add({"project.cook", "Cook assets", "Cooks what changed in the project's asset list (also done by itself).", CommandKind::File, {}, "", [this](CommandCall&, R& result) {
                       if (project_.path.empty()) {
                           result.Fail("no project is open");
                           return;
                       }
                       std::string text;
                       if (Cook(text)) {
                           result.message = text;
                       } else {
                           FailWithFile(result, project_.GetPath(project_.asset_list), text);
                       }
                   }});
    commands_.Add({"files.refresh", "Read folders again", "Reads the project's folders and asset list again.", CommandKind::View, {}, "", [this](CommandCall&, R&) {
                       ReadAssetNames();
                       thumbnails_.Clear();
                   }});
    commands_.Add({"files.delete", "Delete file", "Moves a file of the project to the recycle bin. One that levels, prefabs or the code use stays, unless it is forced; a prefab in use stays always.", CommandKind::File,
                   {Argument("path", "path", "the file", true), Argument("force", "bool", "1: also one that is used", false, "0")}, "", [this](CommandCall& call, R& result) {
                       const std::string path = fs::path(call.Get("path")).is_absolute() || project_.folder.empty() ? call.Get("path") : (fs::path(project_.folder) / call.Get("path")).string();
                       std::string error;
                       if (!CanDelete(path, error)) {
                           result.Fail(error);
                           result.error.argument = "path";
                           return;
                       }
                       const std::vector<std::string> users = FindUsers(path);
                       const bool is_prefab = fs::path(path).extension() == ".prefab";
                       if (!users.empty() && (is_prefab || !call.GetBool("force", false))) {
                           result.Fail("it is used by " + users[0] + (users.size() > 1 ? " and " + std::to_string(users.size() - 1) + " more" : "") +
                                           (is_prefab ? ": delete those entities or unpack them first" : ""),
                                       users);
                           result.error.argument = "path";
                           return;
                       }
                       if (!MoveToRecycleBin(path)) {
                           result.Fail("cannot delete " + path);
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "in the recycle bin: " + path;
                       ReadAssetNames();
                       thumbnails_.Clear();
                       seen_prefabs_ = new_prefabs_ = LookAtFiles(config_.prefab_folder, ".prefab");
                       document_.RefreshPrefabs(error);
                   }});
    CommandParameter folder = Argument("folder", "text", "what to show", true);
    folder.choices = {"Levels", "Prefabs", "Materials", "Models", "Sounds", "Project"};
    commands_.Add({"files.show", "Show files", "Shows a part of the project in the Files window.", CommandKind::View,
                   {folder, Argument("path", "text", "a folder of the project, with folder=Project", false, "the project's own")}, "", [this](CommandCall& call, R&) {
                       browse_asked_ = call.Get("folder");
                       browse_folder_ = call.Get("path");
                       closed_windows_.erase("Files");
                       focus_window_ = "Files";
                   }});
    commands_.Add({"files.list", "List files", "The project's levels, prefabs, models and sounds, by the names commands take.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       JsonWriter json;
                       json.BeginObject();
                       for (const auto& [key, names] : {std::make_pair("levels", &levels_), std::make_pair("prefabs", &prefabs_), std::make_pair("materials", &materials_), std::make_pair("models", &models_),
                                                        std::make_pair("sounds", &sounds_)}) {
                           json.Key(key).Texts(*names);
                           result.message += (result.message.empty() ? "" : "\n") + std::string(key) + ":";
                           for (const std::string& name : *names) {
                               result.message += " " + name;
                           }
                       }
                       result.data = json.EndObject().GetText();
                   }});
    commands_.Add({"land.add", "Add land", "Gives the level a land of 1 x 1 km with grass and flowers, its middle at 0 0, and builds it; the entities stay where they are. "
                   "Flat, to be shaped by brushes or by land.import_heights; or generated hills with a hollow (kind=generator).",
                   CommandKind::Change, {Argument("kind", "text", "flat or generator", false, "flat")}, "",
                   [this](CommandCall& call, R& result) {
                       const std::string kind = call.Get("kind", "flat");
                       if (kind != "flat" && kind != "generator") {
                           result.Fail("a new land is \"flat\" or \"generator\"", {"flat", "generator"});
                           result.error.argument = "kind";
                           return;
                       }
                       land_.AddLand(result, kind == "generator");
                       // One undo with the step that puts the entities on it when it is built.
                       call.series = "land.add " + std::to_string(++land_number_);
                   }});
    commands_.Add({"land.settle", "Put the land under the entities", "Lowers or raises the land so that no entity is in the ground; the entities stay.", CommandKind::Change, {}, "",
                   [this](CommandCall&, R& result) {
                       if (land_.GetLand() == nullptr) {
                           result.Fail("no land is shown");
                           return;
                       }
                       land_.SettleEntities();
                   }});
    commands_.Add({"land.move", "Move the land", "Puts the land elsewhere in the world: nothing is built again. Strokes, plants, water and the player's start go along; entities and things put by hand stay.", CommandKind::Change,
                   {Argument("position", "position", "where its corner with the smallest x and z goes, x y z", false, "where it is"), Argument("center", "bool", "1: its middle to x 0, z 0", false, "0")}, "",
                   [this](CommandCall& call, R& result) {
                       const Level& level = document_.GetLevel();
                       if (level.world.empty()) {
                           result.Fail("the level has no land (land.add)");
                           return;
                       }
                       glm::dvec3 origin = level.world_origin;
                       if (call.Has("position")) {
                           std::istringstream stream(call.Get("position"));
                           std::string rest;
                           if (!(stream >> origin.x >> origin.y >> origin.z) || (stream >> rest) || !std::isfinite(origin.x + origin.y + origin.z)) {
                               result.Fail("a position is x y z in meters");
                               result.error.argument = "position";
                               return;
                           }
                       }
                       if (call.GetBool("center", false)) {
                           // The cooked land knows its size, whatever its source.
                           const LevelLand* shown = land_.GetLand();
                           const double size_x = shown != nullptr ? static_cast<double>(shown->GetInfo().size_x)
                                                 : level.land_source == LevelLandSource::Heights ? static_cast<double>(level.land.size_x)
                                                                                                  : static_cast<double>(level.terrain.size);
                           const double size_z = shown != nullptr ? static_cast<double>(shown->GetInfo().size_z)
                                                 : level.land_source == LevelLandSource::Heights ? static_cast<double>(level.land.size_z)
                                                                                                  : static_cast<double>(level.terrain.size);
                           origin.x = -0.5 * size_x;
                           origin.z = -0.5 * size_z;
                       }
                       document_.SetWorldOrigin(origin);
                       land_.ShowOrigin();
                       if (!level.nav_mesh.empty()) {
                           result.message = "the navigation mesh is as it was (nav.build makes it again)";
                       }
                   }});
    commands_.Add({"land.select", "Select the land", "Shows the land's window, its border and a handle that moves it.", CommandKind::View, {}, "", [this](CommandCall&, R& result) {
                       if (document_.GetLevel().world.empty()) {
                           result.Fail("the level has no land (land.add)");
                           return;
                       }
                       document_.ClearSelection();
                       land_selected_ = true;
                       closed_windows_.erase("Land");
                       focus_window_ = "Land";
                   }});
    commands_.Add({"land.build", "Build", "Builds the land with the settings as they are.", CommandKind::File, {}, "", [this](CommandCall&, R& result) { land_.StartBuild(result); }});
    commands_.Add({"land.status", "Land's state", "none, shown, not built, changed (since it was built), generating or cooking.", CommandKind::Query, {}, "",
                   [this](CommandCall&, R& result) {
                       result.message = land_.GetStatus();
                       JsonWriter json;
                       json.BeginObject().Key("status").Text(land_.GetStatus());
                       if (LevelLand* land = land_.GetLand()) {
                           const glm::dvec3 origin = land->GetInfo().world_origin;
                           json.Key("origin").BeginArray().Number(origin.x).Number(origin.y).Number(origin.z).EndArray();
                           json.Key("patches").Integer(land->GetPatchCount()).Key("plants").Integer(land->GetPlantCount()).Key("water_surfaces").Integer(land->GetWaterSurfaceCount());
                       }
                       result.data = json.EndObject().GetText();
                   }});
}

void EditorApp::AddViewCommands() {
    commands_.Add({"view.move", "Move handle", "The handle moves what is selected.", CommandKind::View, {}, "W", [this](CommandCall&, R&) { operation_ = ImGuizmo::TRANSLATE; }});
    commands_.Add({"view.turn", "Turn handle", "The handle turns what is selected.", CommandKind::View, {}, "E", [this](CommandCall&, R&) { operation_ = ImGuizmo::ROTATE; }});
    commands_.Add({"view.scale", "Scale handle", "The handle scales what is selected.", CommandKind::View, {}, "R", [this](CommandCall&, R&) { operation_ = ImGuizmo::SCALE; }});
    CommandParameter space = Argument("space", "text", "in whose axes", true);
    space.choices = {"world", "entity"};
    commands_.Add({"view.handle_space", "Handle's axes", "Whether the handle works in the world's axes or the entity's own.", CommandKind::View, {space}, "",
                   [this](CommandCall& call, R&) { mode_ = call.Get("space") == "world" ? ImGuizmo::WORLD : ImGuizmo::LOCAL; }});
    commands_.Add({"view.go_to_start", "Go to the start", "The view at the player's start on the land.", CommandKind::View, {}, "", [this](CommandCall&, R& result) {
                       if (land_.GetLand() == nullptr) {
                           result.Fail("no land is shown");
                           return;
                       }
                       GoToStart();
                   }});
    commands_.Add({"view.focus", "Look at", "The view turned to an entity and near it.", CommandKind::View, {Argument("entity", "entity", "its path", false, "the selected one")}, "F",
                   [this](CommandCall& call, R& result) {
                       const flecs::entity entity = call.Has("entity") ? document_.FindEntity(call.Get("entity")) : document_.GetSelection().entity;
                       if (!entity || !entity.is_alive()) {
                           result.Fail(call.Has("entity") ? "no entity \"" + call.Get("entity") + "\"" : "no entity is selected");
                           return;
                       }
                       const WorldTransform place = document_.GetWorldTransform(entity);
                       const double distance = std::max(3.0, 3.0 * static_cast<double>(std::max({place.scale.x, place.scale.y, place.scale.z})));
                       camera_.position = place.position - glm::dvec3(camera_.GetForward()) * std::min(distance, 200.0);
                   }});
    commands_.Add({"view.get", "View", "Where the view is and where it looks.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       JsonWriter json;
                       json.BeginObject().Key("position").BeginArray().Number(camera_.position.x).Number(camera_.position.y).Number(camera_.position.z).EndArray();
                       json.Key("turn").Number(static_cast<double>(camera_.yaw_degrees)).Key("tilt").Number(static_cast<double>(camera_.pitch_degrees)).EndObject();
                       result.data = json.GetText();
                       char text[160];
                       std::snprintf(text, sizeof(text), "%s turn %.2f tilt %.2f", FormatVector(camera_.position).c_str(), static_cast<double>(camera_.yaw_degrees),
                                     static_cast<double>(camera_.pitch_degrees));
                       result.message = text;
                   }});
    commands_.Add({"view.window_point", "Place in the window", "Where a place of the world is shown in the scene, in the window's pixels (those window.input and "
                   "window.picture take).", CommandKind::Query, {Argument("position", "text", "x y z in meters, in the world", true)}, "", [this](CommandCall& call, R& result) {
                       std::istringstream stream(call.Get("position"));
                       glm::dvec3 at(0.0);
                       if (!(stream >> at.x >> at.y >> at.z)) {
                           result.Fail("\"" + call.Get("position") + "\" is not x y z");
                           result.error.argument = "position";
                           return;
                       }
                       const Camera camera = GetViewCamera();
                       const glm::mat4 view = glm::lookAt(glm::vec3(0.0f), glm::vec3(glm::normalize(camera.target - camera.position)), camera.up);
                       const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), scene_size_.x / std::max(scene_size_.y, 1.0f), 0.1f, 20000.0f);
                       const glm::vec4 clip = projection * view * glm::vec4(glm::vec3(at - camera.position), 1.0f);
                       const bool in_front = clip.w > 0.1f;
                       const double x = scene_corner_.x + (clip.x / clip.w * 0.5 + 0.5) * scene_size_.x;
                       const double y = scene_corner_.y + (0.5 - clip.y / clip.w * 0.5) * scene_size_.y;
                       const bool shown = in_front && x >= scene_corner_.x && y >= scene_corner_.y && x < scene_corner_.x + scene_size_.x && y < scene_corner_.y + scene_size_.y;
                       result.data = JsonWriter().BeginObject().Key("x").Number(std::round(x)).Key("y").Number(std::round(y)).Key("shown").Bool(shown).EndObject().GetText();
                       char text[80];
                       std::snprintf(text, sizeof(text), "%.0f %.0f%s", x, y, shown ? "" : " (not in the scene window)");
                       result.message = text;
                   }});
    const std::vector<CommandParameter> place = {
        Argument("position", "text", "x y z in meters; a y beginning with + is above the ground there"),
        Argument("turn", "number", "degrees: 0 looks along -Z, 90 along -X"), Argument("tilt", "number", "degrees, positive looks up")};
    // The view with what the call says of it.
    const auto set_view = [this](const CommandCall& call, FreeCamera& camera, R& result) {
        char turn[40];
        char tilt[40];
        std::snprintf(turn, sizeof(turn), "%.9g", static_cast<double>(camera.yaw_degrees));
        std::snprintf(tilt, sizeof(tilt), "%.9g", static_cast<double>(camera.pitch_degrees));
        char position[100];
        std::snprintf(position, sizeof(position), "%.17g %.17g %.17g", camera.position.x, camera.position.y, camera.position.z);
        const FreeCamera kept = camera_;
        if (!SetCamera(call.Get("position", position) + " " + call.Get("turn", turn) + " " + call.Get("tilt", tilt))) {
            result.Fail("\"" + call.Get("position") + "\" is not a place", {"X Y Z", "X +ABOVE Z"});
            result.error.argument = "position";
        }
        camera = camera_;
        camera_ = kept;
    };
    commands_.Add({"view.set", "Set view", "Puts the view somewhere; what is left out stays.", CommandKind::View, place, "", [this, set_view](CommandCall& call, R& result) {
                       FreeCamera camera = camera_;
                       set_view(call, camera, result);
                       if (result.ok) {
                           camera_ = camera;
                       }
                   }});
    std::vector<CommandParameter> picture = place;
    picture.insert(picture.begin(), Argument("path", "path", "the PNG file", true));
    CommandParameter width = Argument("width", "integer", "pixels", false, "1280");
    width.minimum = 16;
    width.maximum = 4096;
    CommandParameter height = width;
    height.name = "height";
    height.initial = "720";
    CommandParameter frames = Argument("frames", "integer", "frames drawn before the picture is taken, for exposure and smoothing to settle", false, "8");
    frames.minimum = 1;
    frames.maximum = 240;
    picture.insert(picture.end(), {width, height, frames});
    picture.push_back(Argument("camera", "entity", "seen from an entity with a CameraComponent"));
    picture.push_back(Argument("labels", "bool", "1: names over the entities; the answer then has their boxes in pixels", false, "0"));
    for (const char* what : {"colliders", "lights", "cameras"}) {
        picture.push_back(Argument(what, "bool", std::string("1: ") + what + " drawn as lines", false, "0"));
    }
    picture.push_back(Argument("outline", "bool", "1: what is selected has a line around it", false, "0"));
    picture.push_back(Argument("selected_only", "bool", "1: labels and lines of the selected entities only", false, "0"));
    picture.push_back(Argument("paths", "bool", "1: paths and triggers", false, "0"));
    picture.push_back(Argument("navmesh", "bool", "1: where characters can walk", false, "0"));
    commands_.Add({"view.picture", "Save a picture", "Draws the scene as seen from the view, or from elsewhere, into a PNG file.", CommandKind::File, picture, "",
                   [this, set_view](CommandCall& call, R& result) {
                       FreeCamera view = camera_;
                       set_view(call, view, result);
                       if (!result.ok) {
                           return;
                       }
                       Camera camera = view.ToCamera(Camera{});
                       camera.far_plane = GetViewCamera().far_plane;
                       if (call.Has("camera")) {
                           const flecs::entity entity = document_.FindEntity(call.Get("camera"));
                           if (!entity || !entity.has<CameraComponent>()) {
                               std::vector<std::string> cameras;
                               for (const flecs::entity other : document_.GetScene().ListEntities(true)) {
                                   if (other.has<CameraComponent>()) {
                                       cameras.push_back(document_.GetEntityPath(other));
                                   }
                               }
                               result.Fail("no entity with a CameraComponent \"" + call.Get("camera") + "\"", cameras);
                               result.error.argument = "camera";
                               return;
                           }
                           const CameraComponent& lens = entity.get<CameraComponent>();
                           const WorldTransform at = document_.GetWorldTransform(entity);
                           camera.position = at.position;
                           camera.target = at.position + glm::dvec3(at.GetForward());
                           camera.up = at.GetUp();
                           camera.vertical_fov_degrees = lens.vertical_fov_degrees;
                           camera.near_plane = lens.near_plane;
                           camera.far_plane = lens.far_plane;
                       }
                       MarkSettings marks;
                       marks.labels = call.GetBool("labels");
                       marks.colliders = call.GetBool("colliders");
                       marks.lights = call.GetBool("lights");
                       marks.cameras = call.GetBool("cameras");
                       marks.selected_only = call.GetBool("selected_only");
                       marks.paths = call.GetBool("paths");
                       marks.navmesh = call.GetBool("navmesh");
                       Marks drawn;
                       const std::string path = fs::path(call.Get("path")).has_extension() ? call.Get("path") : call.Get("path") + ".png";
                       std::string error;
                       if (!TakePicture(camera, static_cast<int>(call.GetNumber("width", 1280)), static_cast<int>(call.GetNumber("height", 720)),
                                        static_cast<int>(call.GetNumber("frames", 8)), marks, call.GetBool("outline"), path, drawn, error)) {
                           result.Fail(error);
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "saved " + path;
                       JsonWriter json;
                       json.BeginObject().Key("path").Text(path);
                       if (marks.labels) {
                           json.Key("labels").BeginArray();
                           for (const MarkText& text : drawn.texts) {
                               json.BeginObject().Key("entity").Text(text.entity).Key("distance").Number(static_cast<double>(text.distance));
                               json.Key("box").BeginArray().Integer(std::lround(text.low.x)).Integer(std::lround(text.low.y)).Integer(std::lround(text.high.x)).Integer(std::lround(text.high.y)).EndArray().EndObject();
                           }
                           json.EndArray();
                       }
                       result.data = json.EndObject().GetText();
                   }});
    CommandParameter across = Argument("x", "number", "across the picture, 0 left to 1 right", true);
    across.maximum = 1.0;
    CommandParameter down = Argument("y", "number", "down the picture, 0 top to 1 bottom", true);
    down.maximum = 1.0;
    std::vector<CommandParameter> pick = {across, down, Argument("aspect", "number", "the picture's width divided by its height", false, "16 / 9")};
    pick.insert(pick.end(), place.begin(), place.end());
    commands_.Add({"view.pick", "What is there", "What is under a point of the picture, and where the ground is.", CommandKind::Query, pick, "",
                   [this, set_view](CommandCall& call, R& result) {
                       FreeCamera view = camera_;
                       set_view(call, view, result);
                       if (!result.ok) {
                           return;
                       }
                       const EditorRay ray = GetRay(view.ToCamera(Camera{}), static_cast<float>(call.GetNumber("x")), static_cast<float>(call.GetNumber("y")),
                                                    static_cast<float>(call.GetNumber("aspect", 16.0 / 9.0)));
                       const EditorSelection picked = document_.Pick(ray);
                       JsonWriter json;
                       json.BeginObject();
                       if (picked.entity) {
                           json.Key("entity").Text(document_.GetEntityPath(picked.entity));
                           result.message = document_.GetEntityPath(picked.entity);
                       } else if (picked.object >= 0) {
                           json.Key("object").Integer(picked.object);
                           result.message = "thing " + std::to_string(picked.object);
                       } else {
                           result.message = "nothing";
                       }
                       const glm::dvec3 ground = FindPlace(ray);
                       json.Key("ground").BeginArray().Number(ground.x).Number(ground.y).Number(ground.z).EndArray().EndObject();
                       result.message += ", ground at " + FormatVector(ground);
                       result.data = json.GetText();
                   }});
}

std::vector<LevelProblem> EditorApp::CheckOpenLevel() {
    ReadAssetNames();
    const auto set = [](const std::vector<std::string>& names) { return std::set<std::string>(names.begin(), names.end()); };
    const std::set<std::string> models = set(models_);
    const std::set<std::string> sounds = set(sounds_);
    const std::set<std::string> prefabs = set(prefabs_);
    const std::set<std::string> ground = set(ground_textures_);
    const std::set<std::string> materials = set(materials_);
    LevelCheckContext context;
    if (!config_.asset_list.empty()) {
        context.models = &models;
        context.sounds = &sounds;
        context.ground_textures = &ground;
    }
    if (!config_.prefab_folder.empty()) {
        context.prefabs = &prefabs;
    }
    if (!config_.material_folder.empty()) {
        context.materials = &materials;
    }
    document_.GetScene().LoadMaterials();
    context.land = land_.GetLand();
    return CheckLevel(document_, context);
}

void EditorApp::AddSceneCommands() {
    commands_.Add({"level.check", "Check level", "Looks for missing assets, entities under the ground, bodies inside one another, wrong values and what keeps the scene from playing.",
                   CommandKind::Query, {}, "", [this](CommandCall& call, R& result) {
                       level_problems_ = CheckOpenLevel();
                       level_checked_ = true;
                       int errors = 0;
                       JsonWriter json;
                       json.BeginArray();
                       for (const LevelProblem& problem : level_problems_) {
                           errors += problem.is_error ? 1 : 0;
                           json.BeginObject().Key("error").Bool(problem.is_error).Key("kind").Text(problem.kind).Key("where").Text(problem.where).Key("text").Text(problem.text).EndObject();
                       }
                       result.data = json.EndArray().GetText();
                       result.message = std::to_string(errors) + (errors == 1 ? " error, " : " errors, ") + std::to_string(level_problems_.size() - static_cast<size_t>(errors)) + " warnings";
                       for (const LevelProblem& problem : level_problems_) {
                           result.message += std::string("\n") + (problem.is_error ? "error " : "warning ") + problem.where + ": " + problem.text;
                       }
                       if (call.author == "person") {
                           closed_windows_.erase("Problems");
                           focus_window_ = "Problems";
                       }
                   }});
    commands_.Add({"view.show", "Show in the scene", "What is drawn over the scene: colliders, lights, cameras, names. What is left out stays.", CommandKind::View,
                   {Argument("colliders", "bool", "shapes of bodies and characters"), Argument("lights", "bool", "how far lights reach"), Argument("cameras", "bool", "what cameras see"),
                    Argument("labels", "bool", "names"), Argument("paths", "bool", "paths and triggers"), Argument("navmesh", "bool", "where characters can walk"),
                    Argument("selected_only", "bool", "of the selected entities only")},
                   "", [this](CommandCall& call, R&) {
                       marks_.paths = call.GetBool("paths", marks_.paths);
                       marks_.navmesh = call.GetBool("navmesh", marks_.navmesh);
                       marks_.colliders = call.GetBool("colliders", marks_.colliders);
                       marks_.lights = call.GetBool("lights", marks_.lights);
                       marks_.cameras = call.GetBool("cameras", marks_.cameras);
                       marks_.labels = call.GetBool("labels", marks_.labels);
                       marks_.selected_only = call.GetBool("selected_only", marks_.selected_only);
                   }});
    CommandParameter grid = Argument("grid", "number", "meters a move goes in");
    grid.minimum = 0.001;
    grid.maximum = 1000.0;
    CommandParameter degrees = Argument("degrees", "number", "degrees a turn goes in");
    degrees.minimum = 0.1;
    degrees.maximum = 180.0;
    commands_.Add({"view.snap", "Snapping", "Whether the handle moves in steps (also while Ctrl is held), and whether what it moves stays on the ground.", CommandKind::View,
                   {Argument("on", "bool", "in steps"), Argument("ground", "bool", "on the ground"), grid, degrees}, "", [this](CommandCall& call, R&) {
                       snap_ = call.GetBool("on", snap_);
                       snap_to_ground_ = call.GetBool("ground", snap_to_ground_);
                       grid_step_ = static_cast<float>(call.GetNumber("grid", static_cast<double>(grid_step_)));
                       turn_step_ = static_cast<float>(call.GetNumber("degrees", static_cast<double>(turn_step_)));
                   }});
    // The clipboard is the window system's; without a window entity.copy_text and entity.paste_text do it.
    const auto copy = [this](R& result) {
        const std::vector<flecs::entity> selected = document_.GetSelectedEntities();
        if (selected.empty()) {
            result.Fail("no entity is selected");
            return;
        }
        clipboard_ = document_.CopyText(selected);
        if (!headless_) {
            ImGui::SetClipboardText(clipboard_.c_str());
        }
        result.message = std::to_string(selected.size()) + " copied";
    };
    commands_.Add({"selection.copy", "Copy", "Copies the selected entities as text to the clipboard.", CommandKind::View, {}, "Ctrl+C", [copy](CommandCall&, R& result) { copy(result); }});
    commands_.Add({"selection.cut", "Cut", "Copies the selected entities as text to the clipboard and deletes them.", CommandKind::Change, {}, "Ctrl+X", [this, copy](CommandCall& call, R& result) {
                       copy(result);
                       if (result.ok) {
                           call.name = "entity.delete";  // recorded as what it does to the level
                           commands_.Find(call.name)->run(call, result);
                       }
                   }});
    commands_.Add({"selection.paste", "Paste", "Makes the entities of the clipboard, where they were, and selects them.", CommandKind::Change, {}, "Ctrl+V", [this](CommandCall& call, R& result) {
                       const char* text = headless_ ? nullptr : ImGui::GetClipboardText();
                       call.name = "entity.paste_text";
                       call.arguments["text"] = text != nullptr && text[0] != '\0' ? text : clipboard_;
                       commands_.Find(call.name)->run(call, result);
                   }});
    CommandParameter tolerance = Argument("tolerance", "integer", "how much a color may differ, of 255", false, "4");
    tolerance.maximum = 255;
    commands_.Add({"picture.compare", "Compare pictures", "How two pictures differ: how many pixels, where, and by how much; optionally a picture of the differences.", CommandKind::Query,
                   {Argument("a", "path", "a PNG file", true), Argument("b", "path", "another", true), Argument("difference", "path", "a PNG file to write: what differs in red"), tolerance}, "",
                   [](CommandCall& call, R& result) {
                       Image a;
                       Image b;
                       std::string error;
                       for (const auto& [name, image] : {std::make_pair("a", &a), std::make_pair("b", &b)}) {
                           if (!LoadImageFromFile(call.Get(name).c_str(), *image, error)) {
                               result.Fail(error);
                               result.error.argument = name;
                               return;
                           }
                       }
                       if (a.width != b.width || a.height != b.height) {
                           result.Fail("one is " + std::to_string(a.width) + " x " + std::to_string(a.height) + ", the other " + std::to_string(b.width) + " x " + std::to_string(b.height));
                           return;
                       }
                       const int allowed = static_cast<int>(call.GetNumber("tolerance", 4));
                       long long different = 0;
                       int largest = 0;
                       int low_x = a.width;
                       int low_y = a.height;
                       int high_x = -1;
                       int high_y = -1;
                       Image shown = a;
                       for (int y = 0; y < a.height; ++y) {
                           for (int x = 0; x < a.width; ++x) {
                               const size_t at = static_cast<size_t>(y * a.width + x) * 4;
                               int difference = 0;
                               for (size_t channel = 0; channel < 4; ++channel) {
                                   difference = std::max(difference, std::abs(static_cast<int>(a.pixels[at + channel]) - static_cast<int>(b.pixels[at + channel])));
                               }
                               largest = std::max(largest, difference);
                               const bool counts = difference > allowed;
                               if (counts) {
                                   ++different;
                                   low_x = std::min(low_x, x);
                                   low_y = std::min(low_y, y);
                                   high_x = std::max(high_x, x);
                                   high_y = std::max(high_y, y);
                               }
                               const int gray = (a.pixels[at] + a.pixels[at + 1] + a.pixels[at + 2]) / 6;
                               shown.pixels[at] = static_cast<std::uint8_t>(counts ? 255 : gray);
                               shown.pixels[at + 1] = static_cast<std::uint8_t>(counts ? 0 : gray);
                               shown.pixels[at + 2] = static_cast<std::uint8_t>(counts ? 0 : gray);
                               shown.pixels[at + 3] = 255;
                           }
                       }
                       const double percent = 100.0 * static_cast<double>(different) / static_cast<double>(a.width * a.height);
                       JsonWriter json;
                       json.BeginObject().Key("different_pixels").Integer(different).Key("percent").Number(percent).Key("largest").Integer(largest);
                       if (different > 0) {
                           json.Key("box").BeginArray().Integer(low_x).Integer(low_y).Integer(high_x).Integer(high_y).EndArray();
                       }
                       result.data = json.EndObject().GetText();
                       char text[160];
                       std::snprintf(text, sizeof(text), "%lld pixels differ (%.3f %%), by at most %d", different, percent, largest);
                       result.message = text;
                       if (call.Has("difference") && !SaveImageToPng(call.Get("difference").c_str(), shown)) {
                           result.Fail("cannot write " + call.Get("difference"));
                           result.error.argument = "difference";
                       }
                   }});
}

void EditorApp::AddProgramCommands() {
    CommandParameter window = Argument("name", "text", "the window", true);
    window.choices = {"Scene", "Level", "Inspector", "Material", "Look", "Land", "Assets", "Animation", "Keys", "Profiler", "Release", "Interface", "Files", "Console", "History", "Problems"};
    commands_.Add({"window.show", "Show window", "Shows a window and puts it in front.", CommandKind::View, {window}, "", [this](CommandCall& call, R&) {
                       closed_windows_.erase(call.Get("name"));
                       focus_window_ = call.Get("name");
                   }});
    commands_.Add({"window.reset_layout", "Reset layout", "Docks the windows as they are the first time.", CommandKind::View, {}, "", [this](CommandCall&, R&) { reset_layout_ = true; }});
    commands_.Add({"window.command_list", "Commands...", "Every command, found by typing.", CommandKind::View, {}, "Ctrl+P", [this](CommandCall&, R&) { command_list_ = true; }});
    commands_.Add({"window.press", "Press a button", "Runs a command as a button of the windows does: while a frame is drawn, with the questions a person is asked. For tests.", CommandKind::View,
                   {Argument("command", "text", "the command with its arguments", true)}, "", [this](CommandCall& call, R& result) {
                       CommandCall press;
                       std::string error;
                       if (headless_) {
                           result.Fail("there is no window");
                       } else if (!ParseCommand(call.Get("command"), press, error)) {
                           result.Fail(error);
                           result.error.argument = "command";
                       } else {
                           press.author = call.author;
                           to_press_.push_back(press);
                       }
                   }});
    commands_.Add({"window.picture", "Save a picture of the window", "Saves the editor's window with everything in it, as last drawn, into a PNG file.", CommandKind::File,
                   {Argument("path", "path", "the PNG file", true)}, "", [this](CommandCall& call, R& result) {
                       if (headless_) {
                           result.Fail("there is no window", {"view.picture"});
                       } else if (!renderer_.SaveFrameToPng(call.Get("path").c_str())) {
                           result.Fail("cannot write " + call.Get("path"));
                           result.error.argument = "path";
                       } else {
                           result.message = "saved " + call.Get("path");
                       }
                   }});
    commands_.Add({"editor.info", "About the editor", "The project, the level, whether it is saved, whether a copy can be recovered.", CommandKind::Query, {}, "",
                   [this](CommandCall&, R& result) {
                       std::error_code ec;
                       JsonWriter json;
                       json.BeginObject().Key("project").Text(project_.path).Key("level").Text(document_.GetPath()).Key("unsaved").Bool(document_.IsDirty());
                       json.Key("changed_on_disk").Bool(document_.IsChangedOnDisk()).Key("recoverable").Bool(!recovered_file_.empty());
                       json.Key("entities").Integer(static_cast<long long>(document_.GetScene().ListEntities(true).size()));
                       json.Key("objects").Integer(static_cast<long long>(document_.GetLevel().objects.size()));
                       json.Key("window").Bool(!headless_).Key("folder").Text(fs::current_path(ec).string()).EndObject();
                       result.data = json.GetText();
                       result.message = "project " + (project_.path.empty() ? std::string("(none)") : project_.path) + "\nlevel " +
                                        (document_.GetPath().empty() ? std::string("(new)") : document_.GetPath()) + (document_.IsDirty() ? " *" : "") +
                                        (recovered_file_.empty() ? "" : "\na copy can be recovered (recovery.restore, recovery.discard)");
                   }});
    commands_.Add({"editor.quit", "Quit", "Ends the editor.", CommandKind::File, {kDiscard}, "", [this](CommandCall& call, R& result) {
                       if (document_.IsDirty() && !call.GetBool("discard")) {
                           result.Fail("the level has changes that are not saved", {"level.save first", "discard=1"});
                           return;
                       }
                       quit_ = true;
                   }});
}

} // namespace poligon
