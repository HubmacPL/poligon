// Example: a game on the scene (poligon/scene/application.h). The level file holds the entities
// (ground, crates from a prefab, a lamp, a camera); the game adds a component of its own
// (Spinner) with its system, and drops one more crate from the prefab at tick 30.
// Usage: example_scene [--headless --ticks N] [--level PATH] [and the standard options]
#include <cstdio>

#include "poligon/scene/application.h"

namespace {

// The game's own component: saved in levels, shown in the world window, in the state dump.
struct Spinner {
    float degrees_per_second = 45.0f;
};

class SceneExample : public poligon::Application {
public:
    void OnCreateWorld() override {
        flecs::world& world = GetWorld();
        world.component<Spinner>("Spinner").member("degrees_per_second", &Spinner::degrees_per_second);
        GetScene().RegisterComponent<Spinner>();
        // A game's systems run in the game's phases; the scene's run before (PreUpdate) and after
        // (PostUpdate) them.
        world.system<poligon::Transform, const Spinner>("Spin")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, poligon::Transform& transform, const Spinner& spinner) {
                const float turn = glm::radians(spinner.degrees_per_second) * it.delta_time();
                transform.rotation = glm::normalize(glm::angleAxis(turn, glm::vec3(0.0f, 1.0f, 0.0f)) * transform.rotation);
            });
    }

    void OnTick(const poligon::TickInfo& tick) override {
        if (tick.tick_index == 30) {
            std::string error;
            if (!GetScene().Spawn("crate", poligon::Transform({0.2, 4.0, 0.1}), error, "dropped")) {
                std::fprintf(stderr, "example_scene: %s\n", error.c_str());
            }
        }
    }

    void OnShutdown() override {
        const flecs::entity dropped = GetScene().FindEntity("dropped");
        if (dropped) {
            const glm::dvec3 at = dropped.get<poligon::Transform>().position;
            std::printf("the dropped crate is at (%.2f %.2f %.2f)\n", at.x, at.y, at.z);
        }
    }
};

} // namespace

int main(int argc, char** argv) {
    poligon::ApplicationConfig config;
    config.name = "example_scene";
    config.level = POLIGON_EXAMPLE_FOLDER "/scene.level";
    config.prefab_folder = POLIGON_EXAMPLE_FOLDER "/prefabs";
    config.audio = false;
    config.render_settings.sun.direction = {-0.5f, -0.8f, -0.3f};
    config.render_settings.sun.color = {2.4f, 2.3f, 2.1f, 1.0f};
    config.render_settings.post.auto_exposure = true;
    SceneExample game;
    return poligon::RunApplication(game, config, argc, argv);
}
