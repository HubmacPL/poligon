// The editor's document driven from code, without a window: open, add, change, duplicate,
// reparent, delete, undo and redo, pick with a ray, things put by hand, save and read back.
#include <cstdio>
#include <string>

#include "poligon/editor/editor.h"
#include "poligon/scene/scene_level.h"
#include "test_support.h"

namespace {

using test::Expect;

const char* kLevel =
    "poligon-level 1\n"
    "object rocks/boulder 10 -4 30 1.5\n"
    "\n"
    "entity ground\n"
    "    Transform.position 0 -0.5 0\n"
    "    Transform.scale 30 1 30\n"
    "    ShapeRenderer\n"
    "end\n"
    "entity tower\n"
    "    Transform.position 5 0 0\n"
    "    entity flag\n"
    "        Transform.position 0 4 0\n"
    "        ShapeRenderer.color 1 0 0 1\n"
    "    end\n"
    "end\n";

struct Marker {
    int number = 7;
};

} // namespace

int main() {
    std::string error;
    const poligon::PrefabSource prefabs = [](const std::string& name, std::string& text) {
        if (name != "crate") {
            return false;
        }
        text = "poligon-prefab 1\nentity crate\n    ShapeRenderer.color 0.6 0.4 0.2 1\n    Collider\nend\n";
        return true;
    };
    const auto register_marker = [](poligon::Scene& scene) {
        scene.GetWorld().component<Marker>("Marker").member<int>("number");
        scene.RegisterComponent<Marker>();
    };
    poligon::EditorDocument document(poligon::SceneServices{}, prefabs, register_marker);
    Expect(document.OpenText(kLevel, error), "a level opens");
    const std::string opened = document.GetText();
    Expect(!document.IsDirty() && !document.CanUndo(), "a level just opened has nothing to save or undo");
    poligon::Scene& scene = document.GetScene();
    Expect(scene.ListEntities().size() == 3 && document.GetLevel().objects.size() == 1, "its entities and objects are there");

    // Add, change, undo, redo.
    const flecs::entity box = document.AddPrefab("crate", poligon::Transform({2.0, 0.5, 2.0}), error);
    Expect(box && document.GetSelection().entity == box && document.IsDirty(), "a prefab is added and selected");
    Expect(document.SetMember(box, "Marker.number", "42", error) && box.get<Marker>().number == 42,
           "a game's own component is set like the engine's");
    Expect(!document.SetMember(box, "Transform.position", "1 2", error), "a wrong value is refused");
    const std::string with_box = document.GetText();
    Expect(with_box.find("    prefab crate\n    Transform.position 2 0.5 2\n    Marker.number 42\n") != std::string::npos,
           "the new entity is written with its prefab and its changes");
    Expect(document.Undo() && document.Undo() && document.GetText() == opened, "two undos give the level as opened");
    Expect(document.Redo() && document.Redo() && document.GetText() == with_box, "two redos give it back");
    const flecs::entity box_again = document.GetSelection().entity;
    Expect(box_again && box_again.name() == "crate", "the selection comes back with the redo");

    // A drag is one step.
    document.BeginChange();
    for (int step = 1; step <= 10; ++step) {
        document.SetTransform(box_again, poligon::Transform({2.0 + 0.1 * step, 0.5, 2.0}));
    }
    document.EndChange();
    Expect(document.Undo() && document.GetText() == with_box, "ten moves in one drag are undone at once");
    document.Redo();

    // Reparent keeps the place in the world; duplicate; delete.
    flecs::entity flag = scene.FindEntity("flag");
    const poligon::WorldTransform flag_before = document.GetWorldTransform(flag);
    Expect(document.Reparent(flag, flecs::entity()), "the flag is moved to the top");
    Expect(glm::length(document.GetWorldTransform(flag).position - flag_before.position) < 1e-9 && !flag.parent(),
           "it stays where it was in the world");
    Expect(!document.Reparent(scene.FindEntity("tower"), scene.FindEntity("tower")), "an entity cannot go under itself");
    document.Select(flag);
    document.DuplicateSelection();
    const flecs::entity copy = document.GetSelection().entity;
    Expect(copy && copy != flag && copy.name() == "flag_2" && copy.get<poligon::Transform>().position == flag.get<poligon::Transform>().position,
           "a duplicate is a copy in the same place with a free name");
    document.DeleteSelection();
    Expect(!copy.is_alive() && document.GetSelection().IsEmpty(), "delete removes the selected entity");

    // Picking: from above the flag, straight down, hits the flag (not the ground below it).
    poligon::EditorRay ray;
    ray.origin = glm::dvec3(5.0, 20.0, 0.0);
    ray.direction = glm::vec3(0.0f, -1.0f, 0.0f);
    Expect(document.Pick(ray).entity == flag, "a ray down picks the nearest: the flag");
    ray.origin = glm::dvec3(-8.0, 20.0, 8.0);
    Expect(document.Pick(ray).entity == scene.FindEntity("ground"), "beside it, the ground");
    ray.origin = glm::dvec3(10.0, 20.0, -4.0);
    Expect(document.Pick(ray).object == 0, "over the boulder (a box of 1 m without its model), the boulder");

    // Things put by hand.
    poligon::LevelObject rock = document.GetLevel().objects[0];
    rock.turn_degrees = 90.0f;
    document.SetObject(0, rock);
    document.SelectObject(0);
    document.DuplicateSelection();
    Expect(document.GetLevel().objects.size() == 2 && document.GetLevel().objects[1].position.x == 11.0, "an object is duplicated beside");

    // The land's settings: each a step, wrong values refused, layers and rules as whole lists.
    const std::string before_land = document.GetText();
    Expect(document.SetTerrainSetting("size", "512", error) && document.GetLevel().terrain.size == 512.0f, "a terrain setting is set");
    Expect(!document.SetTerrainSetting("size", "big", error) && !document.SetTerrainSetting("height", "1", error) &&
               document.GetLevel().terrain.size == 512.0f,
           "wrong terrain settings are refused");
    Expect(document.SetWaterSetting("color", "0.1 0.2 0.3 1", error) && !document.SetWaterSetting("color", "0.1", error) &&
               document.GetLevel().water.color.g == 0.2f,
           "a water setting is set, a wrong one refused");
    Expect(document.SetWorldSettings("worlds/test", 128.0, 16.0f, error) && !document.SetWorldSettings("../x", 128.0, 16.0f, error) &&
               document.GetLevel().world == "worlds/test",
           "the world is named, a path out of its folder refused");
    document.SetPlayerStart(false, glm::dvec2(100.0, 200.0), 45.0f);
    poligon::GroundLayer layer;
    layer.texture = "ground/grass";
    Expect(document.SetGroundLayers({layer, layer}, error) && document.GetGroundLayers().size() == 2, "ground layers are set");
    Expect(!document.SetGroundLayers(std::vector<poligon::GroundLayer>(9, layer), error) && document.GetGroundLayers().size() == 2,
           "more than eight are refused");
    poligon::PlantRule rule;
    rule.kind = "trees/pine";
    rule.conditions.slope_degrees = {0.0f, 30.0f, 4.0f};
    poligon::PlantRule cover;
    cover.is_cover = true;
    cover.kind = "procedural/short_grass";
    cover.seed = 99;
    Expect(document.SetPlantRules({rule, cover}, error), "plant rules are set");
    Expect(document.GetPlantRules().size() == 2 && document.GetPlantRules()[1].seed == 99 && document.GetGroundLayers().size() == 2,
           "and read back, the layers untouched");
    rule.scale_max = 0.1f;  // below scale_min
    Expect(!document.SetPlantRules({rule}, error) && document.GetPlantRules().size() == 2, "a wrong rule is refused");
    const std::string with_land = document.GetText();
    for (int step = 0; step < 6; ++step) {
        Expect(document.Undo(), "each land change is a step");
    }
    Expect(document.GetText() == before_land, "undone, the level is as before");
    for (int step = 0; step < 6; ++step) {
        document.Redo();
    }
    Expect(document.GetText() == with_land && document.GetPlantRules().size() == 2, "redone, the land's settings are back");

    // Saved and read back the same, in a document of its own.
    const std::string saved = document.GetText();
    poligon::EditorDocument second(poligon::SceneServices{}, prefabs, register_marker);
    Expect(second.OpenText(saved, error) && second.GetText() == saved, "the saved level reads back to the same text");
    if (!error.empty()) {
        std::printf("  %s\n", error.c_str());
    }
    std::printf("%s", saved.c_str());
    return test::ExitCode();
}
