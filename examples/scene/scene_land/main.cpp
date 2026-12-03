// Example: a level with land on Application (poligon/world/level_land.h). The level file names the
// land's settings, its lakes' look, plant rules and entities; the land is cooked into LAND_FOLDER on
// the first run. The game adds a walker at the level's start; a crate from the level falls and rests.
// Usage: example_scene_land [--land LAND_FOLDER] [--headless --ticks N] [and the standard options]
#include <cstdio>

#include "poligon/scene/application.h"
#include "poligon/world/level_land.h"

namespace {

class LandExample : public poligon::Application {
public:
    void OnStart() override {
        poligon::LevelLand* land = GetLand();
        if (land == nullptr) {
            return;
        }
        const poligon::LevelStart start = land->GetStart();
        const flecs::entity walker = GetScene().CreateEntity("walker");
        walker.set<poligon::Transform>(poligon::Transform(start.position));
        walker.set<poligon::CharacterController>({});
        for (const poligon::Lake& lake : land->GetInfo().lakes) {
            std::printf("a lake of %.0f m2 at (%.0f, %.0f)\n", static_cast<double>(lake.area), static_cast<double>(lake.center.x),
                        static_cast<double>(lake.center.y));
        }
        std::printf("the land is %.0f m wide with %zu lake(s); start at (%.1f %.1f %.1f)\n", static_cast<double>(land->GetInfo().size_x),
                    land->GetInfo().lakes.size(), start.position.x, start.position.y, start.position.z);
    }

    void OnShutdown() override {
        if (GetLand() == nullptr) {
            return;
        }
        for (const char* name : {"walker", "crate"}) {
            const glm::dvec3 at = GetScene().FindEntity(name).get<poligon::Transform>().position;
            std::printf("%s: %.2f m above the ground\n", name, at.y - GetLand()->GetHeight(at.x, at.z));
        }
        std::printf("%d plants, %d lake surfaces\n", GetLand()->GetPlantCount(), GetLand()->GetWaterSurfaceCount());
    }
};

} // namespace

int main(int argc, char** argv) {
    poligon::ApplicationConfig config;
    config.name = "example_scene_land";
    config.level = POLIGON_EXAMPLE_FOLDER "/land.level";
    config.land_folder = "example_scene_land";  // beside the program, unless --land says otherwise
    config.land_cooker = &poligon::CookLevelLand;  // an example cooks its land itself (a game has it cooked by the tools)
    config.audio = false;
    config.render_settings.sun.direction = {-0.5f, -0.6f, -0.3f};
    config.render_settings.sun.color = {2.4f, 2.3f, 2.1f, 1.0f};
    config.render_settings.post.auto_exposure = true;
    LandExample game;
    return poligon::RunApplication(game, config, argc, argv);
}
