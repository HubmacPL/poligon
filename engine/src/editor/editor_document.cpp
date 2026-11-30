#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <limits>
#include <sstream>

#include "poligon/assets/assets.h"
#include "poligon/editor/commands.h"
#include "poligon/editor/editor.h"
#include "poligon/scene/scene_level.h"
#include "poligon/world/level_land.h"
#include "poligon/world/water.h"

namespace poligon {

namespace {

// One step back: the whole document as its text, and what was selected.
struct Snapshot {
    std::string text;
    std::vector<int> selected_entities;  // indices in Scene::ListEntities; the last is the one shown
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
    std::function<void(Scene&)> register_components;
    std::vector<std::string> level_words;
    std::unique_ptr<flecs::world> world;
    std::unique_ptr<Scene> scene;
    Level level;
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

    std::string Text() const { return WriteSceneLevel(*scene, level); }

    Snapshot Take() const {
        Snapshot snapshot;
        snapshot.text = Text();
        if (selection.entity) {
            const std::vector<flecs::entity> list = scene->ListEntities();
            std::vector<flecs::entity> selected = more;
            selected.push_back(selection.entity);
            for (const flecs::entity entity : selected) {
                const auto found = std::find(list.begin(), list.end(), entity);
                if (found != list.end()) {
                    snapshot.selected_entities.push_back(static_cast<int>(found - list.begin()));
                }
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
        if (change_depth == 0 && !undo.empty() && undo.back().text == Text()) {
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

    bool Load(const std::string& text, std::string& error, std::vector<std::string>* left_out = nullptr) {
        RemoveEntities();
        selection = EditorSelection{};
        more.clear();
        level = Level();
        return ParseSceneLevel(text, *scene, level, error, level_words, left_out);
    }

    void MakeScene() {
        world = std::make_unique<flecs::world>();
        RegisterEngineTypes(*world);
        scene = std::make_unique<Scene>(*world, services);
        scene->SetPrefabSource(prefabs);
        if (register_components) {
            register_components(*scene);
        }
    }

    // A step made with older code of the game may hold what the code of now does not know.
    void Restore(const Snapshot& snapshot, std::vector<std::string>* named = nullptr) {
        std::string error;
        std::vector<std::string> left_out;
        Load(snapshot.text, error, named != nullptr ? named : &left_out);
        const std::vector<flecs::entity> list = scene->ListEntities();
        for (const int index : snapshot.selected_entities) {
            if (static_cast<size_t>(index) < list.size()) {
                if (selection.entity) {
                    more.push_back(selection.entity);
                }
                selection.entity = list[static_cast<size_t>(index)];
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
    impl_->file_text = impl_->source_text;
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
    const std::string text = GetText();
    std::ofstream file(path, std::ios::binary);
    file << text;
    file.flush();
    if (!file) {
        error = "cannot write " + path;
        return false;
    }
    impl.path = path;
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
    return impl_->Text() != impl_->saved_text;
}

Scene& EditorDocument::GetScene() {
    return *impl_->scene;
}

flecs::world& EditorDocument::GetWorld() {
    return *impl_->world;
}

Level& EditorDocument::GetLevel() {
    return impl_->level;
}

flecs::entity EditorDocument::FindEntity(const std::string& path) const {
    const Impl& impl = *impl_;
    std::vector<flecs::entity> siblings = impl.scene->GetRoots();
    flecs::entity found;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t slash = std::min(path.find('/', start), path.size());
        const std::string part = path.substr(start, slash - start);
        found = flecs::entity();
        int unnamed = 0;
        for (const flecs::entity entity : siblings) {
            const std::string name = entity.name().c_str();
            if (name.empty() ? part == "#" + std::to_string(unnamed++) : part == name) {
                found = entity;
                break;
            }
        }
        if (!found || slash == path.size()) {
            return found;
        }
        siblings = impl.scene->GetChildren(found);
        start = slash + 1;
    }
    return flecs::entity();
}

std::string EditorDocument::GetEntityPath(flecs::entity entity) const {
    const Impl& impl = *impl_;
    if (!entity || !entity.is_alive()) {
        return std::string();
    }
    const flecs::entity parent = entity.parent();
    const bool has_parent = parent && parent.has<SceneEntity>();
    std::string name = entity.name().c_str();
    if (name.empty()) {
        int unnamed = 0;
        for (const flecs::entity sibling : has_parent ? impl.scene->GetChildren(parent) : impl.scene->GetRoots()) {
            if (sibling == entity) {
                break;
            }
            unnamed += sibling.name().length() == 0 ? 1 : 0;
        }
        name = "#" + std::to_string(unnamed);
    }
    return has_parent ? GetEntityPath(parent) + "/" + name : name;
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
        for (const flecs::entity entity : impl_->scene->ListEntities()) {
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
    for (const flecs::entity entity : impl.scene->ListEntities()) {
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
    if (impl.Text() != before.text) {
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
    for (const flecs::entity entity : impl.scene->ListEntities()) {
        entity.set<WorldTransform>(impl.WorldOf(entity));
    }
    impl.world->each([&impl](flecs::entity entity, const FromPrefab&) { entity.set<WorldTransform>(impl.WorldOf(entity)); });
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
        high = shape->shape == BasicShape::Cube ? glm::vec3(0.5f) : glm::vec3(0.5f, 0.01f, 0.5f);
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
    for (const flecs::entity entity : impl.scene->ListEntities()) {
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
