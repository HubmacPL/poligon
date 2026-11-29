// The editor's document driven from code, without a window: open, add, change, duplicate,
// reparent, delete, undo and redo, pick with a ray, things put by hand, save and read back.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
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

    // Comments stay through changes and saving; a file another program changes is noticed.
    {
        const std::string commented =
            "poligon-level 1\n"
            "# The land of the test.\n"
            "terrain.seed 4\n"
            "\n"
            "# Pines on the slopes.\n"
            "plant trees/pine\n"
            "# thin\n"
            "density 0.001\n"
            "\n"
            "# Birches by the water.\n"
            "plant trees/birch\n"
            "density 0.002\n"
            "\n"
            "# Where the hunt begins.\n"
            "entity hut\n"
            "    # on the hill\n"
            "    Transform.position 3 0 0\n"
            "    entity door\n"
            "    end\n"
            "end\n"
            "# The far one.\n"
            "entity far\n"
            "end\n"
            "# The end.\n";
        const std::string path = (std::filesystem::temp_directory_path() / "poligon_editor_test.level").string();
        std::ofstream(path, std::ios::binary) << commented;
        poligon::EditorDocument file(poligon::SceneServices{}, prefabs, register_marker);
        Expect(file.Open(path, error) && !file.IsDirty() && !file.IsChangedOnDisk(), "a level with comments opens");
        const flecs::entity hut = file.GetScene().FindEntity("hut");
        file.SetMember(hut, "Transform.position", "8 0 0", error);
        file.SetMember(hut, "Light.range", "9", error);
        Expect(file.Save(error), "it is changed and saved");
        const std::string text = file.GetText();
        for (const char* kept : {"# The land of the test.\nterrain.seed 4\n", "# Pines on the slopes.\nplant trees/pine\n", "# thin\ndensity 0.001\n",
                                 "\n# Birches by the water.\nplant trees/birch\n", "\n# Where the hunt begins.\nentity hut\n",
                                 "    # on the hill\n    Transform.position 8 0 0\n", "# The far one.\nentity far\n", "end\n# The end.\n"}) {
            Expect(text.find(kept) != std::string::npos, kept);
        }
        Expect(text.find("# Things put by hand") == std::string::npos && text.find("# Entities") == std::string::npos,
               "the writer's own comments are not mixed in");
        poligon::EditorDocument same(poligon::SceneServices{}, prefabs, register_marker);
        Expect(same.Open(path, error) && same.GetText() == text, "opened again, the text is the same to the byte");
        // A rule taken away: its comments go to the next line, nothing is lost; undone, they are back.
        std::vector<poligon::PlantRule> rules = file.GetPlantRules();
        rules.erase(rules.begin());
        file.SetPlantRules(rules, error);
        const std::string without = file.GetText();
        Expect(without.find("plant trees/pine") == std::string::npos && without.find("# Pines on the slopes.\n# thin\n\n# Birches by the water.\nplant trees/birch\n") != std::string::npos,
               "comments of a line that is gone go to the next one");
        file.Undo();
        Expect(file.GetText() == text, "undone, they stand where they stood");

        // Another program writes the file.
        std::string other = text;
        other.replace(other.find("Transform.position 8 0 0"), 24, "Transform.position 1 2 3");
        other += "# added\nentity added\nend\n";
        std::ofstream(path, std::ios::binary) << other;
        Expect(file.IsChangedOnDisk() && !file.IsDirty(), "a change on disk is noticed");
        Expect(!file.Save(error) && error.find("another program") != std::string::npos, "saving over it is refused");
        Expect(file.Reload(error) && !file.IsDirty() && !file.IsChangedOnDisk() && file.GetText() == other, "it is read again, the new comment too");
        Expect(file.GetScene().FindEntity("hut").get<poligon::Transform>().position == glm::dvec3(1.0, 2.0, 3.0) && file.GetScene().FindEntity("added"),
               "with what the other program wrote");
        Expect(file.Undo() && file.IsDirty() && !file.GetScene().FindEntity("added"), "undo takes it back");
        Expect(file.Redo() && !file.IsDirty(), "redo gives it again");
        // A file that does not read changes nothing.
        std::ofstream(path, std::ios::binary) << "poligon-level 1\nentity broken\nNothing.member 1\nend\n";
        Expect(!file.Reload(error) && error.find("line 3") != std::string::npos && file.GetText() == other, "a broken file changes nothing");
        // Kept over the disk: the next save writes over it.
        file.KeepOverDisk();
        Expect(file.IsDirty() && !file.IsChangedOnDisk() && file.Save(error) && !file.IsDirty(), "kept, it is saved over the file");
        std::ifstream saved_file(path, std::ios::binary);
        Expect(std::string((std::istreambuf_iterator<char>(saved_file)), std::istreambuf_iterator<char>()) == other, "with what was here");
        saved_file.close();
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    // A real level written by hand: every one of its comment lines is there once after it is written.
    {
        poligon::EditorDocument forest(poligon::SceneServices{}, prefabs);
        Expect(forest.Open(POLIGON_FOREST_LEVEL, error), "the forest's level opens");
        std::ifstream source(POLIGON_FOREST_LEVEL);
        std::istringstream written(forest.GetText());
        std::multiset<std::string> comments;
        std::multiset<std::string> kept;
        for (std::string line; std::getline(source, line);) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.rfind("#", 0) == 0) {
                comments.insert(line);
            }
        }
        for (std::string line; std::getline(written, line);) {
            if (line.rfind("#", 0) == 0) {
                kept.insert(line);
            }
        }
        std::printf("  the forest's level has %zu comment lines\n", comments.size());
        Expect(comments.size() > 20 && comments == kept, "its comments are all there, none twice");
        Expect(forest.GetText().find("procedural/reed") > forest.GetText().find("# --- Water and shore plants"),
               "before the rules they are about");
    }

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
