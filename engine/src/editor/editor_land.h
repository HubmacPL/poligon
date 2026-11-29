#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "poligon/editor/editor.h"
#include "poligon/render/graphics_quality.h"
#include "poligon/world/level_land.h"

namespace poligon {

// The land as the editor shows it: the document's land opened, its settings in a window, plants
// made again as their rules change, and the land built again (generated and cooked on a thread of
// its own) when asked.
class EditorLand {
public:
    EditorLand(EditorDocument& document, Renderer& renderer, AssetLibrary* assets, const std::string& folder, bool synchronous);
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
    // The window. `start_edit` begins a step to undo that lasts while a widget is held.
    void Window(const std::function<void()>& start_edit);

    // For tests: the window's tabs in turn, with everything in them unfolded, and a build at the start.
    void ShowAll() { show_all_ = true; }

    // True once after a land that "Add land" made is shown, for the view to go there.
    bool TakeAdded();

    // nullptr while no land is shown.
    LevelLand* GetLand() { return land_.get(); }
    // What there is to tell, once: empty when nothing.
    std::string TakeMessage();

private:
    enum class Build { None, Generating, Cooking };

    void Open(const Level& level, bool cook);
    void Close();
    void AddLand();
    void StartBuild();
    void RunBuildStep();
    void TerrainTab();
    void GroundTab(const std::function<void()>& start_edit);
    void PlantsTab(const std::function<void()>& start_edit);
    void WaterTab();

    EditorDocument& document_;
    Renderer& renderer_;
    AssetLibrary* assets_;
    std::string folder_;
    bool synchronous_;
    bool show_all_ = false;
    int shown_frames_ = 0;
    std::vector<std::string> models_;
    std::vector<std::string> ground_textures_;
    std::unique_ptr<LevelLand> land_;
    // What the shown land and its plants were made from.
    std::string land_key_;
    std::string plant_key_;
    std::string message_;

    Build build_ = Build::None;
    Level build_level_;
    bool adding_ = false;
    bool added_ = false;
    std::thread worker_;
    std::atomic<bool> worker_done_{false};
    bool worker_ok_ = false;
    std::string worker_error_;
};

} // namespace poligon
