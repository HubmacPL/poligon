// Example: a component that points at another entity (EntityRef) and one that needs another beside it
// (Scene::RequireComponent): a button that opens a door, in a level and in a prefab made twice.
// Usage: example_references
#include <cstdio>

#include "poligon/scene/scene.h"

struct Button {
    poligon::EntityRef door;  // dragged here from the Level window in the editor
    bool pressed = false;
};

struct Door {
    float open = 0.0f;
};

int main() {
    flecs::world world;
    poligon::RegisterEngineTypes(world);
    poligon::Scene scene(world, poligon::SceneServices{});
    world.component<Button>("Button").member("door", &Button::door).member("pressed", &Button::pressed);
    world.component<Door>("Door").member("open", &Door::open);
    scene.RegisterComponent<Button>();
    scene.RegisterComponent<Door>();
    scene.RequireComponent("Door", "Collider");  // the editor adds it with a Door
    world.system<const Button>("Buttons").kind(flecs::OnUpdate).each([](flecs::iter& it, size_t, const Button& button) {
        const flecs::entity door = button.door.Get(it.world());
        if (button.pressed && door && door.has<Door>()) {
            door.get_mut<Door>().open += it.delta_time();
        }
    });

    // From the top ("gate"), and inside one thing from the holder on ("../door"): every room its own door.
    scene.SetPrefabSource([](const std::string&, std::string& text) {
        text = "poligon-prefab 1\nentity room\n    entity button\n        Button.door ../door\n    end\n    entity door\n        Door\n        Collider\n    end\nend\n";
        return true;
    });
    std::string error;
    if (!scene.LoadEntitiesFromText("entity lever\n    Button.door gate\n    Button.pressed 1\nend\nentity gate\n    Door\n    Collider\nend\n"
                                    "entity room_1\n    prefab room\nend\nentity room_2\n    prefab room\n    child button\n        Button.pressed 1\n    end\nend\n",
                                    error)) {
        std::fprintf(stderr, "example_references: %s\n", error.c_str());
        return 1;
    }
    scene.FindEntityByPath("gate").set_name("big_gate");  // breaks nothing
    for (int tick = 0; tick < 60; ++tick) {
        world.progress(1.0f / 60.0f);
    }
    for (const char* path : {"big_gate", "room_1/door", "room_2/door"}) {
        std::printf("%s is open by %.2f\n", path, static_cast<double>(scene.FindEntityByPath(path).get<Door>().open));
    }
    std::printf("%s", scene.SaveEntities().c_str());

    const flecs::entity bad = scene.CreateEntity("bad");
    bad.add<Door>();
    for (const poligon::MissingComponent& missing : scene.FindMissingComponents(bad)) {
        std::printf("bad: %s needs a %s\n", missing.component.c_str(), missing.needed.c_str());
    }
    const bool good = scene.FindEntityByPath("big_gate").get<Door>().open > 0.9f && scene.FindEntityByPath("room_1/door").get<Door>().open <= 0.0f &&
                      scene.FindEntityByPath("room_2/door").get<Door>().open > 0.9f;
    return good ? 0 : 1;
}
