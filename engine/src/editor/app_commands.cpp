// The commands that need the editor program: files, the view, the land, projects, play, recovery.
#include "editor_app.h"

#include <algorithm>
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
                       const std::string path = LevelPath(call.Get("path"));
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
                       // Recorded as what it does: the copy will be gone.
                       call.name = "level.set_text";
                       call.arguments = {{"text", stream.str()}};
                       std::error_code ec;
                       fs::remove(recovered_file_, ec);
                       fs::remove(recovered_file_ + ".path", ec);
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
                       bool good = true;
                       const std::string text = CookProject(project_, renderer_, good);
                       failed_.clear();
                       ReadAssetNames();
                       if (good) {
                           result.message = text;
                       } else {
                           FailWithFile(result, project_.GetPath(project_.asset_list), text);
                       }
                   }});
    commands_.Add({"files.refresh", "Read folders again", "Reads the project's folders and asset list again.", CommandKind::View, {}, "", [this](CommandCall&, R&) {
                       ReadAssetNames();
                       thumbnails_.Clear();
                   }});
    CommandParameter folder = Argument("folder", "text", "what to show", true);
    folder.choices = {"Levels", "Prefabs", "Models", "Sounds", "Project"};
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
                       for (const auto& [key, names] : {std::make_pair("levels", &levels_), std::make_pair("prefabs", &prefabs_), std::make_pair("models", &models_),
                                                        std::make_pair("sounds", &sounds_)}) {
                           json.Key(key).Texts(*names);
                           result.message += (result.message.empty() ? "" : "\n") + std::string(key) + ":";
                           for (const std::string& name : *names) {
                               result.message += " " + name;
                           }
                       }
                       result.data = json.EndObject().GetText();
                   }});
    commands_.Add({"land.add", "Add land", "Gives the level a land of 1 x 1 km (hills with a hollow, grass, flowers) and builds it.", CommandKind::Change, {}, "",
                   [this](CommandCall&, R& result) { land_.AddLand(result); }});
    commands_.Add({"land.build", "Build", "Builds the land with the settings as they are.", CommandKind::File, {}, "", [this](CommandCall&, R& result) { land_.StartBuild(result); }});
    commands_.Add({"land.status", "Land's state", "none, shown, not built, changed (since it was built), generating or cooking.", CommandKind::Query, {}, "",
                   [this](CommandCall&, R& result) {
                       result.message = land_.GetStatus();
                       JsonWriter json;
                       json.BeginObject().Key("status").Text(land_.GetStatus());
                       if (LevelLand* land = land_.GetLand()) {
                           json.Key("patches").Integer(land->GetPatchCount()).Key("plants").Integer(land->GetPlantCount()).Key("water_surfaces").Integer(land->GetWaterSurfaceCount());
                       }
                       result.data = json.EndObject().GetText();
                   }});
    commands_.Add({"play.run", "Play", "Starts the game with the level as it is here (saved beside it as NAME.play.level).", CommandKind::File, {}, "F5", [this](CommandCall&, R& result) {
                       std::error_code ec;
                       if (config_.game_program.empty()) {
                           result.Fail("no game is named (the project's game, or --game)");
                           return;
                       }
                       if (!fs::exists(config_.game_program, ec)) {
                           result.Fail(config_.game_program + " is not there: build the game first");
                           return;
                       }
                       const std::string base = document_.GetPath().empty() ? LevelPath("untitled") : document_.GetPath();
                       const std::string play_path = base.substr(0, base.rfind('.')) + ".play.level";
                       std::ofstream(play_path, std::ios::binary) << document_.GetText();
                       std::vector<std::string> arguments = config_.game_arguments;
                       arguments.insert(arguments.end(), {"--level", play_path});
                       if (!config_.land_folder.empty() && !document_.GetLevel().world.empty()) {
                           arguments.insert(arguments.end(), {"--land", config_.land_folder});
                       }
                       if (!StartProgram(config_.game_program, arguments)) {
                           result.Fail("cannot start " + config_.game_program);
                           return;
                       }
                       result.message = "started " + config_.game_program;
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
    commands_.Add({"view.picture", "Save a picture", "Draws the scene as seen from the view, or from elsewhere, into a PNG file.", CommandKind::File, picture, "",
                   [this, set_view](CommandCall& call, R& result) {
                       FreeCamera view = camera_;
                       set_view(call, view, result);
                       if (!result.ok) {
                           return;
                       }
                       Camera camera = view.ToCamera(Camera{});
                       camera.far_plane = GetViewCamera().far_plane;
                       const std::string path = fs::path(call.Get("path")).has_extension() ? call.Get("path") : call.Get("path") + ".png";
                       std::string error;
                       if (!TakePicture(camera, static_cast<int>(call.GetNumber("width", 1280)), static_cast<int>(call.GetNumber("height", 720)),
                                        static_cast<int>(call.GetNumber("frames", 8)), path, error)) {
                           result.Fail(error);
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "saved " + path;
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

void EditorApp::AddProgramCommands() {
    CommandParameter window = Argument("name", "text", "the window", true);
    window.choices = {"Scene", "Level", "Inspector", "Land", "Files", "Console", "History"};
    commands_.Add({"window.show", "Show window", "Shows a window and puts it in front.", CommandKind::View, {window}, "", [this](CommandCall& call, R&) {
                       closed_windows_.erase(call.Get("name"));
                       focus_window_ = call.Get("name");
                   }});
    commands_.Add({"window.reset_layout", "Reset layout", "Docks the windows as they are the first time.", CommandKind::View, {}, "", [this](CommandCall&, R&) { reset_layout_ = true; }});
    commands_.Add({"window.command_list", "Commands...", "Every command, found by typing.", CommandKind::View, {}, "Ctrl+P", [this](CommandCall&, R&) { command_list_ = true; }});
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
                       json.Key("entities").Integer(static_cast<long long>(document_.GetScene().ListEntities().size()));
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
