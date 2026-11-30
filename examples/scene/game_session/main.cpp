// Example: a game run inside another program, tick by tick (what the editor's Play does): a level given as
// text, an action held, a picture by the game's camera, and the game gone on with from its state as text.
// Usage: example_game_session OUTPUT.png
#include <cstdio>

#include "poligon/core/image.h"
#include "poligon/core/input.h"
#include "poligon/render/renderer.h"
#include "poligon/scene/game_session.h"

namespace {

// A crate that is pushed while the action is held.
class Pusher : public poligon::Application {
    void OnSetUpInput(poligon::Input& input) override {
        push_ = input.AddAction("push");
        input.BindKey(push_, poligon::Key::Space);
    }
    void OnTick(const poligon::TickInfo&) override {
        const flecs::entity crate = GetScene().FindEntity("crate");
        poligon::Transform place = crate.get<poligon::Transform>();
        place.position.x += 0.1 * static_cast<double>(GetInput().GetValue(push_));
        crate.set<poligon::Transform>(place);
    }
    poligon::InputAction push_;
};

} // namespace

int main(int argc, char** argv) {
    poligon::RendererConfig renderer_config;
    renderer_config.headless = true;
    renderer_config.width = 320;
    renderer_config.height = 180;
    poligon::Renderer renderer(renderer_config);
    Pusher game;
    poligon::ApplicationConfig config;
    config.audio = false;
    poligon::GameSessionSetup setup;
    setup.renderer = &renderer;
    setup.headless = true;
    setup.level_path = "example.level";
    setup.level_text =
        "poligon-level 1\n"
        "entity crate\n    Transform.position -2 0 0\n    ShapeRenderer.color 0.7 0.5 0.3 1\nend\n"
        "entity eye\n    Transform.position 0 1 6\n    CameraComponent\nend\n";
    std::string error;
    double x = 0.0;
    {
        poligon::GameSession session;
        if (!session.Start(game, config, setup, error)) {
            std::fprintf(stderr, "example_game_session: %s\n", error.c_str());
            return 1;
        }
        session.GetInput().HoldAction({0}, 1.0f);
        for (int tick = 0; tick < 20; ++tick) {
            session.Tick();
        }
        session.Draw(poligon::RenderTargetHandle{}, nullptr, 1.0 / 60.0);
        if (argc > 1 && !renderer.SaveFrameToPng(argv[1])) {
            std::fprintf(stderr, "example_game_session: cannot write %s\n", argv[1]);
            return 1;
        }
        setup.level_text = session.GetLevelText();
        setup.first_tick = session.GetTickCount();
    }
    // As after the game's code was exchanged: from where it was.
    poligon::GameSession session;
    if (!session.Start(game, config, setup, error)) {
        std::fprintf(stderr, "example_game_session: %s\n", error.c_str());
        return 1;
    }
    session.Tick();
    x = session.GetScene().FindEntity("crate").get<poligon::Transform>().position.x;
    std::printf("tick %lld, the crate at %.2f\n", static_cast<long long>(session.GetTickCount()), x);
    return session.GetTickCount() == 21 && x > -0.01 && x < 0.01 ? 0 : 1;
}
