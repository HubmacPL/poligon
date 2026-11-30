// Example: prefabs from code. A chest prefab with a lid, a variant of it, a chest of a level whose lid is
// changed and which has something added; what is changed of it; one change put into the prefab, which
// then every chest has.
// Usage: example_prefabs
#include <cstdio>
#include <map>

#include "poligon/scene/scene.h"

int main() {
    // A game reads them from a folder: MakePrefabFolderSource("data/prefabs").
    std::map<std::string, std::string> files;
    files["chest"] =
        "poligon-prefab 1\n"
        "entity chest\n"
        "    ShapeRenderer.color 0.5 0.3 0.1 1\n"
        "    entity lid\n"
        "        Transform.position 0 1 0\n"
        "        ShapeRenderer\n"
        "    end\n"
        "end\n";
    files["gold_chest"] =
        "poligon-prefab 1\n"
        "entity gold_chest\n"
        "    prefab chest\n"
        "    ShapeRenderer.color 1 0.8 0 1\n"
        "end\n";

    flecs::world world;
    poligon::RegisterEngineTypes(world);
    poligon::Scene scene(world, poligon::SceneServices());
    scene.SetPrefabSource([&files](const std::string& name, std::string& text) {
        text = files[name];
        return !text.empty();
    });
    std::string error;
    const bool read = scene.LoadEntitiesFromText(
        "entity first\n"
        "    prefab chest\n"
        "    Transform.position 4 0 0\n"
        "    child lid\n"
        "        Transform.position 0 1.5 0\n"
        "    end\n"
        "    entity coins\n"
        "        ShapeRenderer\n"
        "    end\n"
        "end\n"
        "entity second\n"
        "    prefab gold_chest\n"
        "end\n",
        error);
    if (!read) {
        std::fprintf(stderr, "example_prefabs: %s\n", error.c_str());
        return 1;
    }
    for (const poligon::PrefabChange& change : scene.GetPrefabChanges(scene.FindEntity("first"))) {
        std::printf("changed: %s: %s\n", change.entity.name().c_str(), change.text.c_str());
    }

    // The raised lid becomes the prefab's.
    std::string prefab;
    const std::string text = scene.MakeAppliedPrefab(world.lookup("first::lid"), "Transform.position", prefab, error);
    files[prefab] = text;
    std::printf("\n%s.prefab:\n%s", prefab.c_str(), text.c_str());

    // Everything read again with the new file (the editor does this by itself).
    const std::string level = scene.SaveEntities();
    for (const flecs::entity root : scene.GetRoots()) {
        root.destruct();
    }
    scene.ForgetPrefabs();
    if (!scene.LoadEntitiesFromText(level, error)) {
        std::fprintf(stderr, "example_prefabs: %s\n", error.c_str());
        return 1;
    }
    std::printf("\nthe level:\n%s", scene.SaveEntities().c_str());
    const bool good = world.lookup("second::lid").get<poligon::Transform>().position.y == 1.5;
    return good ? 0 : 1;
}
