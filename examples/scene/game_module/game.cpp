// Example: a game as a module (poligon/scene/game_module.h), built two ways from this one file: into a
// program with the engine linked into it (example_game_module), and into a DLL of the game's code alone,
// which the editor and poligon_game_host load. Both give the same state hash. A crate falls on the ground
// while a sign is turned by the game's own component.
#include <cstdio>

#include "poligon/physics/physics.h"
#include "poligon/scene/game_module.h"

namespace {

struct Spinner {
    float degrees_per_second = 90.0f;
};

void RegisterComponents(poligon::Scene& scene) {
    scene.GetWorld().component<Spinner>("Spinner").member("degrees_per_second", &Spinner::degrees_per_second);
    scene.RegisterComponent<Spinner>();
    scene.Describe("Spinner.degrees_per_second", "How fast it turns about the vertical.", -3600.0, 3600.0);
}

class Game : public poligon::Application {
public:
    void OnCreateWorld() override {
        RegisterComponents(GetScene());
        GetWorld().system<poligon::Transform, const Spinner>("Spinner").kind(flecs::OnUpdate).each(
            [](flecs::iter& it, size_t, poligon::Transform& transform, const Spinner& spinner) {
                const float turn = glm::radians(spinner.degrees_per_second) * it.delta_time();
                transform.rotation = glm::normalize(glm::angleAxis(turn, glm::vec3(0.0f, 1.0f, 0.0f)) * transform.rotation);
            });
    }

    void OnStart() override {
        std::string error;
        if (!GetScene().LoadEntitiesFromText("entity ground\nTransform.position 0 -0.5 0\nTransform.scale 20 1 20\nShapeRenderer\nRigidBody\nCollider\nend\n"
                                             "entity crate\nTransform.position 0 3 0\nShapeRenderer\nRigidBody.kind Dynamic\nCollider\nend\n"
                                             "entity sign\nTransform.position 2 1 0\nShapeRenderer\nSpinner\nend\n"
                                             "entity camera\nTransform.position 0 2 8\nCameraComponent\nend\n",
                                             error)) {
            std::fprintf(stderr, "example_game_module: %s\n", error.c_str());
        }
    }
};

void Configure(poligon::ApplicationConfig& config) {
    config.name = "example_game_module";
}

poligon::Application* MakeGame() {
    return new Game();
}

void DestroyGame(poligon::Application* game) {
    delete game;
}

} // namespace

extern "C" __declspec(dllexport) const poligon::GameModule* PoligonGetGameModule() {
    static const poligon::GameModule module = poligon::MakeGameModule(Configure, RegisterComponents, MakeGame, DestroyGame);
    return &module;
}
