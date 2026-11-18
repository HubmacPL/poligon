// The scene without a window: bodies that fall, a character that walks, places under parents,
// levels and prefabs as text (written back the same, values exact), errors that name the line,
// and two runs from the same text giving the same state.
#include <cmath>
#include <cstdio>
#include <string>

#include "poligon/ecs/state_dump.h"
#include "poligon/physics/physics.h"
#include "poligon/scene/scene.h"
#include "poligon/scene/scene_level.h"
#include "test_support.h"

namespace {

using test::Expect;

const char* kCratePrefab =
    "poligon-prefab 1\n"
    "entity crate\n"
    "ShapeRenderer.color 0.6 0.4 0.2 1\n"
    "RigidBody.kind Dynamic\n"
    "RigidBody.mass 20\n"
    "Collider\n"
    "end\n";

const char* kLevel =
    "poligon-level 1\n"
    "terrain.seed 3\n"
    "\n"
    "entity ground\n"
    "    Transform.position 0 -0.5 0\n"
    "    Transform.scale 40 1 40\n"
    "    ShapeRenderer\n"
    "    RigidBody\n"
    "    Collider\n"
    "end\n"
    "entity crate_1\n"
    "    prefab crate\n"
    "    Transform.position 0 3 0\n"
    "end\n"
    "entity walker\n"
    "    Transform.position 5 0.05 0\n"
    "    CharacterController.walk_velocity 1 0 0\n"
    "    entity lamp\n"
    "        Transform.position 0 2 0\n"
    "        Light.color 1 0.8 0.5 1\n"
    "        Light.range 7.25\n"
    "    end\n"
    "end\n";

struct Run {
    poligon::PhysicsWorld physics;
    flecs::world world;
    std::unique_ptr<poligon::Scene> scene;
    poligon::Level level;

    Run() {
        poligon::RegisterEngineTypes(world);
        poligon::SceneServices services;
        services.physics = &physics;
        scene = std::make_unique<poligon::Scene>(world, services);
        scene->SetPrefabSource([](const std::string& name, std::string& text) {
            if (name != "crate") {
                return false;
            }
            text = kCratePrefab;
            return true;
        });
    }
    ~Run() { scene.reset(); }
    void Tick(int count) {
        for (int i = 0; i < count; ++i) {
            world.progress(1.0f / 60.0f);
        }
    }
};

} // namespace

int main() {
    // --- A level read, run and written back ---
    Run run;
    std::string error;
    Expect(poligon::ParseSceneLevel(kLevel, *run.scene, run.level, error), "the level with entity blocks is read");
    if (!error.empty()) {
        std::printf("  %s\n", error.c_str());
    }
    Expect(run.level.terrain.seed == 3, "the level's own lines still reach ParseLevel");
    const flecs::entity crate = run.scene->FindEntity("crate_1");
    const flecs::entity walker = run.scene->FindEntity("walker");
    const flecs::entity lamp = run.scene->FindEntity("lamp");
    Expect(crate && walker && lamp, "FindEntity finds entities by name, children too");
    Expect(crate.has<poligon::RigidBody>() && crate.get<poligon::RigidBody>().mass == 20.0f && crate.has<poligon::Collider>(),
           "the crate has its prefab's components");
    Expect(run.scene->GetPrefab(crate) == "crate", "the crate remembers its prefab");
    Expect(lamp.parent() == walker, "a block inside a block is a child");

    const std::string saved_before = run.scene->SaveEntities();
    run.Tick(120);
    const glm::dvec3 crate_at = crate.get<poligon::Transform>().position;
    std::printf("  after 2 s: crate at (%.4f %.4f %.4f)\n", crate_at.x, crate_at.y, crate_at.z);
    Expect(std::abs(crate_at.y - 0.5) < 0.05 && std::abs(crate_at.x) < 0.01, "the dynamic crate fell onto the ground and rests on it");
    const glm::dvec3 walker_at = walker.get<poligon::Transform>().position;
    std::printf("  after 2 s: walker at (%.4f %.4f %.4f), on ground %d\n", walker_at.x, walker_at.y, walker_at.z,
                walker.get<poligon::CharacterController>().on_ground ? 1 : 0);
    Expect(walker_at.x > 6.7 && walker_at.x < 7.1 && walker.get<poligon::CharacterController>().on_ground,
           "the character walked 1 m/s along x on the ground");
    const poligon::WorldTransform& lamp_world = lamp.get<poligon::WorldTransform>();
    Expect(glm::length(lamp_world.position - (walker_at + glm::dvec3(0, 2, 0))) < 1e-9, "the lamp follows its parent");

    // Written back: the crate only with what differs from its prefab, Collider alone on the ground.
    std::printf("%s", saved_before.c_str());
    Expect(saved_before.find("entity crate_1\n    prefab crate\n    Transform.position 0 3 0\nend\n") != std::string::npos,
           "an entity from a prefab is written with its prefab and what differs from it");
    Expect(saved_before.find("\n    Collider\n") != std::string::npos && saved_before.find("\n    entity lamp\n") != std::string::npos,
           "a component with its defaults is written alone, a child inside its parent");
    Expect(saved_before.find("\n        Light.range 7.25\n") != std::string::npos && saved_before.find("Light.intensity") == std::string::npos,
           "only members that differ from the defaults are written");

    // --- The same text twice gives the same state ---
    {
        Run first;
        Run second;
        Expect(first.scene->LoadEntitiesFromText(saved_before, error) && second.scene->LoadEntitiesFromText(saved_before, error),
               "the written blocks read back");
        Expect(first.scene->SaveEntities() == saved_before, "read back and written again, the text is the same");
        first.Tick(90);
        second.Tick(90);
        Expect(poligon::DumpWorldStateToJson(first.world) == poligon::DumpWorldStateToJson(second.world),
               "two scenes from the same text are identical after 90 ticks");
    }

    // --- Values exact, member by member ---
    {
        Run values;
        const flecs::entity probe = values.scene->CreateEntity("probe");
        Expect(values.scene->SetMemberFromText(probe, "Transform.position", "0.1 123456.789012345678 -7", error),
               "a member is set from text");
        Expect(values.scene->SetMemberFromText(probe, "Transform.position.y", "2.5", error), "a member's part is set from text");
        Expect(!values.scene->SetMemberFromText(probe, "Transform.position", "1 2", error) && error == "too few values",
               "too few values are an error");
        Expect(probe.get<poligon::Transform>().position.x == 0.1 && probe.get<poligon::Transform>().position.y == 2.5,
               "a wrong value changes nothing");
        values.scene->SetMemberFromText(probe, "Transform.position", "0.1 123456.789012345678 -7", error);
        const std::vector<std::string> lines =
            values.scene->GetComponentLines(probe, values.world.component<poligon::Transform>().id(), true);
        Expect(lines.size() == 1, "only the changed member is a line");
        Run back;
        const flecs::entity copy = back.scene->CreateEntity();
        std::string key = lines.empty() ? "" : lines[0].substr(0, lines[0].find(' '));
        std::string value = lines.empty() ? "" : lines[0].substr(lines[0].find(' ') + 1);
        back.scene->SetMemberFromText(copy, key, value, error);
        Expect(copy.get<poligon::Transform>().position == probe.get<poligon::Transform>().position, "a double read back is the same to the bit");
        Expect(values.scene->CreateEntity("probe").name() == "probe_2", "a taken name gets _2");
    }

    // --- Errors name the line ---
    {
        Run bad;
        Expect(!bad.scene->LoadEntitiesFromText("entity a\nTransfrom.position 1 2 3\nend\n", error) && error.find("line 2") == 0 &&
                   error.find("Transfrom") != std::string::npos,
               "an unknown component is an error naming the line");
        Expect(!bad.scene->LoadEntitiesFromText("entity a\nRigidBody.kind Floating\nend\n", error) && error.find("line 2") == 0,
               "a wrong enum value is an error naming the line");
        Expect(!bad.scene->LoadEntitiesFromText("entity a\nTransform.position 1 2 3\n", error) && error.find("line 1") == 0 &&
                   error.find("end") != std::string::npos,
               "a block without its end is an error");
        Expect(!bad.scene->LoadEntitiesFromText("entity a\nprefab barrel\nend\n", error) && error.find("barrel") != std::string::npos,
               "a missing prefab is an error naming it");
        std::printf("  errors read: %s\n", error.c_str());
    }

    // --- Spawn and destroy ---
    {
        Run spawning;
        const flecs::entity spawned = spawning.scene->Spawn("crate", poligon::Transform({1.0, 2.0, 3.0}), error, "box");
        Expect(spawned && spawned.get<poligon::Transform>().position == glm::dvec3(1.0, 2.0, 3.0), "Spawn places a prefab");
        spawning.Tick(1);
        Expect(spawning.physics.GetBodyCount() == 1, "the spawned crate has a body");
        spawning.scene->DestroyEntity(spawned);
        spawning.Tick(1);
        Expect(spawning.physics.GetBodyCount() == 0, "destroying the entity removes its body");
    }
    return test::ExitCode();
}
