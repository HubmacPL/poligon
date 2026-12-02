// Example: a save game. The engine gives the tools, the game chooses what it saves: here the player with
// the backpack under it, which coins are taken (only that component of the coins), the physics, and the
// tick. The rest of the world (the windmill) is not saved: it comes from the level again, and turns by game
// time, which the tick brings back.
//
// It plays 240 ticks without a break; then 120 ticks, saves, loads the save into a world made anew from
// the level, and plays the other 120. Both runs must end in the same state hash (exit code 1 otherwise).
// Usage: example_save_game FOLDER   (writes FOLDER/example_save_game.sav)
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

#include "poligon/core/save_file.h"
#include "poligon/ecs/state_dump.h"
#include "poligon/physics/physics.h"
#include "poligon/scene/scene.h"

namespace {

// The game's own components.
struct Hunter {
    poligon::EntityRef heading_for;  // a coin, saved by its path ("coin_2")
};
struct Wallet {
    int coins = 0;
};
struct Coin {
    bool taken = false;
};
struct Windmill {
    float turns_per_second = 0.25f;
};
struct GameClock {  // a singleton the game sets every tick from the tick
    double seconds = 0.0;
};

const char* kLevel =
    "entity ground\n"
    "    Transform.position 0 -0.5 0\n"
    "    Transform.scale 40 1 40\n"
    "    RigidBody\n"
    "    Collider\n"
    "end\n"
    "entity player\n"
    "    Transform.position 0 0.05 0\n"
    "    CharacterController\n"
    "    Hunter.heading_for coin_1\n"
    "    entity backpack\n"
    "        Wallet\n"
    "    end\n"
    "end\n"
    "entity coin_1\n"
    "    Transform.position 2 0.5 0\n"
    "    Coin\n"
    "end\n"
    "entity coin_2\n"
    "    Transform.position 3.3 0.5 -2\n"
    "    Coin\n"
    "end\n"
    "entity coin_3\n"
    "    Transform.position 9 0.5 9\n"
    "    Coin\n"
    "end\n"
    "entity windmill\n"
    "    Transform.position -4 2 0\n"
    "    Windmill\n"
    "end\n";

constexpr int kTicksPerSecond = 60;
constexpr int kSaveFormat = 1;  // the game's own number of its save format

// A game: its world, physics and scene, made from the level.
struct Game {
    poligon::PhysicsWorld physics;
    flecs::world world;
    std::unique_ptr<poligon::Scene> scene;

    Game() {
        poligon::RegisterEngineTypes(world);
        poligon::SceneServices services;
        services.physics = &physics;
        scene = std::make_unique<poligon::Scene>(world, services);  // first: it registers EntityRef
        world.component<Hunter>("Hunter").member("heading_for", &Hunter::heading_for);
        world.component<Wallet>("Wallet").member("coins", &Wallet::coins);
        world.component<Coin>("Coin").member("taken", &Coin::taken);
        world.component<Windmill>("Windmill").member("turns_per_second", &Windmill::turns_per_second);
        world.component<GameClock>("GameClock").member("seconds", &GameClock::seconds);
        scene->RegisterComponent<Hunter>();
        scene->RegisterComponent<Wallet>();
        scene->RegisterComponent<Coin>();
        scene->RegisterComponent<Windmill>();
        // Coins within a meter of the player are taken into the backpack; the player heads for the next one.
        world.system<Coin, const poligon::WorldTransform>("PickUp").kind(flecs::OnUpdate).each([this](flecs::entity coin, Coin& state, const poligon::WorldTransform& place) {
            const flecs::entity player = scene->FindEntityByPath("player");
            if (state.taken || !player) {
                return;
            }
            const glm::dvec3 feet = player.get<poligon::WorldTransform>().position;
            if (glm::length(glm::dvec2(place.position.x - feet.x, place.position.z - feet.z)) < 1.0) {
                state.taken = true;
                scene->FindEntityByPath("player/backpack").get_mut<Wallet>().coins += 1;
                const flecs::entity next = scene->FindEntityByPath(coin.name() == "coin_1" ? "coin_2" : "coin_3");
                player.get_mut<Hunter>().heading_for = poligon::EntityRef{next.id()};
            }
        });
        // The windmill turns by game time: it needs nothing saved.
        world.system<poligon::Transform, const Windmill>("Turn").kind(flecs::OnUpdate).each([this](poligon::Transform& transform, const Windmill& windmill) {
            const double angle = world.get<GameClock>().seconds * windmill.turns_per_second * 6.283185307179586;
            transform.rotation = glm::angleAxis(static_cast<float>(angle), glm::vec3(0.0f, 0.0f, 1.0f));
        });
        world.set<GameClock>({});
        std::string error;
        if (!scene->LoadEntitiesFromText(kLevel, error)) {
            std::fprintf(stderr, "example_save_game: %s\n", error.c_str());
        }
    }
    ~Game() { scene.reset(); }

    // One tick: the game's input (walk towards the coin it heads for), then the systems.
    void Tick(std::int64_t tick) {
        world.set<GameClock>({static_cast<double>(tick) / kTicksPerSecond});
        const flecs::entity player = scene->FindEntityByPath("player");
        const flecs::entity target = player.get<Hunter>().heading_for.Get(world);
        glm::vec3 walk(0.0f);
        if (target) {
            const glm::dvec3 to = target.get<poligon::Transform>().position - player.get<poligon::Transform>().position;
            const glm::vec3 flat(static_cast<float>(to.x), 0.0f, static_cast<float>(to.z));
            walk = glm::length(flat) > 0.1f ? glm::normalize(flat) * 2.0f : glm::vec3(0.0f);
        }
        player.get_mut<poligon::CharacterController>().walk_velocity = walk;
        world.progress(1.0f / kTicksPerSecond);
    }
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_save_game FOLDER\n");
        return 2;
    }
    const std::filesystem::path save_path = std::filesystem::path(argv[1]) / "example_save_game.sav";

    // Without a break.
    std::uint64_t whole_hash = 0;
    std::uint64_t whole_physics = 0;
    {
        Game game;
        for (std::int64_t tick = 0; tick < 240; ++tick) {
            game.Tick(tick);
        }
        whole_hash = poligon::HashWorldState(game.world);
        whole_physics = game.physics.HashState();
    }

    // 120 ticks, then a save of what the game chooses.
    std::string error;
    {
        Game game;
        for (std::int64_t tick = 0; tick < 120; ++tick) {
            game.Tick(tick);
        }
        std::vector<flecs::entity> coins;
        for (const char* name : {"coin_1", "coin_2", "coin_3"}) {
            coins.push_back(game.scene->FindEntityByPath(name));
        }
        poligon::SaveFile save;
        save.version = kSaveFormat;
        save.Set("tick", "120\n");
        save.Set("player", game.scene->SaveEntities({game.scene->FindEntityByPath("player")}, {}));
        save.Set("coins", game.scene->SaveEntities(coins, {"Coin"}));
        save.Set("physics", game.physics.SaveState());
        if (!poligon::WriteSaveFile(save_path, save, error)) {
            std::fprintf(stderr, "example_save_game: %s\n", error.c_str());
            return 1;
        }
        std::printf("saved at tick 120 to %s; the player's part:\n%s", save_path.string().c_str(), save.Find("player")->c_str());
    }

    // A world made anew from the level, the save put on it, and the other 120 ticks.
    std::uint64_t loaded_hash = 0;
    std::uint64_t loaded_physics = 0;
    {
        Game game;
        poligon::SaveFile save;
        if (!poligon::ReadSaveFile(save_path, kSaveFormat, {}, save, error) || save.Find("player") == nullptr || save.Find("coins") == nullptr ||
            save.Find("physics") == nullptr || save.Find("tick") == nullptr) {
            std::fprintf(stderr, "example_save_game: %s\n", error.empty() ? "a section is missing" : error.c_str());
            return 1;
        }
        if (!game.scene->ApplyEntities(*save.Find("player"), error) || !game.scene->ApplyEntities(*save.Find("coins"), error)) {
            std::fprintf(stderr, "example_save_game: %s\n", error.c_str());
            return 1;
        }
        game.scene->CreateParts();  // the bodies and the character, for the physics state
        if (!game.physics.LoadState(*save.Find("physics"), error)) {
            std::fprintf(stderr, "example_save_game: %s\n", error.c_str());
            return 1;
        }
        const std::int64_t first = std::stoll(*save.Find("tick"));
        for (std::int64_t tick = first; tick < 240; ++tick) {
            game.Tick(tick);
        }
        loaded_hash = poligon::HashWorldState(game.world);
        loaded_physics = game.physics.HashState();
        std::printf("physics brought back exactly: %s; coins in the backpack: %d\n", game.physics.WasLastLoadExact() ? "yes" : "no",
                    game.scene->FindEntityByPath("player/backpack").get<Wallet>().coins);
    }
    std::printf("state hash without a break %016llx, saved and loaded %016llx\n", static_cast<unsigned long long>(whole_hash),
                static_cast<unsigned long long>(loaded_hash));
    std::printf("physics hash without a break %016llx, saved and loaded %016llx\n", static_cast<unsigned long long>(whole_physics),
                static_cast<unsigned long long>(loaded_physics));
    return whole_hash == loaded_hash && whole_physics == loaded_physics ? 0 : 1;
}
