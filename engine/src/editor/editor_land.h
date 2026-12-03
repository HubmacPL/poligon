#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "command_ui.h"
#include "poligon/editor/editor.h"
#include "poligon/render/graphics_quality.h"
#include "poligon/world/level_land.h"
#include "poligon/world/water_shapes.h"

namespace poligon {

// What the raising brush begins with.
const float kRaisePerSecond = 4.0f;

// The land as the editor shows it: the document's land opened, its settings in a window, plants
// made again as their rules change, and the land built again (generated and cooked on a thread of
// its own) when asked.
class EditorLand {
public:
    EditorLand(const CommandUi& ui, Renderer& renderer, AssetLibrary* assets, const std::string& folder, bool synchronous);
    // Waits for a build that is running: it cannot be stopped half way.
    ~EditorLand();

    void SetAssetNames(const std::vector<std::string>& models, const std::vector<std::string>& ground_textures);
    // After a level was opened or made: its land as cooked, if it is (without a window: cooked now).
    void LevelChanged();
    // After the level was read again from its changed file: the land as cooked for it, if it is; else
    // the one shown stays until Build.
    void LevelReloaded();
    // Every frame before the picture begins.
    void Update(const glm::dvec3& camera_position, const GraphicsQuality& quality, bool editing);
    void Draw(const Camera& camera);
    // Not shown while a game in the editor has the land itself; false (and nothing done) while it is built.
    bool Suspend();
    void Resume();
    // The window's inside. Everything in it runs a command.
    void Window();

    // The commands land.add and land.build.
    // A flat land (the simplest), or a generated one.
    void AddLand(CommandResult& result, bool generated = false);
    // `quick`: a small land whose lakes or strokes changed, cooked beside and shown in place of the old one once it is
    // loaded, without a frame between them.
    void StartBuild(CommandResult& result, bool quick = false);
    // Brushes: what the left mouse button paints with in the scene, when it is on and a land is shown.
    bool IsBrushOn() const { return brush_on_ && land_ != nullptr; }
    const LandStroke& GetBrush() const { return brush_; }
    void SetBrush(const LandStroke& brush, bool on) {
        brush_ = brush;
        brush_on_ = on;
        drawing_water_ = drawing_water_ && !on;
    }
    // The mouse in the scene; false when the brush is off.
    bool Paint(const glm::dvec3* place, bool pressed, bool held, bool inverted, float seconds);
    void StopBuild(CommandResult& result);
    bool IsBuilding() const { return build_ != Build::None; }
    // The land shown where the document has it: it is opened there again when that changed.
    void ShowOrigin();
    // What land.settle does, once the land that land.add asked for is there.
    void SettleEntities();
    // What land.status says: "none", "shown", "not built", "changed", "generating" or "cooking".
    std::string GetStatus() const;

    // Lakes and rivers drawn on the land (water.* commands): an outline or axis being drawn point by point (map
    // positions), and the lake or river whose points are shown to be moved.
    bool IsDrawingWater() const { return drawing_water_ && land_ != nullptr; }
    bool IsDrawingRiver() const { return drawing_river_; }
    void SetDrawingWater(bool on, bool river = false) {
        drawing_water_ = on;
        drawing_river_ = on && river;
        drawn_points_.clear();
        selected_lake_ = on ? -1 : selected_lake_;
        selected_river_ = on ? -1 : selected_river_;
    }
    std::vector<glm::vec2>& GetDrawnPoints() { return drawn_points_; }
    int GetSelectedLake() const { return selected_lake_; }
    void SelectLake(int lake) {
        selected_lake_ = lake;
        selected_river_ = lake >= 0 ? -1 : selected_river_;
    }
    int GetSelectedRiver() const { return selected_river_; }
    void SelectRiver(int river) {
        selected_river_ = river;
        selected_lake_ = river >= 0 ? -1 : selected_lake_;
    }
    // A new river's width, meters.
    float GetRiverWidth() const { return river_width_; }
    void SetRiverWidth(float width) { river_width_ = width; }
    // While a person drags a point of a lake the land is not built again.
    void SetHeld(bool held) { held_ = held; }

    // For tests: the window's tabs in turn, with everything in them unfolded, and a build at the start.
    void ShowAll() { show_all_ = true; }

    // True once after a land that "Add land" made is shown, for the view to go there.
    bool TakeAdded();

    // nullptr while no land is shown.
    LevelLand* GetLand() { return land_.get(); }
    // What there is to tell, once: empty when nothing.
    std::string TakeMessage();

private:
    enum class Build { None, Generating, Cooking, Quick };

    void Open(const Level& level, bool cook);
    void Close();
    void RunBuildStep();
    void TerrainTab();
    void GroundTab();
    void PlantsTab();
    void WaterTab();
    void RiversInTab(const std::vector<WaterShape>& shapes, const std::vector<size_t>& rivers);
    void BrushTab();
    void ShowStrokes();

    const CommandUi& ui_;
    EditorDocument& document_;
    Renderer& renderer_;
    AssetLibrary* assets_;
    std::string folder_;
    bool synchronous_;
    bool suspended_ = false;
    bool show_all_ = false;
    int shown_frames_ = 0;
    std::vector<std::string> models_;
    std::vector<std::string> ground_textures_;
    std::unique_ptr<LevelLand> land_;
    // What the shown land and its plants were made from.
    Level shown_level_;
    std::string land_key_;
    std::string plant_key_;
    std::string message_;

    Build build_ = Build::None;
    Level build_level_;
    std::atomic<bool> stop_{false};
    LandStroke brush_;
    bool brush_on_ = false;
    bool painting_ = false;
    LandStroke live_;
    LandStrokes shown_strokes_;
    bool shown_live_ = false;
    glm::vec2 last_place_{0.0f};  // of the mouse on the map
    float smooth_time_ = 0.0f;
    bool adding_ = false;
    bool added_ = false;
    bool drawing_water_ = false;
    bool drawing_river_ = false;
    int selected_river_ = -1;
    float river_width_ = 8.0f;
    std::vector<glm::vec2> drawn_points_;
    int selected_lake_ = -1;
    bool held_ = false;
    // What the water of the shown land lay on: the lakes' text and the height strokes.
    std::string water_key_;
    std::string build_water_key_;  // of what is being built
    // A quick build: cooked into a folder beside (the one the shown land is not read from), opened there and shown when
    // loaded; then copied to the land's folder for the game.
    std::unique_ptr<LevelLand> next_;
    LandStrokes next_strokes_;  // it was opened with
    std::string shown_folder_;  // where the shown land is read from
    std::string quick_folder_;
    void FinishQuickBuild(const glm::dvec3& camera_position, const GraphicsQuality& quality);
    std::string MakeWaterKey() const;
    std::thread worker_;
    std::atomic<bool> worker_done_{false};
    bool worker_ok_ = false;
    std::string worker_error_;
};

} // namespace poligon
