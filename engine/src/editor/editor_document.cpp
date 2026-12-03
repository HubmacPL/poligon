#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <sstream>

#include "poligon/assets/assets.h"
#include "poligon/editor/commands.h"
#include "poligon/editor/editor.h"
#include "poligon/scene/scene_level.h"
#include "poligon/world/land_import.h"
#include "poligon/world/level_land.h"
#include "poligon/world/water.h"

namespace poligon {

namespace {

// One step back: the whole document as its text, and what was selected.
struct Snapshot {
    std::string text;
    LandStrokes strokes;
    std::string water;  // the text of the lakes' shapes
    std::vector<std::string> selected_entities;  // their paths; the last is the one shown
    int selected_object = -1;
    EditorStep step;  // what was done from here
};

// Ray against a box [low, high] in an entity's own space; the distance along the ray, or -1.
double HitBox(const EditorRay& ray, const glm::dvec3& position, const glm::quat& rotation, const glm::vec3& scale, glm::vec3 low,
              glm::vec3 high) {
    const glm::quat inverse = glm::inverse(rotation);
    const glm::vec3 safe_scale = glm::max(glm::abs(scale), glm::vec3(1e-6f)) * glm::sign(scale + glm::vec3(1e-12f));
    const glm::vec3 origin = (inverse * glm::vec3(ray.origin - position)) / safe_scale;
    const glm::vec3 direction = (inverse * ray.direction) / safe_scale;
    float near_t = -std::numeric_limits<float>::max();
    float far_t = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-12f) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) {
                return -1.0;
            }
            continue;
        }
        float t0 = (low[axis] - origin[axis]) / direction[axis];
        float t1 = (high[axis] - origin[axis]) / direction[axis];
        if (t0 > t1) {
            std::swap(t0, t1);
        }
        near_t = std::max(near_t, t0);
        far_t = std::min(far_t, t1);
    }
    if (near_t > far_t || far_t < 0.0f) {
        return -1.0;
    }
    return std::max(near_t, 0.0f);
}

// The command that puts a whole level here.
std::string MakeSetTextCommand(const std::string& text) {
    CommandCall call;
    call.name = "level.set_text";
    call.arguments["text"] = text;
    return FormatCommand(call);
}

WorldTransform ComposeTransform(const WorldTransform& parent, const Transform& local) {
    WorldTransform out;
    out.position = parent.position + glm::dvec3(parent.rotation * (parent.scale * glm::vec3(local.position)));
    out.rotation = glm::normalize(parent.rotation * local.rotation);
    out.scale = parent.scale * local.scale;
    return out;
}

} // namespace

struct EditorDocument::Impl {
    SceneServices services;
    PrefabSource prefabs;
    std::map<std::string, std::string> known_prefabs;  // their texts as last read
    bool restoring = false;
    MaterialSource materials;
    std::shared_ptr<const NavMesh> nav_mesh;
    std::function<void(Scene&)> register_components;
    std::vector<std::string> level_words;
    std::unique_ptr<flecs::world> world;
    std::unique_ptr<Scene> scene;
    Level level;
    LandStrokes strokes;
    LandStrokes saved_strokes;
    std::string water;        // the text of the file land.water names, as it is here
    std::string saved_water;  // and as the file holds it
    bool is_prefab = false;     // what is edited is a prefab's file
    std::string prefab_folder;
    std::string path;
    std::string saved_text;   // the level's own text (Text) when it was opened or saved
    std::string source_text;  // the file's, whose comments are kept
    std::string file_text;    // what the file held when it was last read or written here
    EditorSelection selection;
    std::vector<flecs::entity> more;  // selected besides selection.entity, in the order they were
    std::vector<Snapshot> undo;
    std::vector<Snapshot> redo;
    std::vector<Snapshot> kept_redo;  // while a change goes on that may come to nothing
    int change_depth = 0;
    const LevelLand* land = nullptr;
    // The heights of things put by hand, found again only when the thing changes: asking the land
    // may read a patch from a file.
    struct ObjectHeight {
        LevelObject object;
        const LoadedModel* model = nullptr;
        double height = 0.0;
        bool known = false;
    };
    std::vector<ObjectHeight> object_heights;

    std::string Text() const { return is_prefab ? "poligon-prefab 1\n" + scene->SaveEntities() : WriteSceneLevel(*scene, level); }

    static bool IsPrefabText(const std::string& text) {
        std::istringstream stream(text);
        for (std::string line; std::getline(stream, line);) {
            const size_t start = line.find_first_not_of(" \t\r");
            if (start != std::string::npos && line[start] != '#') {
                return line.compare(start, 14, "poligon-prefab") == 0;
            }
        }
        return false;
    }

    flecs::entity Find(const std::string& entity_path) const { return scene->FindEntityByPath(entity_path); }
    std::string PathOf(flecs::entity entity) const { return scene->GetEntityPath(entity); }

    // What is made at the top goes under the entity of a prefab that is edited: it has only one.
    flecs::entity TopParent() const {
        const std::vector<flecs::entity> roots = scene->GetRoots();
        return is_prefab && !roots.empty() ? roots[0] : flecs::entity();
    }

    // Reads everything again from its text: prefabs were changed.
    bool ReadAgain(std::string& error) {
        const Snapshot before = Take();
        const bool dirty = before.text != saved_text;
        std::vector<std::string> left_out;
        scene->ForgetPrefabs();
        const bool good = Load(before.text, error, &left_out);
        if (!good) {
            scene->TakeBackPrefabs();
        }
        Restore(before);
        if (!dirty) {
            saved_text = Text();
        }
        return good;
    }

    // Writes a prefab's file; when it does not read then (one that holds itself), it is as before.
    bool WritePrefab(const std::string& name, const std::string& text, std::string& error) {
        if (prefab_folder.empty()) {
            error = "there is no folder of prefabs";
            return false;
        }
        const std::filesystem::path file = std::filesystem::path(prefab_folder) / (name + ".prefab");
        const auto read = [&file](std::string& out) {
            std::ifstream stream(file, std::ios::binary);
            std::ostringstream all;
            all << stream.rdbuf();
            out = all.str();
            return static_cast<bool>(stream);
        };
        const auto write = [&file](const std::string& what) {
            std::ofstream stream(file, std::ios::binary);
            stream << what;
            stream.flush();
            return static_cast<bool>(stream);
        };
        std::string old;
        const bool was_there = read(old);
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        if (!write(was_there ? KeepLevelComments(old, text) : text)) {
            error = "cannot write " + file.string();
            return false;
        }
        scene->ForgetPrefabs();
        flecs::entity tried = scene->Spawn(name, Transform(), error);
        if (tried) {
            tried.destruct();
            return true;
        }
        if (was_there) {
            write(old);
        } else {
            std::filesystem::remove(file, ec);
        }
        scene->ForgetPrefabs();
        return false;
    }

    Snapshot Take() const {
        Snapshot snapshot;
        snapshot.text = Text();
        snapshot.strokes = strokes;
        snapshot.water = water;
        if (selection.entity) {
            std::vector<flecs::entity> selected = more;
            selected.push_back(selection.entity);
            for (const flecs::entity entity : selected) {
                snapshot.selected_entities.push_back(PathOf(entity));
            }
        }
        snapshot.selected_object = selection.object;
        return snapshot;
    }

    // Before a change: remember the document (once for a change made of many steps).
    void Remember() {
        if (change_depth > 0) {
            return;
        }
        undo.push_back(Take());
        kept_redo.clear();
        kept_redo.swap(redo);
    }

    // After a change that turned out to change nothing (or failed): forget the step.
    void ForgetIfSame() {
        if (change_depth == 0 && !undo.empty() && undo.back().text == Text() && undo.back().strokes == strokes && undo.back().water == water) {
            undo.pop_back();
            if (redo.empty()) {
                redo.swap(kept_redo);
            }
        }
    }

    // Layers and rules as the level's lines, taken only when they read back.
    bool SetLandLines(const std::vector<GroundLayer>& layers, const std::vector<PlantRule>& rules, std::string& error) {
        Level changed = level;
        WriteLevelLand(changed, layers, rules);
        std::vector<GroundLayer> read_layers;
        std::vector<PlantRule> read_rules;
        // Lines have no numbers until the level is saved, so the message keeps only its reason.
        if (!ReadLevelLand(changed, read_layers, read_rules, error)) {
            error = error.substr(error.find(": ") == std::string::npos ? 0 : error.find(": ") + 2);
            return false;
        }
        Remember();
        level.other_lines = changed.other_lines;
        ForgetIfSame();
        return true;
    }

    void RemoveEntities() {
        for (const flecs::entity root : scene->GetRoots()) {
            root.destruct();
        }
        // Entities a game made by hand without the tag of a scene root are not ours to remove.
    }

    // The text files the land is cooked with, as they are here when the files do not hold them yet.
    void Hold() {
        level.held_files.clear();
        if (!level.strokes.empty() && strokes != saved_strokes) {
            level.held_files[level.strokes] = WriteLandStrokes(strokes);
        }
        if (!level.land.water.empty() && water != saved_water) {
            level.held_files[level.land.water] = water;
        }
    }

    // The shapes' file the level names, as it is on disk (empty: none, or not there).
    std::string ReadWaterFile() const {
        std::string text;
        if (!is_prefab && !level.land.water.empty()) {
            std::ifstream file(level.GetPath(level.land.water), std::ios::binary);
            std::ostringstream stream;
            stream << file.rdbuf();
            text = stream.str();
        }
        return text;
    }

    // Files the level names (its land's) are relative to its file.
    void SetLevelFolder() {
        std::error_code ec;
        level.folder = path.empty() ? std::string() : std::filesystem::absolute(path, ec).lexically_normal().parent_path().string();
    }

    bool Load(const std::string& text, std::string& error, std::vector<std::string>* left_out = nullptr) {
        RemoveEntities();
        selection = EditorSelection{};
        more.clear();
        level = Level();
        is_prefab = IsPrefabText(text);
        if (!is_prefab) {
            if (!ParseSceneLevel(text, *scene, level, error, level_words, left_out)) {
                return false;
            }
            SetLevelFolder();
            return true;
        }
        // A prefab's file: its first line, and one entity.
        std::vector<std::pair<int, std::string>> lines;
        std::istringstream stream(text);
        bool started = false;
        int number = 0;
        for (std::string line; std::getline(stream, line);) {
            ++number;
            if (!started && line.find("poligon-prefab") != std::string::npos && line.find('#') == std::string::npos) {
                started = true;
                continue;
            }
            lines.emplace_back(number, line);
        }
        return scene->LoadEntities(lines, error, nullptr, left_out);
    }

    void MakeScene() {
        world = std::make_unique<flecs::world>();
        RegisterEngineTypes(*world);
        scene = std::make_unique<Scene>(*world, services);
        scene->SetPrefabSource([this](const std::string& name, std::string& text) {
            if (prefabs && prefabs(name, text)) {
                known_prefabs[name] = text;
                return true;
            }
            // A step of the history may hold one whose file was deleted since.
            const auto known = known_prefabs.find(name);
            if (!restoring || known == known_prefabs.end()) {
                return false;
            }
            text = known->second;
            return true;
        });
        scene->SetMaterialSource(materials);
        scene->SetNavMesh(nav_mesh);
        if (register_components) {
            register_components(*scene);
        }
    }

    // A step made with older code of the game may hold what the code of now does not know.
    void Restore(const Snapshot& snapshot, std::vector<std::string>* named = nullptr) {
        std::string error;
        std::vector<std::string> left_out;
        restoring = true;
        Load(snapshot.text, error, named != nullptr ? named : &left_out);
        restoring = false;
        strokes = snapshot.strokes;
        water = snapshot.water;
        for (const std::string& entity_path : snapshot.selected_entities) {
            const flecs::entity entity = Find(entity_path);
            if (entity) {
                if (selection.entity) {
                    more.push_back(selection.entity);
                }
                selection.entity = entity;
            }
        }
        if (snapshot.selected_object >= 0 && static_cast<size_t>(snapshot.selected_object) < level.objects.size()) {
            selection.object = snapshot.selected_object;
        }
    }

    // The joint's place in its model in the rest pose (the editor does not play clips).
    WorldTransform JointRestPlace(flecs::entity parent, int joint) {
        const LoadedModel* model = scene->GetModel(parent);
        WorldTransform place;
        if (model == nullptr || joint < 0 || static_cast<size_t>(joint) >= model->model.skeleton.joints.size()) {
            return place;
        }
        glm::mat4 matrix(1.0f);
        for (int current = joint; current >= 0; current = model->model.skeleton.joints[static_cast<size_t>(current)].parent) {
            matrix = model->model.skeleton.joints[static_cast<size_t>(current)].rest.ToMatrix() * matrix;
        }
        place.position = glm::dvec3(glm::vec3(matrix[3]));
        place.scale = glm::vec3(glm::length(glm::vec3(matrix[0])), glm::length(glm::vec3(matrix[1])), glm::length(glm::vec3(matrix[2])));
        place.rotation = glm::normalize(glm::quat_cast(
            glm::mat3(glm::vec3(matrix[0]) / place.scale.x, glm::vec3(matrix[1]) / place.scale.y, glm::vec3(matrix[2]) / place.scale.z)));
        return place;
    }

    // Without those that are under another of them.
    std::vector<flecs::entity> Topmost(const std::vector<flecs::entity>& entities) const {
        std::vector<flecs::entity> top;
        for (const flecs::entity entity : entities) {
            bool under = false;
            for (flecs::entity up = entity.parent(); up && !under; up = up.parent()) {
                under = std::find(entities.begin(), entities.end(), up) != entities.end();
            }
            if (!under) {
                top.push_back(entity);
            }
        }
        return top;
    }

    // Puts an entity under `parent` (0: at the top) with its name made free among the new siblings.
    void MoveUnder(flecs::entity entity, flecs::entity parent) {
        const std::string name = entity.name().c_str();
        if (!name.empty()) {
            entity.set_name(nullptr);
        }
        if (parent) {
            entity.child_of(parent);
        } else {
            entity.remove(flecs::ChildOf, flecs::Wildcard);
        }
        if (!name.empty()) {
            std::string unique = name;
            for (int i = 2; parent ? parent.lookup(unique.c_str(), false) : world->lookup(unique.c_str(), "::", "::", false); ++i) {
                unique = name + "_" + std::to_string(i);
            }
            entity.set_name(unique.c_str());
        }
    }

    WorldTransform WorldOf(flecs::entity entity) {
        const Transform* local = entity.try_get<Transform>();
        const Transform own = local != nullptr ? *local : Transform();
        const flecs::entity parent = entity.parent();
        if (!parent || !parent.has<Transform>()) {
            WorldTransform out;
            out.position = own.position;
            out.rotation = own.rotation;
            out.scale = own.scale;
            return out;
        }
        WorldTransform base = WorldOf(parent);
        const AttachToJoint* attach = entity.try_get<AttachToJoint>();
        if (attach != nullptr && attach->joint >= 0) {
            const WorldTransform joint = JointRestPlace(parent, attach->joint);
            base = ComposeTransform(base, Transform(joint.position, joint.rotation, joint.scale));
        }
        return ComposeTransform(base, own);
    }
};

EditorDocument::EditorDocument(const SceneServices& services, PrefabSource prefabs, std::function<void(Scene&)> register_components,
                               std::vector<std::string> level_words)
    : impl_(std::make_unique<Impl>()) {
    Impl& impl = *impl_;
    impl.services = services;
    impl.services.physics = nullptr;  // the editor does not simulate
    impl.services.audio = nullptr;
    impl.prefabs = std::move(prefabs);
    impl.register_components = std::move(register_components);
    impl.level_words = std::move(level_words);
    impl.level_words.insert(impl.level_words.end(), GetLevelLandWords().begin(), GetLevelLandWords().end());
    impl.MakeScene();
    New();
}

void EditorDocument::ExchangeComponents(const std::function<void()>& exchange, std::function<void(Scene&)> register_components,
                                        std::vector<std::string>& left_out) {
    Impl& impl = *impl_;
    const Snapshot before = impl.Take();
    const bool dirty = IsDirty();
    impl.selection = EditorSelection{};
    impl.more.clear();
    impl.nav_mesh = impl.scene->GetSharedNavMesh();
    impl.scene.reset();
    impl.world.reset();
    impl.register_components = nullptr;
    exchange();
    impl.register_components = std::move(register_components);
    impl.MakeScene();
    impl.Restore(before, &left_out);
    // New members with new defaults write the level differently without anyone having changed it.
    if (!dirty && left_out.empty()) {
        impl.saved_text = impl.Text();
    }
}

EditorDocument::~EditorDocument() {
    impl_->scene.reset();
    impl_->world.reset();
}

void EditorDocument::New() {
    Impl& impl = *impl_;
    impl.RemoveEntities();
    impl.level = Level();
    impl.strokes.clear();
    impl.saved_strokes.clear();
    impl.water.clear();
    impl.saved_water.clear();
    impl.is_prefab = false;
    impl.path.clear();
    impl.selection = EditorSelection{};
    impl.more.clear();
    impl.undo.clear();
    impl.redo.clear();
    impl.saved_text = impl.Text();
    impl.source_text.clear();
    impl.file_text.clear();
}

bool EditorDocument::OpenText(const std::string& text, std::string& error) {
    Impl& impl = *impl_;
    if (!impl.Load(text, error)) {
        return false;
    }
    impl.undo.clear();
    impl.redo.clear();
    impl.strokes.clear();
    impl.saved_strokes.clear();
    impl.water.clear();
    impl.saved_water.clear();
    impl.saved_text = impl.Text();
    impl.source_text = text;
    return true;
}

bool EditorDocument::Open(const std::string& path, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    std::ostringstream stream;
    stream << file.rdbuf();
    if (!OpenText(stream.str(), error)) {
        error = path + ": " + error;
        return false;
    }
    impl_->path = path;
    impl_->SetLevelFolder();
    impl_->file_text = impl_->source_text;
    if (!impl_->level.strokes.empty()) {
        const std::string file_name = (std::filesystem::path(path).parent_path() / impl_->level.strokes).lexically_normal().string();
        if (!LoadLandStrokes(file_name, impl_->strokes, error)) {
            return false;
        }
        impl_->saved_strokes = impl_->strokes;
    }
    impl_->water = impl_->saved_water = impl_->ReadWaterFile();
    return true;
}

bool EditorDocument::Save(std::string& error, bool overwrite) {
    if (impl_->path.empty()) {
        error = "the level has no file yet (Save As)";
        return false;
    }
    if (!overwrite && IsChangedOnDisk()) {
        error = impl_->path + " was changed by another program since it was read";
        return false;
    }
    return SaveAs(impl_->path, error);
}

bool EditorDocument::SaveAs(const std::string& path, std::string& error) {
    Impl& impl = *impl_;
    if (!impl.is_prefab && (!impl.strokes.empty() || !impl.level.strokes.empty())) {
        // The strokes first: a level never names a file that is not there.
        const std::filesystem::path file = std::filesystem::path(path).replace_extension(".strokes");
        std::ofstream stream(file, std::ios::binary);
        stream << WriteLandStrokes(impl.strokes);
        stream.flush();
        if (!stream) {
            error = "cannot write " + file.string();
            return false;
        }
        impl.level.strokes = file.filename().string();
    }
    if (!impl.is_prefab && !impl.level.land.water.empty() && (impl.water != impl.saved_water || path != impl.path)) {
        // The lakes' shapes too, relative to where the level goes.
        std::filesystem::path file(impl.level.land.water);
        if (file.is_relative()) {
            file = std::filesystem::path(path).parent_path() / file;
        }
        std::ofstream stream(file, std::ios::binary);
        stream << impl.water;
        stream.flush();
        if (!stream) {
            error = "cannot write " + file.string();
            return false;
        }
    }
    const std::string text = GetText();
    if (impl.is_prefab) {
        if (impl.scene->GetRoots().size() != 1) {
            error = "a prefab is one entity with what is under it; there are " + std::to_string(impl.scene->GetRoots().size()) + " at the top";
            return false;
        }
        const std::string name = GetPrefabName(path);
        if (!name.empty()) {
            if (!impl.WritePrefab(name, text, error)) {
                return false;
            }
            std::ifstream written(path, std::ios::binary);
            std::ostringstream stream;
            stream << written.rdbuf();
            impl.path = path;
            impl.saved_text = impl.Text();
            impl.source_text = stream.str();
            impl.file_text = stream.str();
            return true;
        }
    }
    std::ofstream file(path, std::ios::binary);
    file << text;
    file.flush();
    if (!file) {
        error = "cannot write " + path;
        return false;
    }
    impl.path = path;
    impl.SetLevelFolder();
    impl.saved_strokes = impl.strokes;
    impl.saved_water = impl.water;
    impl.saved_text = impl.Text();
    impl.source_text = text;
    impl.file_text = text;
    return true;
}

std::string EditorDocument::GetText() const {
    return KeepLevelComments(impl_->source_text, impl_->Text());
}

std::string EditorDocument::GetLevelText() const {
    return impl_->Text();
}

bool EditorDocument::ReplaceText(const std::string& text, std::string& error) {
    Impl& impl = *impl_;
    if (Impl::IsPrefabText(text) != impl.is_prefab) {
        error = impl.is_prefab ? "a prefab is open, and this is the text of a level" : "a level is open, and this is the text of a prefab";
        return false;
    }
    const Snapshot before = impl.Take();
    impl.Remember();
    if (!impl.Load(text, error)) {
        impl.Restore(before);
        impl.ForgetIfSame();
        return false;
    }
    return true;
}

bool EditorDocument::IsChangedOnDisk() const {
    std::string text;
    return IsChangedOnDisk(text);
}

bool EditorDocument::IsChangedOnDisk(std::string& text) const {
    if (impl_->path.empty()) {
        return false;
    }
    std::ifstream file(impl_->path, std::ios::binary);
    if (!file) {
        return false;  // gone, or being written just now
    }
    std::ostringstream stream;
    stream << file.rdbuf();
    text = stream.str();
    return text != impl_->file_text;
}

bool EditorDocument::Reload(std::string& error) {
    Impl& impl = *impl_;
    std::string text;
    if (impl.change_depth > 0 || !IsChangedOnDisk(text)) {
        error = "nothing to read again";
        return false;
    }
    Snapshot before = impl.Take();
    before.step.label = "level.reload";
    before.step.author = "another program";
    const std::string selected = impl.selection.entity ? impl.selection.entity.name().c_str() : "";
    if (!impl.Load(text, error)) {
        impl.Restore(before);
        error = impl.path + ": " + error;
        return false;
    }
    impl.undo.push_back(before);
    impl.redo.clear();
    impl.saved_text = impl.Text();
    impl.undo.back().step.commands = {MakeSetTextCommand(impl.saved_text)};
    impl.source_text = text;
    impl.file_text = text;
    if (!selected.empty()) {
        impl.selection.entity = impl.scene->FindEntity(selected);
    }
    return true;
}

void EditorDocument::KeepOverDisk() {
    std::string text;
    if (IsChangedOnDisk(text)) {
        impl_->file_text = text;
        impl_->saved_text.clear();  // what is here is not what the file holds
    }
}

const std::string& EditorDocument::GetPath() const {
    return impl_->path;
}

bool EditorDocument::IsDirty() const {
    return impl_->Text() != impl_->saved_text || impl_->strokes != impl_->saved_strokes || impl_->water != impl_->saved_water;
}

Scene& EditorDocument::GetScene() {
    return *impl_->scene;
}

flecs::world& EditorDocument::GetWorld() {
    return *impl_->world;
}

Level& EditorDocument::GetLevel() {
    impl_->Hold();
    return impl_->level;
}

flecs::entity EditorDocument::FindEntity(const std::string& path) const {
    return impl_->Find(path);
}

std::string EditorDocument::GetEntityPath(flecs::entity entity) const {
    return impl_->PathOf(entity);
}

const EditorSelection& EditorDocument::GetSelection() const {
    return impl_->selection;
}

void EditorDocument::Select(flecs::entity entity) {
    ClearSelection();
    impl_->selection.entity = entity;
}

std::vector<flecs::entity> EditorDocument::GetSelectedEntities() const {
    std::vector<flecs::entity> selected;
    if (impl_->selection.entity) {
        for (const flecs::entity entity : impl_->scene->ListEntities(true)) {
            if (IsSelected(entity)) {
                selected.push_back(entity);
            }
        }
    }
    return selected;
}

bool EditorDocument::IsSelected(flecs::entity entity) const {
    return entity && (impl_->selection.entity == entity || std::find(impl_->more.begin(), impl_->more.end(), entity) != impl_->more.end());
}

void EditorDocument::SelectEntities(const std::vector<flecs::entity>& entities) {
    ClearSelection();
    for (const flecs::entity entity : entities) {
        if (!IsSelected(entity)) {
            ToggleSelection(entity);
        }
    }
}

void EditorDocument::ToggleSelection(flecs::entity entity) {
    Impl& impl = *impl_;
    impl.selection.object = -1;
    const auto found = std::find(impl.more.begin(), impl.more.end(), entity);
    if (found != impl.more.end()) {
        impl.more.erase(found);
    } else if (impl.selection.entity == entity) {
        impl.selection.entity = impl.more.empty() ? flecs::entity() : impl.more.back();
        if (!impl.more.empty()) {
            impl.more.pop_back();
        }
    } else {
        if (impl.selection.entity) {
            impl.more.push_back(impl.selection.entity);
        }
        impl.selection.entity = entity;
    }
}

void EditorDocument::SelectObject(int index) {
    ClearSelection();
    if (index >= 0 && static_cast<size_t>(index) < impl_->level.objects.size()) {
        impl_->selection.object = index;
    }
}

void EditorDocument::ClearSelection() {
    impl_->selection = EditorSelection{};
    impl_->more.clear();
}

EditorSelection EditorDocument::Pick(const EditorRay& ray) {
    Impl& impl = *impl_;
    EditorSelection best;
    double best_distance = std::numeric_limits<double>::max();
    for (const flecs::entity entity : impl.scene->ListEntities(true)) {
        const WorldTransform place = impl.WorldOf(entity);
        double distance = -1.0;
        glm::vec3 low;
        glm::vec3 high;
        if (GetDrawnBounds(entity, low, high)) {
            distance = HitBox(ray, place.position, place.rotation, place.scale, low, high);
        } else {
            distance = HitBox(ray, place.position, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::vec3(-0.5f), glm::vec3(0.5f));
        }
        if (distance >= 0.0 && distance < best_distance) {
            best_distance = distance;
            best = EditorSelection{};
            best.entity = entity;
        }
    }
    // What a prefab made is picked as a whole; when that is selected already, the part of it.
    if (best.entity && best.entity.has<FromPrefab>()) {
        const flecs::entity whole = impl.scene->GetPrefabRoot(best.entity);
        bool inside = false;
        for (flecs::entity up = best.entity; up && up != whole.parent(); up = up.parent()) {
            inside = inside || IsSelected(up);
        }
        if (!inside) {
            best.entity = whole;
        }
    }
    for (size_t i = 0; i < impl.level.objects.size(); ++i) {
        const LoadedModel* model = impl.services.assets != nullptr ? impl.services.assets->FindModel(impl.level.objects[i].asset) : nullptr;
        if (model == nullptr && impl.services.assets != nullptr && impl.services.renderer != nullptr) {
            std::string error;
            model = impl.services.assets->LoadModel(*impl.services.renderer, impl.level.objects[i].asset, error);
        }
        const Transform place = GetObjectTransform(static_cast<int>(i));
        const glm::vec3 low = model != nullptr ? model->model.bounds_min : glm::vec3(-0.5f);
        const glm::vec3 high = model != nullptr ? model->model.bounds_max : glm::vec3(0.5f);
        const double distance = HitBox(ray, place.position, place.rotation, place.scale, low, high);
        if (distance >= 0.0 && distance < best_distance) {
            best_distance = distance;
            best = EditorSelection{};
            best.object = static_cast<int>(i);
        }
    }
    return best;
}

flecs::entity EditorDocument::AddEntity(const std::string& name, flecs::entity parent) {
    Impl& impl = *impl_;
    impl.Remember();
    if (!parent) {
        parent = impl.TopParent();
    }
    flecs::entity entity = impl.scene->CreateEntity(name);
    if (parent) {
        entity.child_of(parent);
    }
    Select(entity);
    return entity;
}

flecs::entity EditorDocument::AddPrefab(const std::string& prefab, const Transform& transform, std::string& error) {
    Impl& impl = *impl_;
    impl.Remember();
    const std::string base = prefab.substr(prefab.find_last_of('/') + 1);
    flecs::entity entity = impl.scene->Spawn(prefab, transform, error, base);
    if (!entity) {
        impl.ForgetIfSame();
        return entity;
    }
    const flecs::entity top = impl.TopParent();
    if (top && top != entity) {
        impl.MoveUnder(entity, top);
    }
    Select(entity);
    return entity;
}

void EditorDocument::DeleteSelection() {
    Impl& impl = *impl_;
    if (impl.selection.IsEmpty()) {
        return;
    }
    impl.Remember();
    if (impl.selection.entity) {
        for (const flecs::entity entity : GetSelectedEntities()) {
            if (entity.is_alive()) {  // not gone with one above it
                entity.destruct();
            }
        }
    } else {
        impl.level.objects.erase(impl.level.objects.begin() + impl.selection.object);
    }
    ClearSelection();
}

void EditorDocument::DuplicateSelection() {
    Impl& impl = *impl_;
    if (impl.selection.IsEmpty()) {
        return;
    }
    BeginChange();
    if (impl.selection.object >= 0) {
        LevelObject copy = impl.level.objects[static_cast<size_t>(impl.selection.object)];
        copy.position.x += 1.0;
        impl.level.objects.push_back(copy);
        SelectObject(static_cast<int>(impl.level.objects.size()) - 1);
        EndChange();
        return;
    }
    std::vector<flecs::entity> copies;
    for (const flecs::entity original : impl.Topmost(GetSelectedEntities())) {
        const flecs::entity parent = original.parent();
        const std::vector<flecs::entity> roots_before = impl.scene->GetRoots();
        std::string error;
        if (impl.scene->LoadEntitiesFromText(impl.scene->SaveEntity(original), error)) {
            const std::vector<flecs::entity> roots_after = impl.scene->GetRoots();
            flecs::entity copy = roots_after.empty() ? flecs::entity() : roots_after.back();
            if (copy && std::find(roots_before.begin(), roots_before.end(), copy) == roots_before.end()) {
                if (parent && parent.has<SceneEntity>()) {
                    impl.MoveUnder(copy, parent);  // the same place under the same parent as the original
                    impl.scene->ResolveEntityRefs();
                }
                copies.push_back(copy);
            }
        }
    }
    SelectEntities(copies);
    EndChange();
}

std::string EditorDocument::CopyText(const std::vector<flecs::entity>& entities) const {
    Impl& impl = *impl_;
    std::string text;
    for (const flecs::entity entity : impl.Topmost(entities)) {
        // As it would be at the top of the level: a copy is made there, its place in the world written,
        // and taken away again.
        const Transform kept = entity.get<Transform>();
        const WorldTransform place = impl.WorldOf(entity);
        entity.set<Transform>(Transform(place.position, place.rotation, place.scale));
        text += impl.scene->SaveEntity(entity);
        entity.set<Transform>(kept);
    }
    return text;
}

std::vector<flecs::entity> EditorDocument::Paste(const std::string& text, std::string& error) {
    Impl& impl = *impl_;
    const Snapshot before = impl.Take();
    const std::vector<flecs::entity> roots_before = impl.scene->GetRoots();
    BeginChange();
    std::vector<flecs::entity> made;
    if (impl.scene->LoadEntitiesFromText(text, error)) {
        for (const flecs::entity root : impl.scene->GetRoots()) {
            if (std::find(roots_before.begin(), roots_before.end(), root) == roots_before.end()) {
                made.push_back(root);
            }
        }
        const flecs::entity top = impl.TopParent();
        for (const flecs::entity root : made) {
            if (top && std::find(made.begin(), made.end(), top) == made.end()) {
                impl.MoveUnder(root, top);
            }
        }
        impl.scene->ResolveEntityRefs();
        SelectEntities(made);
    } else {
        impl.Restore(before);
    }
    EndChange();
    return made;
}

bool EditorDocument::SetMember(flecs::entity entity, const std::string& member_path, const std::string& value, std::string& error) {
    Impl& impl = *impl_;
    impl.Remember();
    const bool done = impl.scene->SetMemberFromText(entity, member_path, value, error);
    impl.ForgetIfSame();
    return done;
}

void EditorDocument::AddComponent(flecs::entity entity, flecs::entity_t component) {
    Impl& impl = *impl_;
    impl.Remember();
    entity.add(component);
    std::set<std::string> needed_by_new;
    // And what it needs, and what that needs.
    for (bool added = true; added;) {
        added = false;
        for (const MissingComponent& missing : impl.scene->FindMissingComponents(entity)) {
            const flecs::entity_t needed = impl.scene->FindComponentByName(missing.needed);
            const bool is_new = missing.component == ecs_get_name(impl.world->c_ptr(), component) || needed_by_new.count(missing.component) != 0;
            if (needed != 0 && is_new && !entity.has(needed)) {
                entity.add(needed);
                needed_by_new.insert(missing.needed);
                added = true;
            }
        }
    }
    impl.ForgetIfSame();
}

void EditorDocument::RemoveComponent(flecs::entity entity, flecs::entity_t component) {
    Impl& impl = *impl_;
    if (component == impl.world->component<Transform>().id()) {
        return;  // every scene entity has one
    }
    impl.Remember();
    entity.remove(component);
    impl.ForgetIfSame();
}

bool EditorDocument::Rename(flecs::entity entity, const std::string& name) {
    Impl& impl = *impl_;
    if (entity.has<FromPrefab>()) {
        return false;  // its name is how its changes are saved
    }
    const flecs::entity parent = entity.parent();
    const flecs::entity taken = parent ? parent.lookup(name.c_str(), false) : impl.world->lookup(name.c_str(), "::", "::", false);
    if (name.empty() || (taken && taken != entity) || name.find_first_of(" .:") != std::string::npos) {
        return false;
    }
    impl.Remember();
    entity.set_name(name.c_str());
    impl.ForgetIfSame();
    return true;
}

bool EditorDocument::Reparent(flecs::entity entity, flecs::entity parent) {
    Impl& impl = *impl_;
    if (entity.has<FromPrefab>()) {
        return false;
    }
    for (flecs::entity up = parent; up; up = up.parent()) {
        if (up == entity) {
            return false;  // not under itself
        }
    }
    const WorldTransform world_place = impl.WorldOf(entity);
    impl.Remember();
    impl.MoveUnder(entity, parent);
    Transform local(world_place.position, world_place.rotation, world_place.scale);
    if (parent) {
        const WorldTransform base = impl.WorldOf(parent);
        const glm::quat inverse = glm::inverse(base.rotation);
        local.position = glm::dvec3((inverse * glm::vec3(world_place.position - base.position)) / base.scale);
        local.rotation = glm::normalize(inverse * world_place.rotation);
        local.scale = world_place.scale / base.scale;
    }
    entity.set<Transform>(local);
    entity.remove<AttachToJoint>();
    impl.ForgetIfSame();
    return true;
}

// --- Prefabs ---

bool EditorDocument::IsPrefab() const {
    return impl_->is_prefab;
}

void EditorDocument::SetMaterialSource(MaterialSource source) {
    impl_->materials = std::move(source);
    impl_->scene->SetMaterialSource(impl_->materials);
}

void EditorDocument::SetPrefabFolder(const std::string& folder) {
    impl_->prefab_folder = folder;
}

const std::string& EditorDocument::GetPrefabFolder() const {
    return impl_->prefab_folder;
}

std::string EditorDocument::GetPrefabName(const std::string& path) const {
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::weakly_canonical(impl_->prefab_folder, ec);
    const std::filesystem::path file = std::filesystem::weakly_canonical(path, ec);
    const std::string relative = file.lexically_relative(folder).generic_string();
    if (impl_->prefab_folder.empty() || relative.empty() || relative.rfind("..", 0) == 0 || file.extension() != ".prefab") {
        return std::string();
    }
    return relative.substr(0, relative.size() - 7);
}

bool EditorDocument::SavePrefab(flecs::entity entity, const std::string& name, bool replace, std::string& error) {
    Impl& impl = *impl_;
    const std::string base = impl.scene->GetPrefab(entity);
    if (base == name) {
        error = "it is made from " + name + " (prefab.apply puts its changes into it)";
        return false;
    }
    std::string text = impl.scene->MakePrefabText(entity, name.substr(name.find_last_of('/') + 1), base, error);
    if (text.empty() || !impl.WritePrefab(name, text, error)) {
        return false;
    }
    if (!replace || entity.has<FromPrefab>() || (impl.is_prefab && impl.TopParent() == entity)) {
        return impl.ReadAgain(error);
    }
    BeginChange();
    const bool good = impl.scene->TurnIntoPrefab(entity, name, error) && impl.ReadAgain(error);
    EndChange();
    return good;
}

bool EditorDocument::ApplyPrefab(flecs::entity entity, const std::string& change, std::string& error) {
    Impl& impl = *impl_;
    const std::string path = impl.PathOf(entity);
    BeginChange();
    std::string prefab;
    const std::string text = impl.scene->MakeAppliedPrefab(entity, change, prefab, error);
    bool good = !text.empty() && impl.WritePrefab(prefab, text, error);
    if (good) {
        // With the new prefab it is no change any more; the others made from it take it over.
        good = impl.scene->RevertToPrefab(impl.Find(path), change, error) && impl.ReadAgain(error);
    }
    ClearSelection();
    Select(impl.Find(path));
    EndChange();
    return good;
}

bool EditorDocument::RevertPrefab(flecs::entity entity, const std::string& change, std::string& error) {
    Impl& impl = *impl_;
    const std::string path = impl.PathOf(entity);
    BeginChange();
    const Snapshot before = impl.Take();
    const bool good = impl.scene->RevertToPrefab(entity, change, error);
    if (!good && impl.Text() != before.text) {
        impl.Restore(before);
    }
    ClearSelection();
    const flecs::entity there = impl.Find(path);
    if (there) {
        Select(there);
    }
    EndChange();
    return good;
}

void EditorDocument::UnpackPrefab(flecs::entity entity) {
    Impl& impl = *impl_;
    impl.Remember();
    impl.scene->UnpackPrefab(entity);
    impl.ForgetIfSame();
}

bool EditorDocument::RefreshPrefabs(std::string& error) {
    if (impl_->change_depth > 0) {
        error = "a change is going on";
        return false;
    }
    return impl_->ReadAgain(error);
}

const LandStrokes& EditorDocument::GetStrokes() const {
    return impl_->strokes;
}

void EditorDocument::AddStroke(const LandStroke& stroke) {
    impl_->Remember();
    impl_->strokes.push_back(std::make_shared<const LandStroke>(stroke));
    NameStrokes();
}

bool EditorDocument::RemoveStroke(int index) {
    if (index < 0 || static_cast<size_t>(index) >= impl_->strokes.size()) {
        return false;
    }
    impl_->Remember();
    impl_->strokes.erase(impl_->strokes.begin() + index);
    return true;
}

void EditorDocument::ClearStrokes() {
    impl_->Remember();
    impl_->strokes.clear();
    impl_->ForgetIfSame();
}

bool EditorDocument::SetStrokes(const std::string& text, std::string& error) {
    LandStrokes read;
    if (!ParseLandStrokes(text, read, error)) {
        return false;
    }
    impl_->Remember();
    impl_->strokes = read;
    NameStrokes();
    return true;
}

// The level names its strokes' file as soon as it has strokes.
void EditorDocument::NameStrokes() {
    if (impl_->level.strokes.empty() && !impl_->strokes.empty()) {
        impl_->level.strokes = impl_->path.empty() ? "untitled.strokes" : std::filesystem::path(impl_->path).filename().replace_extension(".strokes").string();
    }
}

int EditorDocument::AddObject(const LevelObject& object) {
    Impl& impl = *impl_;
    impl.Remember();
    impl.level.objects.push_back(object);
    SelectObject(static_cast<int>(impl.level.objects.size()) - 1);
    return static_cast<int>(impl.level.objects.size()) - 1;
}

void EditorDocument::SetObject(int index, const LevelObject& object) {
    Impl& impl = *impl_;
    if (index < 0 || static_cast<size_t>(index) >= impl.level.objects.size()) {
        return;
    }
    impl.Remember();
    impl.level.objects[static_cast<size_t>(index)] = object;
    impl.ForgetIfSame();
}

bool EditorDocument::SetTerrainSetting(const std::string& name, const std::string& value, std::string& error) {
    Impl& impl = *impl_;
    TerrainGeneratorSettings settings = impl.level.terrain;
    if (!SetTerrainGeneratorSetting(settings, name, value)) {
        error = "\"" + value + "\" is not a value of terrain." + name;
        return false;
    }
    impl.Remember();
    impl.level.terrain = settings;
    impl.ForgetIfSame();
    return true;
}

void EditorDocument::SetLandSource(LevelLandSource source) {
    Impl& impl = *impl_;
    impl.Remember();
    impl.level.land_source = source;
    impl.ForgetIfSame();
}

bool EditorDocument::SetLandSetting(const std::string& name, const std::string& values, std::string& error) {
    Impl& impl = *impl_;
    std::istringstream stream(values);
    std::vector<std::string> words;
    for (std::string word; stream >> word;) {
        words.push_back(word);
    }
    LevelLandHeights land = impl.level.land;
    if (!SetLevelLandSetting(land, name, words, error)) {
        return false;
    }
    impl.Remember();
    const bool other_water = land.water != impl.level.land.water;
    impl.level.land = land;
    if (other_water) {
        // Another file of shapes: what it holds (a name of a file not there yet: no lakes).
        impl.water = impl.saved_water = impl.ReadWaterFile();
    }
    impl.ForgetIfSame();
    return true;
}

const std::string& EditorDocument::GetWaterText() const {
    return impl_->water;
}

bool EditorDocument::SetWaterText(const std::string& text, std::string& error) {
    Impl& impl = *impl_;
    if (impl.is_prefab) {
        error = "a prefab has no land";
        return false;
    }
    if (impl.level.world.empty() || impl.level.land_source != LevelLandSource::Heights) {
        error = "lakes are drawn on land from heights (land.add, or land.source kind=heights)";
        return false;
    }
    std::vector<WaterShape> shapes;
    if (!text.empty() && !ParseWaterShapes(text, shapes, error)) {
        return false;
    }
    impl.Remember();
    if (impl.level.land.water.empty()) {
        // The level names its lakes' file as soon as it has lakes.
        impl.level.land.water = impl.path.empty() ? "untitled.water" : std::filesystem::path(impl.path).filename().replace_extension(".water").string();
        impl.saved_water = impl.ReadWaterFile();  // what is there, if anything: it is written over at the save
    }
    impl.water = text;
    impl.ForgetIfSame();
    return true;
}

bool EditorDocument::SetWaterSetting(const std::string& name, const std::string& values, std::string& error) {
    Impl& impl = *impl_;
    std::istringstream stream(values);
    std::vector<std::string> words;
    for (std::string word; stream >> word;) {
        words.push_back(word);
    }
    WaterMaterial water = impl.level.water;
    if (!SetWaterMaterialSetting(water, name, words)) {
        error = "\"" + values + "\" is not a value of water." + name;
        return false;
    }
    impl.Remember();
    impl.level.water = water;
    impl.ForgetIfSame();
    return true;
}

bool EditorDocument::SetWorldSettings(const std::string& world, double patch_size, float background_spacing, std::string& error) {
    Impl& impl = *impl_;
    Level changed = impl.level;
    changed.world = world;
    changed.world_patch_size = patch_size;
    changed.world_background_spacing = background_spacing;
    const bool bad_name = world.find_first_of(" \t#\\:") != std::string::npos || world.find("..") != std::string::npos ||
                          (!world.empty() && world.front() == '/');
    if (bad_name || !(patch_size > 0.0) || !(background_spacing > 0.0f)) {
        error = bad_name ? "a world's name has letters, digits, _ - . and / only" : "patch size and background spacing must be above zero";
        return false;
    }
    impl.Remember();
    impl.level = changed;
    impl.ForgetIfSame();
    return true;
}

void EditorDocument::SetWorldOrigin(const glm::dvec3& origin) {
    Impl& impl = *impl_;
    impl.Remember();
    if (!impl.level.start_at_lake) {
        impl.level.start_position += glm::dvec2(origin.x - impl.level.world_origin.x, origin.z - impl.level.world_origin.z);
    }
    impl.level.world_origin = origin;
    impl.ForgetIfSame();
}

void EditorDocument::SetPlayerStart(bool at_lake, const glm::dvec2& position, float turn_degrees) {
    Impl& impl = *impl_;
    impl.Remember();
    impl.level.start_at_lake = at_lake;
    impl.level.start_position = position;
    impl.level.start_turn_degrees = turn_degrees;
    impl.ForgetIfSame();
}

std::vector<GroundLayer> EditorDocument::GetGroundLayers() const {
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    std::string error;
    ReadLevelLand(impl_->level, layers, rules, error);
    return layers;
}

std::vector<PlantRule> EditorDocument::GetPlantRules() const {
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    std::string error;
    ReadLevelLand(impl_->level, layers, rules, error);
    return rules;
}

bool EditorDocument::SetGroundLayers(const std::vector<GroundLayer>& layers, std::string& error) {
    Impl& impl = *impl_;
    return impl.SetLandLines(layers, GetPlantRules(), error);
}

bool EditorDocument::SetPlantRules(const std::vector<PlantRule>& rules, std::string& error) {
    Impl& impl = *impl_;
    return impl.SetLandLines(GetGroundLayers(), rules, error);
}

void EditorDocument::SetLand(const LevelLand* land) {
    impl_->land = land;
    impl_->object_heights.clear();
}

void EditorDocument::BeginChange() {
    BeginChange(EditorStep{});
}

void EditorDocument::BeginChange(const EditorStep& step) {
    Impl& impl = *impl_;
    if (impl.change_depth++ == 0) {
        impl.undo.push_back(impl.Take());
        impl.undo.back().step = step;
        impl.kept_redo.clear();
        impl.kept_redo.swap(impl.redo);
    }
}

void EditorDocument::CancelChange() {
    Impl& impl = *impl_;
    if (impl.change_depth == 0) {
        return;
    }
    impl.change_depth = 0;
    const Snapshot before = impl.undo.back();
    impl.undo.pop_back();
    impl.redo.swap(impl.kept_redo);
    impl.kept_redo.clear();
    if (impl.Text() != before.text || impl.strokes != before.strokes || impl.water != before.water) {
        impl.Restore(before);
    }
}

void EditorDocument::LabelChange(const EditorStep& step) {
    if (impl_->change_depth > 0 && !impl_->undo.empty()) {
        impl_->undo.back().step = step;
    }
}

bool EditorDocument::IsChanging() const {
    return impl_->change_depth > 0;
}

void EditorDocument::EndChange() {
    Impl& impl = *impl_;
    if (impl.change_depth > 0 && --impl.change_depth == 0) {
        impl.ForgetIfSame();
        impl.kept_redo.clear();
    }
}

void EditorDocument::SetTransform(flecs::entity entity, const Transform& transform) {
    Impl& impl = *impl_;
    impl.Remember();
    entity.set<Transform>(transform);
    impl.ForgetIfSame();
}

bool EditorDocument::CanUndo() const {
    return !impl_->undo.empty();
}

bool EditorDocument::CanRedo() const {
    return !impl_->redo.empty();
}

bool EditorDocument::Undo() {
    return UndoSteps(CountUndoSeries());
}

bool EditorDocument::Redo() {
    return RedoSteps(CountRedoSeries());
}

std::vector<EditorStep> EditorDocument::GetHistory() const {
    std::vector<EditorStep> steps;
    for (const Snapshot& snapshot : impl_->undo) {
        steps.push_back(snapshot.step);
    }
    return steps;
}

std::vector<EditorStep> EditorDocument::GetRedoHistory() const {
    std::vector<EditorStep> steps;
    for (auto snapshot = impl_->redo.rbegin(); snapshot != impl_->redo.rend(); ++snapshot) {
        steps.push_back(snapshot->step);
    }
    return steps;
}

namespace {

// How many at the end of the list belong to the last one's series.
int CountSeries(const std::vector<Snapshot>& steps) {
    if (steps.empty()) {
        return 0;
    }
    const std::string& series = steps.back().step.series;
    int count = 1;
    while (!series.empty() && static_cast<size_t>(count) < steps.size() && steps[steps.size() - 1 - static_cast<size_t>(count)].step.series == series) {
        ++count;
    }
    return count;
}

} // namespace

int EditorDocument::CountUndoSeries() const {
    return CountSeries(impl_->undo);
}

int EditorDocument::CountRedoSeries() const {
    return CountSeries(impl_->redo);
}

// A snapshot in `undo` is the level before its step, one in `redo` the level after it; so a step that
// moves over takes the level on its other side.
bool EditorDocument::UndoSteps(int count) {
    Impl& impl = *impl_;
    if (count <= 0 || static_cast<size_t>(count) > impl.undo.size() || impl.change_depth > 0) {
        return false;
    }
    Snapshot after = impl.Take();
    for (int i = 0; i < count; ++i) {
        Snapshot before = std::move(impl.undo.back());
        impl.undo.pop_back();
        after.step = before.step;
        impl.redo.push_back(std::move(after));
        after = std::move(before);
    }
    impl.Restore(after);
    return true;
}

bool EditorDocument::RedoSteps(int count) {
    Impl& impl = *impl_;
    if (count <= 0 || static_cast<size_t>(count) > impl.redo.size() || impl.change_depth > 0) {
        return false;
    }
    Snapshot before = impl.Take();
    for (int i = 0; i < count; ++i) {
        Snapshot after = std::move(impl.redo.back());
        impl.redo.pop_back();
        before.step = after.step;
        impl.undo.push_back(std::move(before));
        before = std::move(after);
    }
    impl.Restore(before);
    return true;
}

WorldTransform EditorDocument::GetWorldTransform(flecs::entity entity) const {
    return impl_->WorldOf(entity);
}

void EditorDocument::UpdateWorldTransforms() {
    Impl& impl = *impl_;
    for (const flecs::entity entity : impl.scene->ListEntities(true)) {
        entity.set<WorldTransform>(impl.WorldOf(entity));
    }
}

Transform EditorDocument::GetObjectTransform(int index) const {
    Impl& impl = *impl_;
    const LevelObject& object = impl.level.objects[static_cast<size_t>(index)];
    double height = 0.0;
    if (impl.land != nullptr) {
        impl.object_heights.resize(impl.level.objects.size());
        Impl::ObjectHeight& kept = impl.object_heights[static_cast<size_t>(index)];
        const LoadedModel* model = impl.services.assets != nullptr ? impl.services.assets->FindModel(object.asset) : nullptr;
        if (!kept.known || kept.model != model || kept.object.asset != object.asset || kept.object.position != object.position ||
            kept.object.turn_degrees != object.turn_degrees || kept.object.scale != object.scale) {
            const glm::vec3 low = model != nullptr ? model->model.bounds_min : glm::vec3(0.0f);
            const glm::vec3 high = model != nullptr ? model->model.bounds_max : glm::vec3(0.0f);
            kept = {object, model, FindFootprintHeight(*impl.land, object, low, high), true};
        }
        height = kept.height;
    }
    return Transform(glm::dvec3(object.position.x, height, object.position.y),
                     glm::angleAxis(glm::radians(object.turn_degrees), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(object.scale));
}

bool EditorDocument::GetDrawnBounds(flecs::entity entity, glm::vec3& low, glm::vec3& high) const {
    const LoadedModel* model = entity.has<ModelRenderer>() ? impl_->scene->GetModel(entity) : nullptr;
    if (model != nullptr) {
        low = model->model.bounds_min;
        high = model->model.bounds_max;
        return true;
    }
    if (const ShapeRenderer* shape = entity.try_get<ShapeRenderer>()) {
        high = shape->shape != BasicShape::Plane ? glm::vec3(0.5f) : glm::vec3(0.5f, 0.01f, 0.5f);
        low = -high;
        return true;
    }
    return false;
}

bool EditorDocument::GetWorldBounds(flecs::entity entity, glm::dvec3& low, glm::dvec3& high) const {
    bool drawn = false;
    low = glm::dvec3(std::numeric_limits<double>::max());
    high = -low;
    const std::function<void(flecs::entity)> add = [&](flecs::entity one) {
        glm::vec3 box_low;
        glm::vec3 box_high;
        if (GetDrawnBounds(one, box_low, box_high)) {
            drawn = true;
            const WorldTransform place = impl_->WorldOf(one);
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 local((corner & 1) ? box_high.x : box_low.x, (corner & 2) ? box_high.y : box_low.y, (corner & 4) ? box_high.z : box_low.z);
                const glm::dvec3 at = place.position + glm::dvec3(place.rotation * (place.scale * local));
                low = glm::min(low, at);
                high = glm::max(high, at);
            }
        }
        // Also what its prefab made.
        one.children([&](flecs::entity child) {
            if (child.has<SceneEntity>() || child.has<FromPrefab>()) {
                add(child);
            }
        });
    };
    add(entity);
    if (!drawn) {
        low = high = impl_->WorldOf(entity).position;
    }
    return drawn;
}

double EditorDocument::GetGroundHeight(double x, double z) const {
    return impl_->land != nullptr ? impl_->land->GetHeight(x, z) : 0.0;
}

double EditorDocument::FindSurface(const glm::dvec3& place, const std::vector<flecs::entity>& without) const {
    Impl& impl = *impl_;
    double height = impl.land != nullptr ? impl.land->GetHeight(place.x, place.z) : 0.0;
    EditorRay ray;
    ray.origin = place + glm::dvec3(0.0, 1.0e-3, 0.0);
    ray.direction = glm::vec3(0.0f, -1.0f, 0.0f);
    for (const flecs::entity entity : impl.scene->ListEntities(true)) {
        bool left_out = false;
        for (flecs::entity up = entity; up && !left_out; up = up.parent()) {
            left_out = std::find(without.begin(), without.end(), up) != without.end();
        }
        glm::vec3 low;
        glm::vec3 high;
        if (left_out || !GetDrawnBounds(entity, low, high)) {
            continue;
        }
        const WorldTransform at = impl.WorldOf(entity);
        // From inside a box nothing of it is under the place.
        const double distance = HitBox(ray, at.position, at.rotation, at.scale, low, high);
        if (distance > 0.0) {
            height = std::max(height, ray.origin.y - distance);
        }
    }
    return height;
}

} // namespace poligon
