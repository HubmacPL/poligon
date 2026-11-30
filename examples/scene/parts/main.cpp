// Example: a trigger, a path, an agent on a navigation mesh, and particles, as a level has them; a character
// that walks around a wall into a trigger.
// Usage: example_parts
#include <cstdio>

#include "poligon/physics/physics.h"
#include "poligon/scene/scene.h"
#include "poligon/world/navigation.h"

int main() {
    poligon::PhysicsWorld physics;
    flecs::world world;
    poligon::RegisterEngineTypes(world);
    poligon::SceneServices services;
    services.physics = &physics;
    poligon::Scene scene(world, services);
    std::string error;
    const bool read = scene.LoadEntitiesFromText(
        "entity floor\n    Transform.position 0 -0.5 0\n    Transform.scale 24 1 24\n    RigidBody\n    Collider\nend\n"
        "entity wall\n    Transform.position -2 1.5 0\n    Transform.scale 20 3 1\n    RigidBody\n    Collider\nend\n"
        "entity walker\n    Transform.position 0 0.05 -5\n    CharacterController\n    NavAgent.target 0 0 5\n    NavAgent.speed 3\nend\n"
        "entity goal\n    Transform.position 0 1 5\n    Trigger.half_size 1.5 1.5 1.5\nend\n"
        "entity round\n    Path.closed 1\n    Path.smooth 1\n    entity\n        Transform.position -5 3 -5\n    end\n    entity\n        Transform.position 5 3 -5\n    end\n    entity\n        "
        "Transform.position 0 3 5\n    end\nend\n"
        "entity bird\n    PathFollower.path round\n    PathFollower.speed 4\n    ParticleSource.rate 10\nend\n",
        error);
    if (!read) {
        std::fprintf(stderr, "example_parts: %s\n", error.c_str());
        return 1;
    }
    // The floor and the wall as triangles; the editor's nav.build makes it from the level.
    std::vector<glm::dvec3> all;
    const auto add_box = [&all](const glm::dvec3& low, const glm::dvec3& high) {
        glm::dvec3 c[8];
        for (int i = 0; i < 8; ++i) {
            c[i] = glm::dvec3((i & 1) ? high.x : low.x, (i & 2) ? high.y : low.y, (i & 4) ? high.z : low.z);
        }
        for (const int i : {2, 6, 7, 2, 7, 3, 0, 1, 5, 0, 5, 4, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 4, 5, 7, 4, 7, 6, 0, 2, 3, 0, 3, 1}) {
            all.push_back(c[i]);
        }
    };
    add_box({-12.0, -1.0, -12.0}, {12.0, 0.0, 12.0});
    add_box({-12.0, 0.0, -0.5}, {8.0, 3.0, 0.5});
    auto mesh = std::make_shared<poligon::NavMesh>();
    if (!poligon::BuildNavMesh(poligon::NavMeshSettings{}, {-12.0, -1.0, -12.0}, {12.0, 3.0, 12.0},
                               [&all](const glm::dvec3&, const glm::dvec3&, std::vector<glm::dvec3>& triangles) { triangles = all; }, *mesh, error)) {
        std::fprintf(stderr, "example_parts: %s\n", error.c_str());
        return 1;
    }
    scene.SetNavMesh(mesh);
    int entered = 0;
    scene.SetTriggerHandler([&entered](flecs::entity trigger, flecs::entity other, bool in) {
        std::printf("%s %s %s\n", other.name().c_str(), in ? "came into" : "left", trigger.name().c_str());
        entered += in ? 1 : 0;
    });
    for (int tick = 0; tick < 60 * 15; ++tick) {
        world.progress(1.0f / 60.0f);
    }
    const poligon::NavAgent& walker = scene.FindEntity("walker").get<poligon::NavAgent>();
    std::printf("the walker %s\n", walker.arrived ? "is there" : "is still on its way");
    return walker.arrived && entered == 1 ? 0 : 1;
}
