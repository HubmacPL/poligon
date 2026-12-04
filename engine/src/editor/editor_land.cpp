// The editor's land: shown, changed in a window, built again.
#include "editor_land.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include <imgui.h>

#include "poligon/render/renderer.h"
#include "poligon/scene/scene.h"
#include "poligon/world/land_import.h"
#include "poligon/world/water.h"

namespace poligon {

namespace {

const char* const kProceduralKinds[] = {"procedural/reed",        "procedural/cattail",      "procedural/water_lily",
                                        "procedural/short_grass", "procedural/meadow_grass", "procedural/flowers"};

bool IsSet(const TerrainRange& range) {
    return range.low > -1.0e29f || range.high < 1.0e29f;
}

// A condition's first values when it is switched on.
TerrainRange FirstRange(const std::string& word) {
    if (word == "slope") {
        return {0.0f, 30.0f, 4.0f};
    }
    if (word == "height") {
        return {0.0f, 100.0f, 5.0f};
    }
    if (word == "flow") {
        return {3.0f, 8.0f, 0.5f};
    }
    if (word == "water_distance") {
        return {5.0f, 1000000.0f, 3.0f};
    }
    if (word == "water_depth") {
        return {0.0f, 0.0f, 0.01f};
    }
    return {0.0f, 1.0f, 0.1f};
}

std::string JoinLines(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}

// Widgets that begin a step to undo when they are taken hold of, and say whether the value changed.
struct Widgets {
    EditorCommands& commands;
    // The named maps of the land shown, which rules can ask for.
    std::vector<std::string> map_names;

    bool Done(bool changed) const {
        if (ImGui::IsItemActivated() || changed) {
            commands.BeginLive();
        }
        return changed;
    }
    bool Number(const char* label, float& value, float speed, float low, float high, const char* format = "%.4g") const {
        return Done(ImGui::DragFloat(label, &value, speed, low, high, format, ImGuiSliderFlags_AlwaysClamp));
    }
    bool Tick(const char* label, bool& value) const { return Done(ImGui::Checkbox(label, &value)); }  // command: plants.set_rules
    bool Choice(const char* label, std::string& value, const std::vector<std::string>& choices) const {
        bool changed = false;
        if (ImGui::BeginCombo(label, value.c_str())) {
            for (const std::string& choice : choices) {
                if (ImGui::Selectable(choice.c_str(), choice == value) && choice != value) {  // command: ground.set_layers, plants.set_rules
                    value = choice;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        if (changed) {
            commands.BeginLive();
        }
        return changed;
    }
    bool Conditions(MapConditions& conditions) const {
        bool changed = false;
        for (const std::string& word : GetMapConditionWords()) {
            TerrainRange& range = *FindMapCondition(conditions, word);
            bool set = IsSet(range);
            ImGui::PushID(word.c_str());
            if (Done(ImGui::Checkbox("##on", &set))) {  // command: ground.set_layers, plants.set_rules
                range = set ? FirstRange(word) : TerrainRange{};
                changed = true;
            }
            ImGui::SameLine();
            if (set) {
                if (Done(ImGui::DragFloat3(word.c_str(), &range.low, 0.05f, 0.0f, 0.0f, "%.4g"))) {
                    range.high = std::max(range.high, range.low);
                    range.fade = std::max(range.fade, 0.0f);
                    changed = true;
                }
            } else {
                ImGui::TextDisabled("%s: any", word.c_str());
            }
            ImGui::PopID();
        }
        // Conditions on named maps (an import's): each with its range, away, or a new one.
        for (size_t i = 0; i < conditions.named.size(); ++i) {
            NamedMapCondition& condition = conditions.named[i];
            ImGui::PushID(static_cast<int>(1000 + i));
            if (Done(ImGui::DragFloat3(("map " + condition.map).c_str(), &condition.range.low, 0.01f, 0.0f, 0.0f, "%.4g"))) {
                condition.range.high = std::max(condition.range.high, condition.range.low);
                condition.range.fade = std::max(condition.range.fade, 0.0f);
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("away")) {  // command: ground.set_layers, plants.set_rules
                conditions.named.erase(conditions.named.begin() + static_cast<std::ptrdiff_t>(i));
                changed = true;
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        for (const std::string& name : map_names) {
            const bool there = std::any_of(conditions.named.begin(), conditions.named.end(), [&](const NamedMapCondition& c) { return c.map == name; });
            if (!there && FindMapCondition(conditions, name) == nullptr) {
                ImGui::PushID(name.c_str());
                if (ImGui::SmallButton(("+ map " + name).c_str())) {  // command: ground.set_layers, plants.set_rules
                    conditions.named.push_back({name, {0.5f, 1.0f, 0.1f}});
                    changed = true;
                }
                ImGui::SameLine();
                ImGui::PopID();
            }
        }
        if (!map_names.empty()) {
            ImGui::NewLine();
        }
        return changed;
    }
    bool Patches(float& size, float& cover) const {
        bool changed = Number("patch size (0 = even)", size, 0.5f, 0.0f, 10000.0f);
        changed |= size > 0.0f && Number("share covered", cover, 0.005f, 0.0f, 1.0f);
        return changed;
    }
};

// A seed no other rule has.
int NextSeed(const std::vector<PlantRule>& rules) {
    int seed = 1;
    for (const PlantRule& rule : rules) {
        seed = std::max(seed, rule.seed + 7);
    }
    return seed;
}

// Buttons that move, copy and remove one of a list; true when the list changed.
template <typename T>
bool ListButtons(std::vector<T>& list, size_t i) {
    // Each makes a new list, which ground.set_layers or plants.set_rules puts in place of the old one.
    bool changed = false;
    if (ImGui::SmallButton("up") && i > 0) {  // command: ground.set_layers, plants.set_rules
        std::swap(list[i], list[i - 1]);
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("down") && i + 1 < list.size()) {  // command: ground.set_layers, plants.set_rules
        std::swap(list[i], list[i + 1]);
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("copy")) {  // command: ground.set_layers, plants.set_rules
        list.insert(list.begin() + static_cast<std::ptrdiff_t>(i), T(list[i]));
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("remove")) {  // command: ground.set_layers, plants.set_rules
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        changed = true;
    }
    return changed;
}

// Everything the cooked land and what is opened with it depend on (not the plants, not the water's look, not the
// lakes of a land from heights: MakeWaterKey).
std::string MakeLandKey(const Level& level) {
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    std::string error;
    ReadLevelLand(level, layers, rules, error);
    std::string key = level.world + " " + std::to_string(level.world_patch_size) + " " + std::to_string(level.world_background_spacing) + "\n";
    if (level.land_source == LevelLandSource::Heights) {
        key += "heights\n";
        for (const auto& [name, value] : GetLevelLandSettings(level.land)) {
            if (name.rfind("water", 0) != 0) {
                key += name + " " + value + "\n";
            }
        }
    } else {
        for (const auto& [name, value] : GetTerrainGeneratorSettings(level.terrain)) {
            key += name + " " + value + "\n";
        }
        // The land's color belongs to a generated land too.
        for (const auto& [name, value] : GetLevelLandSettings(level.land)) {
            if (name.rfind("color", 0) == 0) {
                key += name + " " + value + "\n";
            }
        }
    }
    for (const std::string& line : WriteGroundLayers(layers)) {
        key += line + "\n";
    }
    return key;
}

// The most height points of a land that is built again by itself when its lakes or strokes change (2 x 2 km at 1 m).
constexpr double kQuickBuildPoints = 2049.0 * 2049.0;

// What the plants depend on besides the land: the rules, and the start their areas lie around.
std::string MakePlantKey(const Level& level) {
    std::vector<GroundLayer> layers;
    std::vector<PlantRule> rules;
    std::string error;
    ReadLevelLand(level, layers, rules, error);
    std::string key = std::to_string(level.start_at_lake) + " " + std::to_string(level.start_position.x) + " " +
                      std::to_string(level.start_position.y) + " " + std::to_string(level.start_turn_degrees) + "\n";
    for (const std::string& line : WritePlantRules(rules)) {
        key += line + "\n";
    }
    return key;
}

std::string FormatWidth(float value) {
    char text[40];
    std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(value));
    return text;
}

// A text field that gives its value when Enter is pressed or the field is left.
bool TextField(const char* label, std::string& value) {
    char buffer[128];
    std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
    ImGui::InputText(label, buffer, sizeof(buffer));
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        value = buffer;
        return true;
    }
    return false;
}

} // namespace

EditorLand::EditorLand(const CommandUi& ui, Renderer& renderer, AssetLibrary* assets, const std::string& folder, bool synchronous)
    : ui_(ui), document_(ui.GetCommands().GetDocument()), renderer_(renderer), assets_(assets), folder_(folder), synchronous_(synchronous) {
    brush_.strength = kRaisePerSecond;
}

EditorLand::~EditorLand() {
    stop_ = true;
    if (worker_.joinable()) {
        std::printf("editor: waiting for the land that is being built\n");
        std::fflush(stdout);
        worker_.join();
    }
    Close();
}

void EditorLand::SetAssetNames(const std::vector<std::string>& models, const std::vector<std::string>& ground_textures) {
    models_ = models;
    models_.insert(models_.end(), std::begin(kProceduralKinds), std::end(kProceduralKinds));
    ground_textures_ = ground_textures;
}

std::string EditorLand::TakeMessage() {
    std::string taken;
    taken.swap(message_);
    return taken;
}

void EditorLand::Close() {
    document_.SetLand(nullptr);
    land_.reset();
    land_key_.clear();
    water_key_.clear();
    plant_key_.clear();
}

// The water of a land from heights lies on its strokes: the lakes' text and the strokes that change heights (by
// what they are: a stroke is never changed, only put in place of another).
std::string EditorLand::MakeWaterKey() const {
    const Level& level = document_.GetLevel();
    if (level.land_source != LevelLandSource::Heights || (level.land.water.empty() && level.land.water_mask.empty())) {
        return std::string();
    }
    std::string key;
    for (const auto& [name, value] : GetLevelLandSettings(level.land)) {
        if (name.rfind("water", 0) == 0) {
            key += name + " " + value + "\n";
        }
    }
    key += document_.GetWaterText() + "\n";
    // Only strokes that can reach the water: painting far from it builds nothing again.
    std::vector<WaterShape> shapes;
    std::string error;
    if (!document_.GetWaterText().empty()) {
        ParseWaterShapes(document_.GetWaterText(), shapes, error);
    }
    char text[32];
    for (const std::shared_ptr<const LandStroke>& stroke : FindWaterStrokes(shapes, !level.land.water_mask.empty(), document_.GetStrokes())) {
        std::snprintf(text, sizeof(text), "%p ", static_cast<const void*>(stroke.get()));
        key += text;
    }
    return key;
}

// Opens the land of `level`, which is the document's as it was when asked.
void EditorLand::Open(const Level& level, bool cook) {
    Close();
    LevelLandSettings settings;
    settings.folder = folder_;
    settings.cook = cook;
    settings.cooker = &CookLevelLand;
    settings.synchronous = synchronous_;
    settings.strokes = document_.GetStrokes();
    auto land = std::make_unique<LevelLand>();
    std::string error;
    if (!land->Open({&renderer_, assets_, nullptr}, level, settings, error)) {
        message_ = "land: " + error;
        return;
    }
    land_ = std::move(land);
    shown_folder_ = folder_;
    shown_level_ = level;
    land_key_ = MakeLandKey(level);
    water_key_ = MakeWaterKey();
    plant_key_ = MakePlantKey(level);
    document_.SetLand(land_.get());
    shown_strokes_ = settings.strokes;
    shown_live_ = false;
    message_ = "land: shown";
    if (!land_->GetWarnings().empty()) {
        message_ = "land: " + land_->GetWarnings()[0];
        if (land_->GetWarnings().size() > 1) {
            message_ += " (and " + std::to_string(land_->GetWarnings().size() - 1) + " more)";
        }
    }
}

bool EditorLand::Suspend() {
    if (build_ != Build::None) {
        return false;
    }
    Close();
    suspended_ = true;
    return true;
}

void EditorLand::Resume() {
    if (suspended_) {
        suspended_ = false;
        LevelChanged();
        message_.clear();  // it is as it was
    }
}

void EditorLand::LevelChanged() {
    if (suspended_) {
        return;  // Resume does it
    }
    if (build_ != Build::None) {
        return;  // opened when the build ends
    }
    Close();
    const Level& level = document_.GetLevel();
    if (level.world.empty()) {
        return;
    }
    if (!folder_.empty() && !synchronous_ && !IsLevelLandCooked(level, folder_)) {
        message_ = "land: not built with these settings (Land window, Build)";
        return;
    }
    Open(level, synchronous_);
}

void EditorLand::LevelReloaded() {
    const Level& level = document_.GetLevel();
    if (suspended_ || build_ != Build::None || level.world.empty() || (land_ && MakeLandKey(level) == land_key_)) {
        return;  // the same land, or none: Update sees to it
    }
    if (folder_.empty() || IsLevelLandCooked(level, folder_)) {
        Open(level, false);
    } else {
        message_ = "land: not built with these settings (Land window, Build)";
    }
}

bool EditorLand::TakeAdded() {
    const bool added = added_;
    added_ = false;
    return added;
}

// A first land for a level without one: 1 x 1 km of hills with a hollow, grass and flowers, built at
// once. One step to undo; everything can be changed afterwards.
void EditorLand::AddLand(CommandResult& result, bool generated) {
    if (suspended_) {
        result.Fail("a game runs in the editor: stop it first", {"play.stop"});
        return;
    }
    if (folder_.empty()) {
        result.Fail("there is nowhere to put the land: open a project, or start the editor with --land FOLDER");
        return;
    }
    if (!document_.GetLevel().world.empty()) {
        result.Fail("the level has a land already (" + document_.GetLevel().world + ")");
        return;
    }
    if (build_ != Build::None) {
        result.Fail("a land is being built");
        return;
    }
    std::string name = std::filesystem::path(document_.GetPath()).stem().string();
    for (char& c : name) {
        const bool good = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        c = good ? c : '_';
    }
    if (name.empty()) {
        result.Fail("save the level first (level.save_as): its land is named after it");
        return;
    }
    std::string error;
    bool good = document_.SetWorldSettings(name, 256.0, 32.0f, error);
    if (generated) {
        const std::pair<const char*, const char*> settings[] = {
            {"size", "1024"},         {"relief", "40"},          {"initial_relief", "25"}, {"initial_hill_size", "400"},
            {"basin_count", "1"},     {"basin_radius", "150"},   {"basin_sinking", "0.8"}, {"erosion_steps", "60"}};
        for (const auto& [setting, value] : settings) {
            good = good && document_.SetTerrainSetting(setting, value, error);
        }
        document_.SetLandSource(LevelLandSource::Generator);
    } else {
        // The simplest land: flat, for brushes or an imported height map.
        good = good && document_.SetLandSetting("size", "1024", error);
        document_.SetLandSource(LevelLandSource::Heights);
    }
    // Its middle at 0 0, under what is there already; land.settle finds the height once it is built.
    document_.SetWorldOrigin(glm::dvec3(-512.0, 0.0, -512.0));
    document_.SetPlayerStart(false, glm::dvec2(0.0), 0.0f);
    if (good && document_.GetPlantRules().empty()) {
        PlantRule grass;
        grass.is_cover = true;
        grass.kind = "procedural/short_grass";
        grass.density = 6.0f;
        grass.conditions.water_depth = {0.0f, 0.0f, 0.01f};
        grass.align_to_ground = true;
        PlantRule flowers = grass;
        flowers.kind = "procedural/flowers";
        flowers.density = 0.1f;
        flowers.align_to_ground = false;
        flowers.seed = 8;
        grass.seed = 1;
        good = document_.SetPlantRules({grass, flowers}, error);
    }
    if (!good) {
        result.Fail(error);
        return;
    }
    // The ground box of a new project's level (poligon new): the land takes its place, which it would flicker against.
    std::string removed;
    for (const flecs::entity root : document_.GetScene().GetRoots()) {
        const ShapeRenderer* shape = root.try_get<ShapeRenderer>();
        const Transform* place = root.try_get<Transform>();
        bool has_children = false;
        root.children([&has_children](flecs::entity) { has_children = true; });
        if (std::string(root.name().c_str()) == "ground" && shape != nullptr && shape->shape == BasicShape::Cube && place != nullptr && place->scale.x >= 20.0f &&
            place->scale.z >= 20.0f && place->scale.y <= 2.0f && root.has<RigidBody>() && root.has<Collider>() && !has_children) {
            document_.Select(root);
            document_.DeleteSelection();
            removed = " (the ground box taken away: the land is the ground now)";
            break;
        }
    }
    adding_ = true;
    StartBuild(result);
    adding_ = adding_ && result.ok;
    result.message += removed;
}

void EditorLand::StartBuild(CommandResult& result, bool quick) {
    if (suspended_) {
        result.Fail("a game runs in the editor: stop it first", {"play.stop"});
        return;
    }
    std::string error;
    if (folder_.empty()) {
        result.Fail("there is nowhere to put the land: open a project, or start the editor with --land FOLDER");
        return;
    }
    if (build_ != Build::None) {
        result.Fail("a land is being built");
        return;
    }
    if (document_.GetLevel().world.empty()) {
        result.Fail("the level has no land (land.add)");
        return;
    }
    if (!CheckLevelLand(document_.GetLevel(), error)) {
        result.Fail(error);
        return;
    }
    build_level_ = document_.GetLevel();
    build_water_key_ = MakeWaterKey();
    if (synchronous_) {
        Close();
        bool cooked = false;
        if (!GenerateLevelTerrain(build_level_, folder_, error) || !CookLevelLand(build_level_, folder_, cooked, error)) {
            result.Fail(error);
            return;
        }
        Open(build_level_, false);
        if (adding_ && land_) {
            SettleEntities();
        }
        adding_ = false;
        result.message = "built";
        return;
    }
    if (quick && land_) {
        // The land shown stays until the new one is loaded beside it.
        const std::string a = (std::filesystem::path(folder_) / ".quick_a").string();
        quick_folder_ = shown_folder_ == a ? (std::filesystem::path(folder_) / ".quick_b").string() : a;
        std::error_code ec;
        std::filesystem::create_directories(quick_folder_, ec);
        build_ = Build::Quick;
        worker_done_ = false;
        stop_ = false;
        worker_ = std::thread([this] {
            bool cooked = false;
            worker_ok_ = CookLevelLand(build_level_, quick_folder_, cooked, worker_error_);
            worker_done_ = true;
        });
        result.message = "building (land.status says when it is done)";
        return;
    }
    build_ = Build::Generating;
    RunBuildStep();
    result.message = "building (land.status says when it is done)";
}

void EditorLand::ShowOrigin() {
    if (!land_ || shown_level_.world_origin == document_.GetLevel().world_origin) {
        return;
    }
    Level level = shown_level_;  // what it was built with: only its place is another
    level.world_origin = document_.GetLevel().world_origin;
    level.start_at_lake = document_.GetLevel().start_at_lake;
    level.start_position = document_.GetLevel().start_position;
    level.start_turn_degrees = document_.GetLevel().start_turn_degrees;
    const std::string water_key = water_key_;  // what it was built with
    Open(level, false);
    water_key_ = water_key;
    if (land_) {
        message_.clear();
    }
}

// The land lowered by its highest under any of the entities: nothing is then in the ground, though on a slope
// some stand above it (entity.drop).
void EditorLand::SettleEntities() {
    if (!land_) {
        return;
    }
    const std::vector<flecs::entity> roots = document_.GetScene().GetRoots();
    double height = -1.0e30;
    for (const flecs::entity root : roots) {
        glm::dvec3 low;
        glm::dvec3 high;
        document_.GetWorldBounds(root, low, high);
        for (int i = 0; i < 9; ++i) {
            const double x = low.x + (high.x - low.x) * 0.5 * (i % 3);
            const double z = low.z + (high.z - low.z) * 0.5 * (i / 3);
            height = std::max(height, land_->GetHeight(x, z));
        }
    }
    if (!roots.empty()) {
        document_.SetWorldOrigin(document_.GetLevel().world_origin - glm::dvec3(0.0, height, 0.0));
        ShowOrigin();
    }
}

std::string EditorLand::GetStatus() const {
    const Level& level = document_.GetLevel();
    if (build_ != Build::None) {
        return build_ == Build::Generating ? "generating" : "cooking";
    }
    if (level.world.empty()) {
        return "none";
    }
    if (!land_) {
        return "not built";
    }
    return MakeLandKey(level) == land_key_ && MakeWaterKey() == water_key_ ? "shown" : "changed";
}

// The slow part first, with the old land still shown; then the land goes, its files are cooked again.
void EditorLand::RunBuildStep() {
    worker_done_ = false;
    stop_ = false;
    worker_ = std::thread([this, step = build_] {
        bool cooked = false;
        worker_ok_ = step == Build::Generating ? GenerateLevelTerrain(build_level_, folder_, worker_error_, &stop_)
                                               : CookLevelLand(build_level_, folder_, cooked, worker_error_);
        worker_done_ = true;
    });
}

// A quick build cooked: the new land opened beside the shown one, made ready while the old is drawn, then put in its
// place in one frame; its files are then copied to the land's folder, where the game and the next opening read them.
void EditorLand::FinishQuickBuild(const glm::dvec3& camera_position, const GraphicsQuality& quality) {
    if (worker_done_) {
        worker_.join();
        worker_done_ = false;
        if (!worker_ok_) {
            message_ = "land: " + worker_error_;
            build_ = Build::None;
            water_key_ = build_water_key_;  // not again and again
            return;
        }
        LevelLandSettings settings;
        settings.folder = quick_folder_;
        settings.cook = false;
        settings.strokes = document_.GetStrokes();
        next_strokes_ = settings.strokes;
        next_ = std::make_unique<LevelLand>();
        std::string error;
        if (!next_->Open({&renderer_, assets_, nullptr}, build_level_, settings, error)) {
            message_ = "land: " + error;
            next_.reset();
            build_ = Build::None;
            water_key_ = build_water_key_;
            return;
        }
    }
    if (!next_) {
        return;
    }
    next_->SetWater(document_.GetLevel().water);
    next_->Update(camera_position, quality);
    if (next_->IsLoading()) {
        return;
    }
    Close();
    land_ = std::move(next_);
    shown_folder_ = quick_folder_;
    land_key_ = MakeLandKey(build_level_);
    water_key_ = build_water_key_;
    plant_key_ = MakePlantKey(build_level_);
    shown_level_.held_files = build_level_.held_files;
    document_.SetLand(land_.get());
    shown_strokes_ = next_strokes_;
    shown_live_ = false;
    build_ = Build::None;
    // All of it: the world file and its patches' folder (copying the world file alone left the land's folder with new
    // water over old heights, read by the next opening and by Play).
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(quick_folder_, ec)) {
        const std::filesystem::path target = std::filesystem::path(folder_) / entry.path().filename();
        if (entry.is_regular_file(ec)) {
            std::filesystem::copy_file(entry.path(), target, std::filesystem::copy_options::overwrite_existing, ec);
        } else if (entry.is_directory(ec)) {
            std::filesystem::copy(entry.path(), target, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
        }
    }
}

void EditorLand::Update(const glm::dvec3& camera_position, const GraphicsQuality& quality, bool editing) {
    if (build_ == Build::Quick) {
        FinishQuickBuild(camera_position, quality);
    }
    if (build_ != Build::None && build_ != Build::Quick && worker_done_) {
        worker_.join();
        if (!worker_ok_) {
            message_ = stop_ ? std::string("land: stopped") : "land: " + worker_error_;
            build_ = Build::None;
            adding_ = false;
            if (!land_) {
                LevelChanged();
            }
        } else if (build_ == Build::Generating) {
            Close();
            build_ = Build::Cooking;
            RunBuildStep();
        } else {
            build_ = Build::None;
            Open(build_level_, false);  // the document may have gone on since
            water_key_ = build_water_key_;
            added_ = adding_ && land_;
            adding_ = false;
        }
    }
    if (!land_) {
        return;
    }
    if (document_.GetLevel().world.empty() && build_ == Build::None) {
        Close();
        return;
    }
    if (!editing && build_ == Build::None) {
        ShowOrigin();
        if (!land_) {
            return;
        }
    }
    land_->SetWater(document_.GetLevel().water);
    ShowStrokes();
    // A small land from heights whose lakes or strokes changed is built again at once (in a window): its water lies
    // on them. Not while a stroke is painted or a lake's point is dragged.
    if (!synchronous_ && build_ == Build::None && !painting_ && !held_ && !document_.IsChanging() && MakeWaterKey() != water_key_ &&
        MakeLandKey(document_.GetLevel()) == land_key_) {
        const LandInfo& info = land_->GetInfo();
        const double points = (static_cast<double>(info.size_x / info.spacing) + 1.0) * (static_cast<double>(info.size_z / info.spacing) + 1.0);
        if (points <= kQuickBuildPoints) {
            CommandResult result;
            StartBuild(result, true);
            if (!result.ok) {
                message_ = "land: " + result.error.reason;
                water_key_ = MakeWaterKey();  // not again and again
            }
            return;
        }
    }
    if (!editing) {
        const std::string key = MakePlantKey(document_.GetLevel());
        if (key != plant_key_) {
            std::string error;
            if (!land_->RebuildPlants(document_.GetLevel(), error)) {
                message_ = "plants: " + error;
            } else if (!land_->GetWarnings().empty()) {
                message_ = land_->GetWarnings()[0];
            }
            plant_key_ = key;
        }
    }
    land_->Update(camera_position, quality);
    if (synchronous_) {
        land_->FinishLoading();
    }
}

void EditorLand::Draw(const Camera& camera) {
    if (land_) {
        land_->Draw(camera);
    }
}

void EditorLand::Window() {
    const Level& level = document_.GetLevel();
    if (build_ != Build::None) {
        if (build_ == Build::Quick) {
            ImGui::TextDisabled("building the water again");
        } else {
            ImGui::Text("%s... (minutes for a large land)", build_ == Build::Generating ? "generating" : "cooking into patches");
        }
        if (build_ == Build::Generating) {
            ImGui::SameLine();
            ui_.SmallButton("land.stop_build", {}, stop_ ? "stopping..." : "stop");
        }
    } else if (folder_.empty()) {
        ImGui::TextWrapped("The land cannot be built: there is nowhere to put it. Open a project (File), or start the editor with --land FOLDER.");
    } else {
        if (level.world.empty()) {
            ui_.Button("land.add");
            ImGui::SameLine();
            ImGui::TextDisabled("1 x 1 km, to change afterwards");
        } else {
            ui_.Button("land.build");
        }
        ImGui::SameLine();
        if (level.world.empty() || build_ != Build::None) {
            ImGui::NewLine();
        } else if (!land_) {
            ImGui::TextUnformatted("no land shown");
        } else if (MakeLandKey(level) == land_key_ && MakeWaterKey() == water_key_) {
            ImGui::TextDisabled("up to date, %d plants around", land_->GetPlantCount());
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "changed: Build shows it");
        }
    }
    if (++shown_frames_ == 1 && show_all_ && !folder_.empty()) {
        ui_.Run(level.world.empty() ? "land.add" : "land.build");
    }
    const auto tab_flags = [this](int tab) {
        return show_all_ && (shown_frames_ / 4) % 5 == tab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
    };
    if (ImGui::BeginTabBar("land_tabs")) {
        if (ImGui::BeginTabItem("Terrain", nullptr, tab_flags(0))) {
            TerrainTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Ground", nullptr, tab_flags(1))) {
            GroundTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Plants", nullptr, tab_flags(2))) {
            PlantsTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Water", nullptr, tab_flags(3))) {
            WaterTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Brushes", nullptr, tab_flags(4))) {
            BrushTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void EditorLand::TerrainTab() {
    const Level level = document_.GetLevel();
    std::string world = level.world;
    char number[40];
    std::snprintf(number, sizeof(number), "%.17g", level.world_patch_size);
    std::string patch = number;
    std::snprintf(number, sizeof(number), "%.9g", static_cast<double>(level.world_background_spacing));
    std::string background = number;
    ImGui::PushItemWidth(220.0f);
    bool changed = TextField("world (name of the cooked land)", world);
    changed |= TextField("patch size", patch);
    changed |= TextField("background spacing", background);
    if (changed) {
        ui_.Run("world.set", {{"name", world}, {"patch_size", patch}, {"background_spacing", background}});
    }
    glm::dvec3 origin = level.world_origin;
    if (!level.world.empty()) {
        ImGui::InputScalarN("position of its corner", ImGuiDataType_Double, &origin.x, 3, nullptr, nullptr, "%.6g");
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            char text[128];
            std::snprintf(text, sizeof(text), "%.17g %.17g %.17g", origin.x, origin.y, origin.z);
            ui_.Run("land.move", {{"position", text}});
        }
        ui_.SmallButton("land.move", {{"center", "1"}}, "center on 0 0");
    }
    bool at_lake = level.start_at_lake;
    glm::dvec2 position = level.start_position;
    float turn = level.start_turn_degrees;
    bool start_changed = ImGui::Checkbox("the player starts above the largest lake", &at_lake);  // command: level.set_start
    if (!at_lake) {
        ImGui::InputScalarN("start x, z", ImGuiDataType_Double, &position.x, 2);
        start_changed |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::InputFloat("start turn", &turn);
        start_changed |= ImGui::IsItemDeactivatedAfterEdit();
    }
    if (start_changed) {
        char x[40];
        char z[40];
        std::snprintf(x, sizeof(x), "%.17g", position.x);
        std::snprintf(z, sizeof(z), "%.17g", position.y);
        std::snprintf(number, sizeof(number), "%.9g", static_cast<double>(turn));
        ui_.Run("level.set_start", {{"at_lake", at_lake ? "1" : "0"}, {"x", x}, {"z", z}, {"turn", number}});
    }
    if (!folder_.empty()) {
        ui_.SmallButton("land.clear_cache");
    }
    int source = level.land_source == LevelLandSource::Heights ? 0 : 1;
    if (ImGui::Combo("comes from", &source, "heights (flat, file, masks, water)\0the terrain generator\0")) {  // command: land.source
        ui_.Run("land.source", {{"kind", source == 0 ? "heights" : "generator"}});
    }
    if (level.land_source == LevelLandSource::Heights) {
        ImGui::SeparatorText("Heights (docs: land_import.h)");
        for (const auto& [name, value] : GetLevelLandSettings(level.land)) {
            std::string text = value;
            if (name.rfind("color", 0) == 0) {
                continue;  // the land's color has a section of its own, for both kinds of land
            }
            if (name.rfind("map ", 0) == 0) {
                // A named map: its picture, or away.
                if (TextField(name.c_str(), text)) {
                    ui_.Run("land.set", {{"name", "map"}, {"value", name.substr(4) + " " + text}});
                }
                ImGui::SameLine();
                ImGui::PushID(name.c_str());
                if (ImGui::SmallButton("remove")) {  // command: land.set
                    ui_.Run("land.set", {{"name", "map"}, {"value", name.substr(4)}});
                }
                ImGui::PopID();
            } else if (TextField(name.c_str(), text)) {
                ui_.Run("land.set", {{"name", name}, {"value", text}});
            }
        }
        static char map_name[64] = "";
        static char map_file[260] = "";
        ImGui::InputText("new map's name", map_name, sizeof(map_name));
        ImGui::InputText("its picture", map_file, sizeof(map_file));
        if (ImGui::SmallButton("import the map") && map_name[0] != '\0') {  // command: land.import_map
            ui_.Run("land.import_map", {{"name", map_name}, {"file", map_file}});
        }
    } else {
        ImGui::SeparatorText("Generator (docs: terrain_generator.h)");
        for (const auto& [name, value] : GetTerrainGeneratorSettings(level.terrain)) {
            std::string text = value;
            if (TextField(name.c_str(), text)) {
                ui_.Run("terrain.set", {{"name", name}, {"value", text}});
            }
        }
    }
    // The land's color: a picture over the whole land, pictures over rectangles of it (docs: land_color.h).
    ImGui::SeparatorText("Color (docs: land_color.h)");
    for (const auto& [name, value] : GetLevelLandSettings(level.land)) {
        if (name.rfind("color", 0) != 0) {
            continue;
        }
        std::string text = value;
        if (name.rfind("color_tile ", 0) == 0) {
            // A tile: its rectangle, or away.
            if (TextField(name.c_str(), text)) {
                ui_.Run("land.set", {{"name", "color_tile"}, {"value", name.substr(11) + " " + text}});
            }
            ImGui::SameLine();
            ImGui::PushID(name.c_str());
            if (ImGui::SmallButton("remove")) {  // command: land.set
                ui_.Run("land.set", {{"name", "color_tile"}, {"value", name.substr(11)}});
            }
            ImGui::PopID();
        } else if (TextField(name.c_str(), text)) {
            ui_.Run("land.set", {{"name", name}, {"value", text}});
        }
    }
    static char tile_file[260] = "";
    static char tile_rectangle[128] = "";
    ImGui::InputText("new tile's picture", tile_file, sizeof(tile_file));
    ImGui::InputText("its rectangle (x0 z0 x1 z1, m)", tile_rectangle, sizeof(tile_rectangle));
    if (ImGui::SmallButton("add the tile") && tile_file[0] != '\0') {  // command: land.set
        ui_.Run("land.set", {{"name", "color_tile"}, {"value", std::string(tile_file) + " " + tile_rectangle}});
    }
    ImGui::TextDisabled("built with the land (Build)");
    ImGui::PopItemWidth();
}

void EditorLand::GroundTab() {
    const Widgets widgets{ui_.GetCommands(), land_ != nullptr ? land_->GetInfo().map_names : std::vector<std::string>()};
    std::vector<GroundLayer> layers = document_.GetGroundLayers();
    bool changed = false;
    for (size_t i = 0; i < layers.size() && !changed; ++i) {
        ImGui::PushID(static_cast<int>(i));
        GroundLayer& layer = layers[i];
        if (show_all_) {
            ImGui::SetNextItemOpen(true);
        }
        if (ImGui::CollapsingHeader((std::to_string(i + 1) + "  " + layer.texture + "###layer").c_str())) {
            changed |= widgets.Choice("texture", layer.texture, ground_textures_);
            changed |= widgets.Number("tile (meters)", layer.tile_size, 0.05f, 0.05f, 1000.0f);
            changed |= widgets.Number("strength", layer.rule.strength, 0.01f, 0.001f, 100.0f);
            changed |= widgets.Patches(layer.rule.patch_size, layer.rule.patch_cover);
            changed |= widgets.Conditions(layer.rule.conditions);
            changed |= ListButtons(layers, i);
        }
        ImGui::PopID();
    }
    if (layers.size() < static_cast<size_t>(kMaxTerrainWeightLayers) && ImGui::Button("+ layer")) {  // command: ground.set_layers
        GroundLayer layer;
        layer.texture = ground_textures_.empty() ? std::string("ground/texture") : ground_textures_[0];
        layers.push_back(layer);
        changed = true;
    }
    if (changed) {
        const CommandResult result = ui_.GetCommands().RunLive({"ground.set_layers", {{"lines", JoinLines(WriteGroundLayers(layers))}}, "person", ""});
        message_ = result.ok ? message_ : FormatCommandResult(result);
    }
}

void EditorLand::PlantsTab() {
    const Widgets widgets{ui_.GetCommands(), land_ != nullptr ? land_->GetInfo().map_names : std::vector<std::string>()};
    std::vector<PlantRule> rules = document_.GetPlantRules();
    bool changed = false;
    for (size_t i = 0; i < rules.size() && !changed; ++i) {
        ImGui::PushID(static_cast<int>(i));
        PlantRule& rule = rules[i];
        const std::string title = (rule.is_cover ? "cover  " : "plant  ") + rule.kind + (rule.group.empty() ? "" : "  [" + rule.group + "]");
        if (show_all_) {
            ImGui::SetNextItemOpen(true);
        }
        if (ImGui::CollapsingHeader((title + "###rule").c_str())) {
            changed |= widgets.Choice("kind", rule.kind, models_);
            changed |= widgets.Tick("ground cover (grows around the camera)", rule.is_cover);
            changed |= widgets.Number("density (per m2)", rule.density, 0.0005f, 0.0f, 100.0f);
            if (rule.is_cover) {
                float nth = static_cast<float>(rule.every_nth);
                if (widgets.Number("every n-th variant", nth, 0.05f, 1.0f, 100.0f, "%.0f")) {
                    rule.every_nth = static_cast<int>(nth);
                    changed = true;
                }
            } else {
                changed |= widgets.Number("spacing (meters)", rule.spacing, 0.02f, 0.05f, 1000.0f);
                changed |= widgets.Number("area around the start (0 = all)", rule.area, 1.0f, 0.0f, 100000.0f);
                changed |= widgets.Tick("floats on water", rule.on_water);
                std::string group = rule.group;
                if (TextField("group", group) && group.find(' ') == std::string::npos) {
                    rule.group = group;
                    changed = true;
                }
            }
            changed |= widgets.Number("smallest", rule.scale_min, 0.005f, 0.01f, 100.0f);
            changed |= widgets.Number("largest", rule.scale_max, 0.005f, 0.01f, 100.0f);
            rule.scale_max = std::max(rule.scale_max, rule.scale_min);
            changed |= widgets.Number("sunk (share of height)", rule.sink, 0.002f, 0.0f, 1.0f);
            changed |= widgets.Tick("leans with the slope", rule.align_to_ground);
            changed |= widgets.Patches(rule.patch_size, rule.patch_cover);
            changed |= widgets.Conditions(rule.conditions);
            const size_t count = rules.size();
            changed |= ListButtons(rules, i);
            if (rules.size() > count) {  // a copy grows in places of its own
                rules[i + 1].seed = NextSeed(rules);
            }
        }
        ImGui::PopID();
    }
    if (ImGui::Button("+ rule")) {  // command: plants.set_rules
        PlantRule rule;
        rule.is_cover = true;
        rule.kind = "procedural/short_grass";
        rule.seed = NextSeed(rules);
        rule.density = 1.0f;
        rules.push_back(rule);
        changed = true;
    }
    if (changed) {
        const CommandResult result = ui_.GetCommands().RunLive({"plants.set_rules", {{"lines", JoinLines(WritePlantRules(rules))}}, "person", ""});
        message_ = result.ok ? message_ : FormatCommandResult(result);
    }
}

// The rivers in the Water tab: each with its settings, its points' widths and levels, and its profile as the land made it.
void EditorLand::RiversInTab(const std::vector<WaterShape>& shapes, const std::vector<size_t>& rivers) {
    const Level& level = document_.GetLevel();
    ImGui::SeparatorText("Rivers");
    ui_.Button("water.draw", {{"on", drawing_river_ ? "0" : "1"}, {"kind", "river"}}, drawing_river_ ? "stop drawing" : "draw a river");
    ImGui::SameLine();
    std::string width = FormatWidth(river_width_);
    ImGui::SetNextItemWidth(70.0f);
    if (TextField("width (m)", width)) {
        ui_.Run("water.draw", {{"on", drawing_river_ ? "1" : "0"}, {"kind", "river"}, {"width", width}});
    }
    ImGui::TextDisabled(drawing_river_ ? "%d points from the source; Enter ends it" : "click its axis from the source; levels come from its banks", static_cast<int>(drawn_points_.size()));
    const auto number = [](bool has, float value) {
        char text[40];
        std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(value));
        return has ? std::string(text) : std::string();
    };
    for (size_t i = 0; i < rivers.size(); ++i) {
        const WaterShape& shape = shapes[rivers[i]];
        const std::string index = std::to_string(i);
        char label[96];
        std::snprintf(label, sizeof(label), "river %d: %d points, %s bed", static_cast<int>(i), static_cast<int>(shape.points.size()), GetWaterBedName(shape.bed));
        ImGui::PushID(static_cast<int>(2000 + i));
        ui_.Selectable("water.select", {{"river", selected_river_ == static_cast<int>(i) ? "-1" : index}}, label, selected_river_ == static_cast<int>(i));
        if (selected_river_ != static_cast<int>(i)) {
            ImGui::PopID();
            continue;
        }
        ImGui::Indent();
        std::string text = number(shape.has_depth, shape.depth);
        if (TextField(("depth (empty: " + number(true, level.land.water_depth) + ")").c_str(), text)) {
            ui_.Run("water.set_river", {{"river", index}, {"depth", text}});
        }
        text = number(shape.has_shore, shape.shore);
        if (TextField(("shore (empty: " + number(true, level.land.water_shore) + ")").c_str(), text)) {
            ui_.Run("water.set_river", {{"river", index}, {"shore", text}});
        }
        text = number(shape.has_bank, shape.bank);
        if (TextField(("bank above the water (empty: " + number(true, level.land.water_bank) + ")").c_str(), text)) {
            ui_.Run("water.set_river", {{"river", index}, {"bank", text}});
        }
        text = number(shape.has_bank_slope, shape.bank_slope);
        if (TextField(("bank slope, across per down (empty: " + number(true, level.land.water_bank_slope) + ")").c_str(), text)) {
            ui_.Run("water.set_river", {{"river", index}, {"bank_slope", text}});
        }
        if (ImGui::BeginCombo("bed", GetWaterBedName(shape.bed))) {
            for (const char* bed : {"default", "dish", "natural", "channel"}) {
                ui_.Selectable("water.set_river", {{"river", index}, {"bed", bed}}, bed, std::string(bed) == GetWaterBedName(shape.bed));
            }
            ImGui::EndCombo();
        }
        // Each point's width and level (empty: from its banks); the source and the mouth at least can be given.
        for (size_t k = 0; k < shape.points.size(); ++k) {
            ImGui::PushID(static_cast<int>(k));
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s %d", k == 0 ? "source" : k + 1 == shape.points.size() ? "mouth" : "point", static_cast<int>(k));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(70.0f);
            text = number(true, shape.widths[k]);
            if (TextField("width", text)) {
                ui_.Run("water.set_river_point", {{"river", index}, {"point", std::to_string(k)}, {"width", text}});
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80.0f);
            text = number(!std::isnan(shape.levels[k]), shape.levels[k]);
            if (TextField("level", text)) {
                ui_.Run("water.set_river_point", {{"river", index}, {"point", std::to_string(k)}, {"level", text}});
            }
            ImGui::PopID();
        }
        // Its profile as the land made it: the ground under its axis and its water, from the source.
        if (land_ != nullptr && i < land_->GetInfo().rivers.size() && land_->GetInfo().rivers[i].stations.size() >= 2) {
            const River& made = land_->GetInfo().rivers[i];
            const glm::dvec3 origin = land_->GetInfo().world_origin;
            std::vector<float> water;
            std::vector<float> ground;
            for (const RiverStation& station : made.stations) {
                water.push_back(station.level);
                ground.push_back(static_cast<float>(land_->GetHeight(origin.x + static_cast<double>(station.position.x), origin.z + static_cast<double>(station.position.y)) - origin.y));
            }
            float low = std::min(*std::min_element(water.begin(), water.end()), *std::min_element(ground.begin(), ground.end()));
            float high = std::max(*std::max_element(water.begin(), water.end()), *std::max_element(ground.begin(), ground.end()));
            high = std::max(high, low + 1.0f);
            const ImVec2 room(300.0f, 90.0f);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(at, ImVec2(at.x + room.x, at.y + room.y), IM_COL32(20, 20, 24, 255));
            const auto plot = [&](const std::vector<float>& values, ImU32 color) {
                for (size_t k = 1; k < values.size(); ++k) {
                    const auto point = [&](size_t n) {
                        return ImVec2(at.x + room.x * static_cast<float>(n) / static_cast<float>(values.size() - 1),
                                      at.y + room.y * (1.0f - (values[n] - low) / (high - low)));
                    };
                    draw->AddLine(point(k - 1), point(k), color, 1.5f);
                }
            };
            plot(ground, IM_COL32(170, 130, 80, 255));
            plot(water, IM_COL32(80, 170, 255, 255));
            ImGui::Dummy(room);
            const float fall = [&made]() {
                float steepest = 0.0f;
                for (size_t k = 1; k < made.stations.size(); ++k) {
                    const float run = glm::length(made.stations[k].position - made.stations[k - 1].position);
                    steepest = std::max(steepest, run > 0.0f ? (made.stations[k - 1].level - made.stations[k].level) / run : 0.0f);
                }
                return steepest;
            }();
            ImGui::TextDisabled("level %.2f to %.2f m over %.0f m, water %.2f ha", static_cast<double>(water.front()), static_cast<double>(water.back()),
                                static_cast<double>(GetRiverLength(made)), static_cast<double>(made.area / 10000.0f));
            if (fall > 0.05f) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "falls up to %.0f%%: more than 5%% (rapids and falls are not made)", static_cast<double>(fall * 100.0f));
            }
            if (made.raised > 0.05f) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "the water it ends in stands higher: lifted up to %.2f m (it would flow uphill)", static_cast<double>(made.raised));
            }
            if (GetTightestBend(made) < 1.0f) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "a bend tighter than half its width: its inner bank is pinched there");
            }
            if (made.area > 2.0f * GetWaterShapeArea(shape)) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "its water spread past its banks: a level above them fills the ground lower than it");
            }
        }
        ui_.SmallButton("water.remove_river", {{"river", index}}, "remove the river");
        ImGui::TextDisabled("in the scene: drag a point or a square (its width); a click on the axis adds a point, Ctrl and a click takes one away");
        ImGui::Unindent();
        ImGui::PopID();
    }
}

void EditorLand::WaterTab() {
    const Level& level = document_.GetLevel();
    ImGui::PushItemWidth(180.0f);
    if (level.land_source == LevelLandSource::Heights && !level.world.empty()) {
        ImGui::SeparatorText("Lakes (docs: land_import.h)");
        ui_.Button("water.draw", {{"on", drawing_water_ && !drawing_river_ ? "0" : "1"}, {"kind", "lake"}}, drawing_water_ && !drawing_river_ ? "stop drawing" : "draw a lake");
        ImGui::SameLine();
        ImGui::TextDisabled(drawing_water_ && !drawing_river_ ? "%d points; the first again or Enter closes it" : "click points on the land", static_cast<int>(drawn_points_.size()));
        std::vector<WaterShape> shapes;
        std::string error;
        if (!document_.GetWaterText().empty() && !ParseWaterShapes(document_.GetWaterText(), shapes, error)) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "%s: %s", level.land.water.c_str(), error.c_str());
        }
        std::vector<size_t> lake_shapes;
        std::vector<size_t> river_shapes;
        for (size_t i = 0; i < shapes.size(); ++i) {
            (shapes[i].kind == WaterKind::Lake ? lake_shapes : river_shapes).push_back(i);
        }
        const auto number = [](bool has, float value) {
            char text[40];
            std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(value));
            return has ? std::string(text) : std::string();
        };
        for (size_t i = 0; i < lake_shapes.size(); ++i) {
            const WaterShape& shape = shapes[lake_shapes[i]];
            const std::string index = std::to_string(i);
            char label[96];
            std::snprintf(label, sizeof(label), "lake %d: %d points, %.2f ha, %s bed, %s", static_cast<int>(i), static_cast<int>(shape.points.size()),
                          static_cast<double>(GetWaterShapeArea(shape) / 10000.0f), GetWaterBedName(shape.bed), GetWaterOutlineName(shape.outline));
            ImGui::PushID(static_cast<int>(i));
            ui_.Selectable("water.select", {{"lake", selected_lake_ == static_cast<int>(i) ? "-1" : index}}, label, selected_lake_ == static_cast<int>(i));
            if (selected_lake_ == static_cast<int>(i)) {
                ImGui::Indent();
                std::string text = number(shape.has_level, shape.level);
                if (TextField("level (empty: from its shore)", text)) {
                    ui_.Run("water.set_lake", {{"lake", index}, {"level", text}});
                }
                text = number(shape.has_depth, shape.depth);
                if (TextField(("depth (empty: " + number(true, level.land.water_depth) + ")").c_str(), text)) {
                    ui_.Run("water.set_lake", {{"lake", index}, {"depth", text}});
                }
                text = number(shape.has_shore, shape.shore);
                if (TextField(("shore (empty: " + number(true, level.land.water_shore) + ")").c_str(), text)) {
                    ui_.Run("water.set_lake", {{"lake", index}, {"shore", text}});
                }
                text = number(shape.has_bank, shape.bank);
                if (TextField(("bank above the water (empty: " + number(true, level.land.water_bank) + ")").c_str(), text)) {
                    ui_.Run("water.set_lake", {{"lake", index}, {"bank", text}});
                }
                text = number(shape.has_bank_slope, shape.bank_slope);
                if (TextField(("bank slope, across per down (empty: " + number(true, level.land.water_bank_slope) + ")").c_str(), text)) {
                    ui_.Run("water.set_lake", {{"lake", index}, {"bank_slope", text}});
                }
                if (ImGui::BeginCombo("bed", GetWaterBedName(shape.bed))) {
                    for (const char* bed : {"default", "dish", "natural", "channel"}) {
                        ui_.Selectable("water.set_lake", {{"lake", index}, {"bed", bed}}, bed, std::string(bed) == GetWaterBedName(shape.bed));
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::BeginCombo("outline", GetWaterOutlineName(shape.outline))) {
                    for (const char* outline : {"straight", "curved"}) {
                        ui_.Selectable("water.set_lake", {{"lake", index}, {"outline", outline}}, outline, std::string(outline) == GetWaterOutlineName(shape.outline));
                    }
                    ImGui::EndCombo();
                }
                ui_.SmallButton("water.remove_lake", {{"lake", index}}, "remove the lake");
                ImGui::TextDisabled("in the scene: drag a point; a click on the line adds one, Ctrl and a click takes one away");
                ImGui::Unindent();
            }
            ImGui::PopID();
        }
        if (land_ != nullptr) {
            float water = 0.0f;
            for (const Lake& lake : land_->GetInfo().lakes) {
                water += lake.area;
            }
            ImGui::TextDisabled("water now: %d lakes, %.2f ha (it fills the ground lower than its level joined to it)", static_cast<int>(land_->GetInfo().lakes.size()),
                                static_cast<double>(water / 10000.0f));
        }
        RiversInTab(shapes, river_shapes);
        ImGui::SeparatorText("Look");
    }
    for (const auto& [name, value] : GetWaterMaterialSettings(level.water)) {
        std::string text = value;
        if (TextField(name.c_str(), text)) {
            ui_.Run("water.set", {{"name", name}, {"value", text}});
        }
    }
    ImGui::PopItemWidth();
}

} // namespace poligon
