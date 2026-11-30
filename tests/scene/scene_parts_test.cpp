// The scene's triggers, paths and agents, navigation meshes, and input bindings as text; without a window.
#include <cmath>
#include <cstdio>
#include <string>

#include "poligon/core/input.h"
#include "poligon/ecs/state_dump.h"
#include "poligon/physics/physics.h"
#include "poligon/scene/scene.h"
#include "poligon/scene/scene_level.h"
#include "poligon/world/navigation.h"
#include "test_support.h"

namespace {

using test::Expect;

struct Run {
    poligon::PhysicsWorld physics;
    flecs::world world;
    std::unique_ptr<poligon::Scene> scene;
    explicit Run(const std::string& text) {
        poligon::RegisterEngineTypes(world);
        poligon::SceneServices services;
        services.physics = &physics;
        scene = std::make_unique<poligon::Scene>(world, services);
        std::string error;
        Expect(scene->LoadEntitiesFromText(text, error), "the entities are read");
        if (!error.empty()) {
            std::printf("  %s\n", error.c_str());
        }
    }
    ~Run() { scene.reset(); }
    void Tick(int count) {
        for (int i = 0; i < count; ++i) {
            world.progress(1.0f / 60.0f);
        }
    }
    glm::dvec3 Place(const char* name) { return scene->FindEntityByPath(name).get<poligon::WorldTransform>().position; }
};

void AddBox(std::vector<glm::dvec3>& triangles, const glm::dvec3& low, const glm::dvec3& high) {
    const glm::dvec3 c[8] = {{low.x, low.y, low.z},  {high.x, low.y, low.z},  {high.x, low.y, high.z},  {low.x, low.y, high.z},
                             {low.x, high.y, low.z}, {high.x, high.y, low.z}, {high.x, high.y, high.z}, {low.x, high.y, high.z}};
    for (const int i : {4, 7, 6, 4, 6, 5, 0, 1, 2, 0, 2, 3, 0, 4, 5, 0, 5, 1, 1, 5, 6, 1, 6, 2, 2, 6, 7, 2, 7, 3, 3, 7, 4, 3, 4, 0}) {
        triangles.push_back(c[i]);
    }
}

// A floor of 40 x 40 m with a wall across it that leaves a way at one end, and an island beside it.
poligon::NavMesh MakeMesh() {
    std::vector<glm::dvec3> all;
    AddBox(all, {1000.0, -1.0, 2000.0}, {1040.0, 0.0, 2040.0});
    AddBox(all, {1000.0, 0.0, 2019.5}, {1034.0, 3.0, 2020.5});
    AddBox(all, {1050.0, -1.0, 2000.0}, {1060.0, 0.0, 2010.0});
    poligon::NavMesh mesh;
    std::string error;
    Expect(poligon::BuildNavMesh(
               poligon::NavMeshSettings{}, {1000.0, -1.0, 2000.0}, {1060.0, 3.0, 2040.0},
               [&all](const glm::dvec3& low, const glm::dvec3& high, std::vector<glm::dvec3>& triangles) {
                   for (size_t i = 0; i < all.size(); i += 3) {
                       const glm::dvec3 a = glm::min(all[i], glm::min(all[i + 1], all[i + 2]));
                       const glm::dvec3 b = glm::max(all[i], glm::max(all[i + 1], all[i + 2]));
                       if (a.x <= high.x && b.x >= low.x && a.z <= high.z && b.z >= low.z) {
                           triangles.insert(triangles.end(), all.begin() + static_cast<std::ptrdiff_t>(i), all.begin() + static_cast<std::ptrdiff_t>(i) + 3);
                       }
                   }
               },
               mesh, error),
           "a navigation mesh is built");
    if (!error.empty()) {
        std::printf("  %s\n", error.c_str());
    }
    return mesh;
}

void TestNavigation() {
    const poligon::NavMesh mesh = MakeMesh();
    std::vector<glm::dvec3> corners;
    Expect(mesh.FindPath({1005.0, 0.0, 2010.0}, {1005.0, 0.0, 2030.0}, corners) && corners.size() >= 2 && std::fabs(corners.back().x - 1005.0) < 0.3 && std::fabs(corners.back().z - 2030.0) < 0.3,
           "there is a way around the wall");
    double farthest = 0.0;
    for (const glm::dvec3& corner : corners) {
        farthest = std::max(farthest, corner.x);
    }
    Expect(farthest > 1034.0, "through the gap at its end");
    Expect(!mesh.FindPath({1005.0, 0.0, 2010.0}, {1055.0, 0.0, 2005.0}, corners) && !corners.empty() && corners.back().x > 1035.0, "none to an island, but as near as can be");
    glm::dvec3 nearest;
    Expect(mesh.FindNearest({1010.0, 1.0, 2010.0}, 2.0f, nearest) && std::fabs(nearest.y) < 0.3 && !mesh.FindNearest({1100.0, 0.0, 2000.0}, 2.0f, nearest), "the nearest place on it");
    Expect(mesh.GetPolygonCount() > 3 && mesh.GetTriangles().size() >= 9, "its triangles");
    const std::vector<std::uint8_t> bytes = mesh.Save();
    poligon::NavMesh loaded;
    std::string error;
    Expect(loaded.Load(bytes.data(), bytes.size(), error) && loaded.Save() == bytes && loaded.GetPolygonCount() == mesh.GetPolygonCount(), "saved and loaded it is the same");
    Expect(MakeMesh().Save() == bytes, "built again it is the same to the byte");
    Expect(!loaded.Load(bytes.data(), bytes.size() / 2, error), "one that is cut short is an error");
    poligon::NavMeshSettings wrong;
    wrong.cell_size = 0.0f;
    Expect(!poligon::BuildNavMesh(wrong, {0, 0, 0}, {1, 1, 1}, [](const glm::dvec3&, const glm::dvec3&, std::vector<glm::dvec3>&) {}, loaded, error), "settings that make none");
}

void TestAgents() {
    const std::string text =
        "entity floor\n    Transform.position 1020 -0.5 2020\n    Transform.scale 40 1 40\n    RigidBody\n    Collider\nend\n"
        "entity wall\n    Transform.position 1017 1.5 2020\n    Transform.scale 34 3 1\n    RigidBody\n    Collider\nend\n"
        "entity walker\n    Transform.position 1005 0.05 2010\n    CharacterController\n    NavAgent.target 1005 0 2030\n    NavAgent.speed 4\nend\n"
        "entity ghost\n    Transform.position 1008 0 2010\n    NavAgent.target 1012 0 2010\n    NavAgent.speed 2\nend\n";
    const auto mesh = std::make_shared<const poligon::NavMesh>(MakeMesh());
    Run run(text);
    run.scene->SetNavMesh(mesh);
    run.Tick(60);
    const poligon::NavAgent ghost = run.scene->FindEntityByPath("ghost").get<poligon::NavAgent>();
    Expect(ghost.reachable && !ghost.arrived && std::fabs(run.Place("ghost").x - 1010.0) < 0.1, "an agent without a character goes by itself");
    run.Tick(60 * 25);
    Expect(run.scene->FindEntityByPath("walker").get<poligon::NavAgent>().arrived && glm::length(run.Place("walker") - glm::dvec3(1005.0, run.Place("walker").y, 2030.0)) < 0.6,
           "a character walks around the wall");
    Expect(run.scene->FindEntityByPath("ghost").get<poligon::NavAgent>().arrived, "and stops when it is there");
    Run again(text);
    again.scene->SetNavMesh(mesh);
    again.Tick(60 * 26);
    Expect(poligon::HashWorldState(again.world) == poligon::HashWorldState(run.world), "two runs are the same");
}

void TestPaths() {
    Run run(
        "entity way\n    Transform.position 10 0 0\n    Path\n    entity a\n    end\n    entity b\n        Transform.position 10 0 0\n    end\n    entity c\n        Transform.position 10 0 10\n    end\nend\n"
        "entity cart\n    PathFollower.path way\n    PathFollower.speed 5\n    PathFollower.loop 0\nend\n"
        "entity round\n    PathFollower.path ring\n    PathFollower.speed 4\nend\n"
        "entity ring\n    Path.closed 1\n    entity\n    end\n    entity\n        Transform.position 4 0 0\n    end\n    entity\n        Transform.position 4 0 4\n    end\n    entity\n        Transform.position 0 0 4\n    end\nend\n");
    Expect(run.scene->GetPathPoints(run.scene->FindEntityByPath("way")).size() == 3 && run.scene->GetPathPoints(run.scene->FindEntityByPath("ring")).size() == 5, "a path's points");
    run.Tick(60);
    Expect(glm::length(run.Place("cart") - glm::dvec3(15.0, 0.0, 0.0)) < 0.1, "along it at its speed");
    run.Tick(120);
    Expect(glm::length(run.Place("cart") - glm::dvec3(20.0, 0.0, 5.0)) < 0.1, "around its corner");
    run.Tick(120);
    Expect(glm::length(run.Place("cart") - glm::dvec3(20.0, 0.0, 10.0)) < 1e-6 && !run.scene->FindEntityByPath("cart").get<poligon::PathFollower>().moving, "it stops at the end");
    Expect(std::fabs(run.scene->FindEntityByPath("round").get<poligon::PathFollower>().distance - 4.0f) < 0.1f, "a closed one goes on (20 m of 16)");
    run.scene->FindEntityByPath("ring").ensure<poligon::Path>().smooth = true;
    const std::vector<glm::dvec3> curved = run.scene->GetPathPoints(run.scene->FindEntityByPath("ring"));
    Expect(curved.size() == 33 && curved[0] == curved[32] && curved[8] == glm::dvec3(4.0, 0.0, 0.0) && curved[4].z < -0.1, "a smooth one is curved through its points");
}

void TestTriggers() {
    Run run(
        "entity floor\n    Transform.position 0 -0.5 0\n    Transform.scale 60 1 60\n    RigidBody\n    Collider\nend\n"
        "entity gate\n    Transform.position 4 1 0\n    Trigger.half_size 1 1.5 1\nend\n"
        "entity ball\n    Transform.position 20 6 0\n    RigidBody.kind Dynamic\n    Collider\nend\n"
        "entity bowl\n    Transform.position 20 1 0\n    Trigger.shape Sphere\n    Trigger.radius 2\n    Trigger.characters 0\nend\n"
        "entity walker\n    Transform.position 0 0.05 0\n    CharacterController.walk_velocity 2 0 0\nend\n");
    int entered = 0;
    int left = 0;
    run.scene->SetTriggerHandler([&](flecs::entity trigger, flecs::entity other, bool in) {
        if (std::string(trigger.name().c_str()) == "gate" && std::string(other.name().c_str()) == "walker") {
            ++(in ? entered : left);
        }
    });
    int most = 0;
    int in_now = 0;
    int gone_now = 0;
    for (int i = 0; i < 240; ++i) {
        run.Tick(1);
        const poligon::Trigger& gate = run.scene->FindEntityByPath("gate").get<poligon::Trigger>();
        most = std::max(most, gate.inside);
        in_now += gate.entered;
        gone_now += gate.left;
    }
    Expect(entered == 1 && left == 1 && most == 1 && in_now == 1 && gone_now == 1, "a character goes in and out once");
    Expect(run.scene->FindEntityByPath("bowl").get<poligon::Trigger>().inside == 1, "a body falls into one and stays");
    const std::string saved = run.scene->SaveEntities();
    Expect(saved.find("Trigger.half_size 1 1.5 1") != std::string::npos, "they are saved");
}

void TestBindings() {
    poligon::Input input;
    const poligon::InputAction walk = input.AddAction("walk");
    const poligon::InputAction look = input.AddAction("look");
    input.BindKey(walk, poligon::Key::W);
    input.BindMouseMotion(look, poligon::MouseAxis::X, 0.5f);
    Expect(input.WriteBindings() == "poligon-bindings 1\naction walk\nkey W 1\naction look\nmouse_x 0.5\n", "bindings are written");
    std::string error;
    Expect(input.ReadBindings("poligon-bindings 1\n# mine\naction walk\nkey Up 1\nkey Down -1\nmouse_button Right 0.5\naction gone\nkey A 1\n", error) &&
               input.WriteBindings() == "poligon-bindings 1\naction walk\nkey Up 1\nkey Down -1\nmouse_button Right 0.5\naction look\nmouse_x 0.5\n",
           "and read: the actions named are bound anew, the others stay");
    input.UseManualDevices();
    poligon::InputDeviceState state;
    state.keys[static_cast<int>(poligon::Key::Up)] = true;
    input.SetDeviceState(state);
    input.AdvanceTick(0);
    Expect(input.GetValue(walk) == 1.0f, "the new key moves the action");
    input.SetDeviceState(poligon::InputDeviceState{});
    input.HoldAction(look, 2.0f);
    input.AdvanceTick(1);
    Expect(input.GetValue(look) == 2.0f && input.GetValue(walk) == 0.0f, "a held action");
    for (const char* wrong : {"action walk\n", "poligon-bindings 1\nkey W 1\n", "poligon-bindings 1\naction walk\nkey Hyper 1\n", "poligon-bindings 1\naction walk\nkey W\n",
                              "poligon-bindings 1\naction walk\nwheel 1\n", ""}) {
        Expect(!input.ReadBindings(wrong, error), "a wrong file is an error");
    }
}

} // namespace

int main() {
    TestNavigation();
    TestAgents();
    TestPaths();
    TestTriggers();
    TestBindings();
    return test::ExitCode();
}
