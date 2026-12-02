// Tools for save games: save files (sections, safe writing, versions and migrations, base64), a scene's
// chosen entities saved and put back in place, a whole state dump read back to the same text, the state
// of particles, trampled paths and physics, and games that start at a tick other than 0.
// Usage: save_game_test OUTPUT_FOLDER
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "poligon/core/game_loop.h"
#include "poligon/core/input.h"
#include "poligon/core/save_file.h"
#include "poligon/ecs/state_dump.h"
#include "poligon/physics/physics.h"
#include "poligon/scene/scene.h"
#include "poligon/world/particles.h"
#include "poligon/world/trample.h"
#include "test_support.h"

namespace fs = std::filesystem;

namespace {

using test::Expect;

bool Contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

std::string ReadText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void TestSaveFiles(const fs::path& folder) {
    poligon::SaveFile file;
    file.version = 2;
    file.Set("player", "entity player\n    Transform.position 1 2 3\nend\n");
    file.Set("notes", "no line break at the end");
    file.Set("empty", "");
    const std::string text = poligon::WriteSaveFileText(file);
    Expect(Contains(text, "poligon-save 1\nversion 2\nsection player 3\nentity player\n"), "a save file: header, version, sections with their line counts");
    poligon::SaveFile read;
    std::string error;
    Expect(poligon::ParseSaveFileText(text, read, error) && read.version == 2 && read.sections.size() == 3 && *read.Find("player") == *file.Find("player") &&
               *read.Find("notes") == "no line break at the end\n" && read.Find("empty")->empty(),
           "it reads back, sections in order");
    file.Set("player", "changed\n");
    Expect(file.sections[0].first == "player" && *file.Find("player") == "changed\n", "Set replaces a section where it stands");
    Expect(!poligon::ParseSaveFileText("poligon-save 1\nversion 1\nsection a 3\nx\n", read, error) && Contains(error, "ends before its 3 lines"),
           "a section cut short is an error");
    Expect(!poligon::ParseSaveFileText("hello\n", read, error) && Contains(error, "line 1"), "a file that is no save");

    // Written safely, read with migrations.
    const fs::path path = folder / "save_game_test.sav";
    poligon::SaveFile old;
    old.version = 1;
    old.Set("gold", "17\n");
    Expect(poligon::WriteSaveFile(path, old, error) && !fs::exists(fs::path(path.string() + ".tmp")), "written, no temporary file left");
    old.Set("gold", "18\n");
    Expect(poligon::WriteSaveFile(path, old, error) && Contains(ReadText(path), "18"), "written again over the old one");
    std::map<int, poligon::SaveMigration> migrations;
    migrations[1] = [](poligon::SaveFile& f, std::string&) {
        f.Set("coins", *f.Find("gold"));  // version 2 calls gold coins
        f.Remove("gold");
        f.version = 2;
        return true;
    };
    migrations[2] = [](poligon::SaveFile& f, std::string&) {
        f.Set("difficulty", "normal\n");
        f.version = 3;
        return true;
    };
    poligon::SaveFile migrated;
    Expect(poligon::ReadSaveFile(path, 3, migrations, migrated, error) && migrated.version == 3 && *migrated.Find("coins") == "18\n" &&
               migrated.Find("gold") == nullptr && *migrated.Find("difficulty") == "normal\n",
           "an older save is brought up to the game's version, one step at a time");
    Expect(!poligon::ReadSaveFile(path, 3, {}, migrated, error) && Contains(error, "no way from version 1 to 2"), "a missing migration is an error");
    Expect(!poligon::ReadSaveFile(path, 0, {}, migrated, error) && Contains(error, "newer game"), "a save of a newer game is an error");
    poligon::SaveFile bad_name;
    bad_name.Set("two words", "x\n");
    Expect(!poligon::WriteSaveFile(path, bad_name, error) && Contains(ReadText(path), "18"), "a bad section name writes nothing");

    // Base64.
    bool all_back = true;
    for (int length = 0; length < 9; ++length) {
        std::vector<std::uint8_t> bytes;
        for (int i = 0; i < length; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(i * 73 + 250));
        }
        std::vector<std::uint8_t> back;
        all_back = all_back && poligon::DecodeBase64(poligon::EncodeBase64(bytes.data(), bytes.size()), back) && back == bytes;
    }
    std::vector<std::uint8_t> back;
    Expect(all_back && poligon::EncodeBase64("Man", 3) == "TWFu" && poligon::EncodeBase64("M", 1) == "TQ==", "base64 there and back");
    Expect(!poligon::DecodeBase64("TQ=", back) && !poligon::DecodeBase64("T!==", back), "text that is no base64");
}

// A game's components for the scene's part.
struct Wallet {
    int coins = 0;
    float weight = 1.0f;
};
struct Coin {
    bool taken = false;
};
struct Pointer {
    poligon::EntityRef at;
};

const char* kChest =
    "poligon-prefab 1\n"
    "entity chest\n"
    "    Wallet.coins 5\n"
    "    entity lid\n"
    "        Coin\n"
    "    end\n"
    "end\n";

const char* kLevel =
    "entity player\n"
    "    Transform.position 1 0 0\n"
    "    Wallet.coins 3\n"
    "    Pointer.at chest_1\n"
    "    entity backpack\n"
    "        Wallet\n"
    "    end\n"
    "    entity hat\n"
    "        Coin\n"
    "    end\n"
    "end\n"
    "entity chest_1\n"
    "    prefab chest\n"
    "end\n"
    "entity coin_1\n"
    "    Coin\n"
    "end\n";

struct SceneRun {
    flecs::world world;
    std::unique_ptr<poligon::Scene> scene;
    SceneRun() {
        poligon::RegisterEngineTypes(world);
        scene = std::make_unique<poligon::Scene>(world, poligon::SceneServices{});
        world.component<Wallet>("Wallet").member("coins", &Wallet::coins).member("weight", &Wallet::weight);
        world.component<Coin>("Coin").member("taken", &Coin::taken);
        world.component<Pointer>("Pointer").member("at", &Pointer::at);
        scene->RegisterComponent<Wallet>();
        scene->RegisterComponent<Coin>();
        scene->RegisterComponent<Pointer>();
        scene->SetPrefabSource([](const std::string& name, std::string& text) {
            text = kChest;
            return name == "chest";
        });
        std::string error;
        if (!scene->LoadEntitiesFromText(kLevel, error)) {
            std::printf("FAIL: the level does not load: %s\n", error.c_str());
            ++test::failure_count;
        }
    }
    ~SceneRun() { scene.reset(); }
    flecs::entity Find(const char* path) const { return scene->FindEntityByPath(path); }
};

void TestSceneEntities() {
    SceneRun run;
    poligon::Scene& scene = *run.scene;
    std::string error;
    // The state to save: changed from the level.
    run.Find("player").get_mut<Wallet>().coins = 9;
    run.Find("player").get_mut<Wallet>().weight = 2.5f;
    run.Find("player/backpack").get_mut<Wallet>().coins = 4;
    run.Find("chest_1").get_mut<Wallet>().coins = 1;
    run.Find("chest_1/lid").get_mut<Coin>().taken = true;
    run.Find("coin_1").get_mut<Coin>().taken = true;
    const flecs::entity sword = scene.CreateEntity("sword");
    sword.child_of(run.Find("player"));
    sword.set<Pointer>({poligon::EntityRef{run.Find("coin_1").id()}});
    const std::string saved = scene.SaveEntities({run.Find("player"), run.Find("chest_1")}, {});
    const std::string coins = scene.SaveEntities({run.Find("coin_1"), run.Find("player/hat")}, {"Coin"});
    Expect(Contains(saved, "entity player\n    Transform.position 1 0 0\n    Wallet.coins 9\n    Wallet.weight 2.5\n    Pointer.at chest_1\n"),
           "an entity is saved as a level has it, references by path");
    Expect(Contains(saved, "entity chest_1\n    prefab chest\n    Wallet.coins 1\n    child lid\n        Coin.taken 1\n    end\nend\n"),
           "one made from a prefab: what differs from it");
    Expect(Contains(saved, "    entity sword\n        Pointer.at coin_1\n    end\n"), "its children inside it");
    Expect(Contains(coins, "components Coin\nentity coin_1\n    Coin.taken 1\nend\nparent player\ncomponents Coin\nentity hat\n    Coin\nend\n"),
           "only some components: \"components\", and \"parent\" for one under another");

    // Everything changed after the save; then the save put back.
    const flecs::entity player_id = run.Find("player");
    const flecs::entity backpack_id = run.Find("player/backpack");
    player_id.get_mut<Wallet>().coins = 100;
    player_id.get_mut<Wallet>().weight = 1.0f;
    player_id.remove<Pointer>();
    player_id.add<Coin>();
    scene.DestroyEntity(run.Find("player/sword"));
    scene.CreateEntity("junk").child_of(player_id);
    run.Find("chest_1").get_mut<Wallet>().coins = 50;
    run.Find("chest_1/lid").get_mut<Coin>().taken = false;
    run.Find("coin_1").get_mut<Coin>().taken = false;
    run.Find("player/hat").get_mut<Coin>().taken = true;
    Expect(scene.ApplyEntities(saved, error), "the save is put back");
    if (!error.empty()) {
        std::printf("  %s\n", error.c_str());
    }
    Expect(run.Find("player") == player_id && run.Find("player/backpack") == backpack_id, "entities there keep their numbers");
    Expect(player_id.get<Wallet>().coins == 9 && player_id.get<Wallet>().weight == 2.5f && player_id.has<Pointer>() && !player_id.has<Coin>(),
           "values, a component taken away since and one added since are as saved");
    Expect(run.Find("player/backpack").get<Wallet>().coins == 4, "a child's values");
    Expect(run.Find("player/sword") && !run.Find("player/junk"), "a child gone since is made, one made since goes");
    Expect(run.Find("player/sword").get<Pointer>().at.Get(run.world) == run.Find("coin_1") &&
               player_id.get<Pointer>().at.Get(run.world) == run.Find("chest_1"),
           "references point where the saved ones did");
    Expect(run.Find("chest_1").get<Wallet>().coins == 1 && run.Find("chest_1/lid").get<Coin>().taken, "a prefab's entity and its part");
    Expect(run.Find("coin_1").get<Coin>().taken == false && !run.Find("player/hat").get<Coin>().taken,
           "what this save did not hold is left alone (the coin), what it held is as saved (the hat, a child of the player)");
    run.Find("player/hat").get_mut<Coin>().taken = true;
    Expect(scene.ApplyEntities(coins, error) && run.Find("coin_1").get<Coin>().taken && !run.Find("player/hat").get<Coin>().taken,
           "only the components named are put back");
    run.Find("player/hat").get_mut<Coin>().taken = false;
    Expect(scene.SaveEntities({run.Find("player"), run.Find("chest_1")}, {}) == saved, "saved again it is the same text");

    // Into a scene that has not got them: made where their paths say.
    SceneRun fresh;
    scene.DestroyEntity(fresh.Find("player"));  // (another scene's: nothing happens)
    fresh.scene->DestroyEntity(fresh.Find("player"));
    fresh.scene->DestroyEntity(fresh.Find("chest_1"));
    Expect(fresh.scene->ApplyEntities(saved, error) && fresh.Find("player/sword") && fresh.Find("chest_1/lid") &&
               fresh.scene->GetPrefab(fresh.Find("chest_1")) == "chest" && fresh.Find("chest_1").get<Wallet>().coins == 1,
           "entities the scene has not got are made, from their prefab");
    if (!error.empty()) {
        std::printf("  %s\n", error.c_str());
    }
    Expect(fresh.scene->SaveEntities({fresh.Find("player"), fresh.Find("chest_1")}, {}) == saved, "and save to the same text");

    // Errors name the line and change nothing that comes after.
    Expect(!scene.ApplyEntities("parent nowhere\nentity x\nend\n", error) && Contains(error, "line 2") && Contains(error, "nowhere"),
           "a parent that is not there");
    Expect(!scene.ApplyEntities("components Gold\nentity coin_1\nend\n", error) && Contains(error, "Gold"), "a component that is none");
    Expect(!scene.ApplyEntities("entity chest_1\n    prefab barrel\nend\n", error) && Contains(error, "cannot change an entity's prefab"),
           "another prefab");
    Expect(!scene.ApplyEntities("entity coin_1\n    Coin.taken maybe\nend\n", error) && Contains(error, "line 2"), "a wrong value");
}

void TestStateDump() {
    SceneRun run;
    run.scene->CreateEntity("made_later").set<Coin>({true});
    run.scene->DestroyEntity(run.Find("coin_1"));
    run.scene->CreateEntity("reused");  // its id is coin_1's, a generation on
    for (int tick = 0; tick < 3; ++tick) {
        run.world.progress(1.0f / 60.0f);
    }
    const std::string dump = poligon::DumpWorldStateToJson(run.world);
    SceneRun other;
    std::string error;
    Expect(poligon::LoadWorldStateFromJson(other.world, dump, error), "a state dump loads into another world of the same program");
    if (!error.empty()) {
        std::printf("  %s\n", error.c_str());
    }
    const std::string again = poligon::DumpWorldStateToJson(other.world);
    Expect(again == dump, "and dumps to the same text: ids, generations, names, parents, values");
    if (again != dump) {
        size_t at = 0;
        while (at < dump.size() && at < again.size() && dump[at] == again[at]) {
            ++at;
        }
        std::printf("  differs at byte %zu: ...%s... / ...%s...\n", at, dump.substr(at > 60 ? at - 60 : 0, 120).c_str(), again.substr(at > 60 ? at - 60 : 0, 120).c_str());
    }
    Expect(other.Find("player/backpack") && other.Find("chest_1/lid") && !other.Find("coin_1"), "the scene finds them by path");
    Expect(!poligon::LoadWorldStateFromJson(other.world, "{\"entities\": [", error), "broken JSON is an error");
    Expect(!poligon::LoadWorldStateFromJson(other.world, "{\"entities\": [{\"id\": 900, \"generation\": 0, \"components\": {\"Gold\": {}}}], \"singletons\": {}}", error) &&
               Contains(error, "Gold"),
           "a component the program has not got is named");
}

void TestModules() {
    std::string error;
    // Particles: saved and loaded, the same from there on.
    poligon::ParticleEmitter rain(poligon::MakeRainSettings(0.2f, glm::vec2(1.0f, 0.0f)), 7);
    rain.SetPosition(glm::dvec3(100.0, 5.0, -3.0));
    for (int i = 0; i < 90; ++i) {
        rain.Update(1.0f / 60.0f);
    }
    poligon::ParticleEmitter copy(poligon::MakeRainSettings(0.2f, glm::vec2(1.0f, 0.0f)), 99);
    Expect(copy.LoadState(rain.SaveState(), error) && copy.HashState() == rain.HashState() && rain.GetParticleCount() > 100,
           "particles: the loaded emitter is the saved one");
    for (int i = 0; i < 60; ++i) {
        rain.Update(1.0f / 60.0f);
        copy.Update(1.0f / 60.0f);
    }
    Expect(copy.HashState() == rain.HashState(), "and goes on the same");
    Expect(!copy.LoadState("poligon-particles 1\nposition 1 2\n", error) && Contains(error, "line 2"), "a wrong particle state names the line");

    // Trampled paths.
    poligon::TrampleMap paths(64.0f, 128);
    paths.SetRememberOutside(true);
    paths.Trample(glm::dvec2(3.0, 4.0), 1.5f, 0.6f);
    paths.Recenter(glm::dvec2(80.0, 0.0));  // the path is remembered outside
    paths.Trample(glm::dvec2(81.0, 2.0), 1.0f, 0.9f);
    paths.Recover(0.01f);
    poligon::TrampleMap loaded(64.0f, 128);
    Expect(loaded.LoadState(paths.SaveState(), error) && loaded.GetBytes() == paths.GetBytes() && loaded.GetRememberedCount() == paths.GetRememberedCount() &&
               paths.GetRememberedCount() > 0,
           "trampled paths: the grid and what is remembered outside it");
    paths.Recenter(glm::dvec2(0.0, 0.0));
    loaded.Recenter(glm::dvec2(0.0, 0.0));
    Expect(loaded.GetBytes() == paths.GetBytes() && std::abs(loaded.GetValue(glm::dvec2(3.0, 4.0)) - paths.GetValue(glm::dvec2(3.0, 4.0))) < 1e-6f &&
               paths.GetValue(glm::dvec2(3.0, 4.0)) > 0.3f,
           "and the remembered path comes back the same");
    poligon::TrampleMap other_size(32.0f, 128);
    Expect(!other_size.LoadState(paths.SaveState(), error) && Contains(error, "this one has"), "a map of another size is an error");

    // Physics into a world that is not made the same way: the bodies' values, not Jolt's whole state.
    poligon::PhysicsWorld first;
    poligon::BodySettings ground;
    first.AddBox(glm::vec3(20.0f, 0.5f, 20.0f), ground);
    poligon::BodySettings falling;
    falling.dynamic = true;
    falling.position = glm::dvec3(0.0, 4.0, 0.0);
    const poligon::BodyHandle box = first.AddBox(glm::vec3(0.5f), falling);
    for (int i = 0; i < 30; ++i) {
        first.Step(1.0f / 60.0f);
    }
    const std::string state = first.SaveState();
    poligon::PhysicsWorld same;
    same.AddBox(glm::vec3(20.0f, 0.5f, 20.0f), ground);
    same.AddBox(glm::vec3(0.5f), falling);
    Expect(same.LoadState(state, error) && same.WasLastLoadExact() && same.HashState() == first.HashState(), "physics into the same world: exactly");
    poligon::PhysicsWorld different;
    different.AddBox(glm::vec3(20.0f, 0.5f, 20.0f), ground);
    different.AddBox(glm::vec3(0.5f), falling);
    different.AddSphere(0.3f, falling);  // one more: Jolt's state of the world does not fit
    std::vector<std::string> skipped;
    Expect(different.LoadState(state, error, &skipped) && !different.WasLastLoadExact() && different.GetPosition(box) == first.GetPosition(box) &&
               different.GetVelocity(box) == first.GetVelocity(box) && skipped.empty(),
           "into another world: each body where it was, moving as it was");
    poligon::PhysicsWorld smaller;
    smaller.AddBox(glm::vec3(20.0f, 0.5f, 20.0f), ground);
    Expect(smaller.LoadState(state, error, &skipped) && skipped.size() == 1 && skipped[0] == "body 2", "a body the world has not got is passed over and named");
    Expect(!smaller.LoadState("poligon-physics 1\nwheel 3\n", error) && Contains(error, "line 2"), "a wrong physics state names the line");
}

// A run that starts at tick 120: the loop counts from there, the input's recording says so, and a replay of
// a whole recording started there takes the values it has at that tick.
struct CountingGame : poligon::Game {
    std::vector<std::int64_t> ticks;
    std::vector<double> times;
    void FixedUpdate(poligon::GameLoop&, const poligon::TickInfo& tick) override {
        ticks.push_back(tick.tick_index);
        times.push_back(tick.time_seconds);
    }
    void Render(poligon::GameLoop&, const poligon::FrameInfo&) override {}
};

void TestFirstTick(const fs::path& folder) {
    const std::string whole = (folder / "save_game_test_whole.txt").string();
    std::string error;
    {
        poligon::Input input;
        const poligon::InputAction move = input.AddAction("move");
        input.UseManualDevices();
        input.BindKey(move, poligon::Key::D);
        Expect(input.StartRecording(whole.c_str(), 60, error), "a whole recording starts");
        for (int tick = 0; tick < 200; ++tick) {
            poligon::InputDeviceState state;
            state.keys[static_cast<int>(poligon::Key::D)] = tick >= 100 && tick < 150;
            input.SetDeviceState(state);
            input.AdvanceTick(tick);
        }
        input.FinishRecording();
    }
    poligon::Input input;
    const poligon::InputAction move = input.AddAction("move");
    input.SetFirstTick(120);
    const std::string later = (folder / "save_game_test_later.txt").string();
    Expect(input.StartReplay(whole.c_str(), 60, error) && input.StartRecording(later.c_str(), 60, error), "a replay and a recording from tick 120");
    poligon::GameLoopConfig config;
    config.headless = true;
    config.max_ticks = 40;
    config.first_tick = 120;
    config.input = &input;
    config.escape_quits = false;
    CountingGame game;
    float at_120 = -1.0f;
    struct Watch : CountingGame {
        poligon::Input* input = nullptr;
        poligon::InputAction move;
        float* at_120 = nullptr;
        void FixedUpdate(poligon::GameLoop& loop, const poligon::TickInfo& tick) override {
            CountingGame::FixedUpdate(loop, tick);
            if (tick.tick_index == 120) {
                *at_120 = input->GetValue(move);
            }
        }
    } watch;
    watch.input = &input;
    watch.move = move;
    watch.at_120 = &at_120;
    poligon::GameLoop loop(config);
    const poligon::GameLoopResult result = loop.Run(watch);
    input.FinishRecording();
    Expect(result.tick_count == 40 && watch.ticks.front() == 120 && watch.ticks.back() == 159 && std::abs(watch.times.front() - 2.0) < 1e-12,
           "the loop counts from the first tick, game time with it");
    Expect(at_120 == 1.0f, "a whole recording replayed from tick 120 holds the value it had there");
    const std::string text = ReadText(later);
    Expect(Contains(text, "ticks_per_second 60\nfirst_tick 120\n") && Contains(text, "tick 120 move=1\n") && Contains(text, "end 160\n"),
           "the recording of such a run says where it starts");
    poligon::Input from_zero;
    from_zero.AddAction("move");
    Expect(!from_zero.StartReplay(later.c_str(), 60, error) && Contains(error, "starts at tick 0"), "it cannot be replayed from tick 0");
}

} // namespace

int main(int argc, char** argv) {
    const fs::path folder = argc > 1 ? fs::path(argv[1]) : fs::path(".");
    TestSaveFiles(folder);
    TestSceneEntities();
    TestStateDump();
    TestModules();
    TestFirstTick(folder);
    return test::ExitCode();
}
