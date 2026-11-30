// Prefabs: children of a prefab changed, taken away and added in a level (written back the same), variants,
// prefabs inside prefabs, an entity saved as a prefab, changes applied to a prefab and taken back.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <string>

#include "poligon/ecs/state_dump.h"
#include "poligon/scene/scene.h"
#include "test_support.h"

namespace {

using test::Expect;

struct Run {
    std::map<std::string, std::string> files;
    flecs::world world;
    std::unique_ptr<poligon::Scene> scene;

    Run() {
        files["key"] = "poligon-prefab 1\nentity key\n    ShapeRenderer.color 1 1 0 1\n    entity ring\n        ShapeRenderer\n    end\nend\n";
        files["chest"] =
            "poligon-prefab 1\n"
            "entity chest\n"
            "    ShapeRenderer.color 0.5 0.3 0.1 1\n"
            "    SoundSource.volume 0.5\n"
            "    entity lid\n"
            "        Transform.position 0 1 0\n"
            "        ShapeRenderer.color 0.5 0.3 0.1 1\n"
            "        entity handle\n"
            "            ShapeRenderer\n"
            "        end\n"
            "    end\n"
            "    entity key\n"
            "        prefab key\n"
            "        Transform.position 0 0.5 0\n"
            "    end\n"
            "    entity\n"
            "        Light.range 3\n"
            "    end\n"
            "    entity\n"
            "        Light.range 4\n"
            "    end\n"
            "end\n";
        files["gold_chest"] = "poligon-prefab 1\nentity gold\n    prefab chest\n    ShapeRenderer.color 1 0.8 0 1\n    child lid\n        ShapeRenderer.color 1 0.8 0 1\n    end\nend\n";
        poligon::RegisterEngineTypes(world);
        scene = std::make_unique<poligon::Scene>(world, poligon::SceneServices());
        scene->SetPrefabSource([this](const std::string& name, std::string& text) {
            const auto found = files.find(name);
            text = found != files.end() ? found->second : std::string();
            return found != files.end();
        });
    }
    ~Run() { scene.reset(); }
    flecs::entity Get(const char* path) { return world.lookup(path); }
    float Red(const char* path) { return Get(path).get<poligon::ShapeRenderer>().color.r; }
    bool Set(flecs::entity entity, const char* member, const char* value) {
        std::string error;
        return scene->SetMemberFromText(entity, member, value, error);
    }
};

bool Has(const std::vector<poligon::PrefabChange>& changes, const std::string& entity, const std::string& text) {
    return std::any_of(changes.begin(), changes.end(), [&](const poligon::PrefabChange& change) { return entity == change.entity.name().c_str() && change.text == text; });
}

const char* kChanged =
    "entity box\n"
    "    prefab chest\n"
    "    Transform.position 4 0 0\n"
    "    ShapeRenderer.color 0 0 1 1\n"
    "    without_component SoundSource\n"
    "    child lid\n"
    "        Transform.position 0 2 0\n"
    "        without_child handle\n"
    "    end\n"
    "    child key\n"
    "        child ring\n"
    "            ShapeRenderer.color 1 0 0 1\n"
    "        end\n"
    "    end\n"
    "    without_child #0\n"
    "    child #1\n"
    "        Light.range 9\n"
    "    end\n"
    "    entity coins\n"
    "        Transform.position 0 0.25 0\n"
    "        entity spare\n"
    "            prefab key\n"
    "        end\n"
    "    end\n"
    "end\n";

} // namespace

int main() {
    std::string error;

    // --- Children changed, taken away, added; written back the same ---
    {
        Run run;
        Expect(run.scene->LoadEntitiesFromText(kChanged, error), "a level that changes what a prefab made is read");
        Expect(run.Get("box::lid").get<poligon::Transform>().position.y == 2.0 && !run.Get("box::lid::handle") && run.Red("box::key::ring") == 1.0f &&
                   run.Get("box::key::ring").get<poligon::ShapeRenderer>().color.g == 0.0f,
               "children of the prefab, and of the prefab in it, are changed");
        Expect(!run.Get("box").has<poligon::SoundSource>() && run.Get("box::coins::spare::ring"), "a component is gone, what was added is there");
        int lights = 0;
        float range = 0.0f;
        run.world.each([&](const poligon::Light& light) {
            ++lights;
            range = light.range;
        });
        Expect(lights == 1 && range == 9.0f, "children without names are told apart by their number");
        Expect(run.scene->SaveEntities() == kChanged, "it is written back the same");
        if (run.scene->SaveEntities() != kChanged) {
            std::printf("%s", run.scene->SaveEntities().c_str());
        }
        const std::vector<poligon::PrefabChange> changes = run.scene->GetPrefabChanges(run.Get("box"));
        Expect(Has(changes, "box", "ShapeRenderer.color 0 0 1 1") && Has(changes, "lid", "Transform.position 0 2 0") && Has(changes, "ring", "ShapeRenderer.color 1 0 0 1") &&
                   Has(changes, "lid", "without_child handle") && Has(changes, "box", "entity coins") && !Has(changes, "box", "Transform.position 4 0 0"),
               "the changes are told, without where it stands");
        Expect(run.scene->IsChangedFromPrefab(run.Get("box::lid"), "Transform.position") && !run.scene->IsChangedFromPrefab(run.Get("box::lid"), "ShapeRenderer.color") &&
                   run.scene->GetPrefabRoot(run.Get("box::key::ring")) == run.Get("box") && !run.scene->GetPrefabRoot(run.Get("box::coins")),
               "a member is known as changed or not, and the entity it all belongs to");
        std::string value;
        Expect(run.scene->GetPrefabValue(run.Get("box::lid"), "Transform.position", value) && value == "0 1 0", "the prefab's value of a member");
        const std::string state = poligon::DumpWorldStateToJson(run.world);
        Run again;
        again.scene->LoadEntitiesFromText(run.scene->SaveEntities(), error);
        Expect(poligon::DumpWorldStateToJson(again.world) == state, "read again it is the same world");
        // Set back by hand it is no change any more; changed in the world it is one.
        run.Set(run.Get("box::lid"), "Transform.position", "0 1 0");
        Expect(run.scene->SaveEntities().find("Transform.position 0 2 0") == std::string::npos, "a value as in the prefab is not written");
        run.Get("box::key").destruct();
        Expect(run.scene->SaveEntities().find("    without_child key\n") != std::string::npos, "a child of the prefab that is gone is written so");
        run.Get("box").destruct();
        Expect(run.scene->SaveEntities().empty(), "and all of it can go");
    }

    // --- A level older than its prefab ---
    {
        Run run;
        Expect(run.scene->LoadEntitiesFromText("entity box\n    prefab chest\n    child drawer\n        ShapeRenderer\n    end\n    without_child bottom\nend\n", error) &&
                   run.Get("box::lid"),
               "changes of children the prefab does not have are passed over");
        Expect(!run.scene->LoadEntitiesFromText("entity a\n    prefab chest\n    child\n    end\nend\n", error) && error.find("line 3") != std::string::npos, "a child needs a name");
    }

    // --- Variants ---
    {
        Run run;
        Expect(run.scene->LoadEntitiesFromText("entity box\n    prefab gold_chest\nend\n", error) && run.Red("box") == 1.0f && run.Red("box::lid") == 1.0f &&
                   run.Get("box").get<poligon::SoundSource>().volume == 0.5f && run.scene->GetPrefab(run.Get("box")) == "gold_chest",
               "a variant is its prefab with what it changes");
        Expect(run.scene->SaveEntities() == "entity box\n    prefab gold_chest\nend\n", "and nothing of it is a change of the level's");
        run.files["loop"] = "poligon-prefab 1\nentity loop\n    prefab loop\nend\n";
        Expect(!run.scene->LoadEntitiesFromText("entity a\n    prefab loop\nend\n", error) && error.find("too deep") != std::string::npos, "a variant of itself is an error");
        std::printf("  error read: %s\n", error.c_str());
    }

    // --- An entity saved as a prefab, as a variant, with prefabs in it ---
    {
        Run run;
        run.scene->LoadEntitiesFromText(
            "entity table\n    Transform.position 3 0 1\n    ShapeRenderer.color 0 1 0 1\n    entity spare\n        prefab key\n        child ring\n            "
            "Transform.position 0 7 0\n        end\n    end\nend\n",
            error);
        const std::string text = run.scene->MakePrefabText(run.Get("table"), "table", "", error);
        Expect(text ==
                   "poligon-prefab 1\nentity table\n    ShapeRenderer.color 0 1 0 1\n    entity spare\n        prefab key\n        child ring\n            "
                   "Transform.position 0 7 0\n        end\n    end\nend\n",
               "an entity as a prefab, without its place, with the prefab in it");
        run.files["table"] = text;
        Expect(run.scene->TurnIntoPrefab(run.Get("table"), "table", error) &&
                   run.scene->SaveEntities() == "entity table\n    prefab table\n    Transform.position 3 0 1\nend\n",
               "the entity becomes one made from it, where it was");
        run.Set(run.Get("table"), "ShapeRenderer.color", "1 0 0 1");
        run.Set(run.Get("table::spare"), "Transform.position", "0 2 0");
        const std::string variant = run.scene->MakePrefabText(run.Get("table"), "red_table", "table", error);
        Expect(variant == "poligon-prefab 1\nentity red_table\n    prefab table\n    ShapeRenderer.color 1 0 0 1\n    child spare\n        Transform.position 0 2 0\n    end\nend\n",
               "a variant holds what differs");
        run.scene->LoadEntitiesFromText("entity after\nend\n", error);
        run.scene->RevertToPrefab(run.Get("table"), "", error);
        const std::string all = run.scene->SaveEntities();
        Expect(all.find("entity table") < all.find("entity after"), "made anew it stays at its place among the others");
    }

    // --- Changes taken back ---
    {
        Run run;
        run.scene->LoadEntitiesFromText(kChanged, error);
        Expect(run.scene->RevertToPrefab(run.Get("box::lid"), "Transform.position", error) && run.Get("box::lid").get<poligon::Transform>().position.y == 1.0 &&
                   run.Red("box") == 0.0f,
               "one value of a child is taken back, the rest stays");
        Expect(run.scene->RevertToPrefab(run.Get("box::lid"), "without_child handle", error) && run.Get("box::lid::handle"), "a child that was taken away comes back");
        Expect(run.scene->RevertToPrefab(run.Get("box"), "without_component SoundSource", error) && run.Get("box").get<poligon::SoundSource>().volume == 0.5f,
               "and a component");
        Expect(run.scene->RevertToPrefab(run.Get("box"), "entity coins", error) && !run.Get("box::coins"), "what was added goes");
        Expect(run.scene->RevertToPrefab(run.Get("box"), "ShapeRenderer", error) && run.Red("box") == 0.5f, "a whole component's changes");
        Expect(!run.scene->RevertToPrefab(run.Get("box"), "Light.range", error) && error.find("Light.range") != std::string::npos, "what is not changed is said so");
        Expect(run.scene->RevertToPrefab(run.Get("box"), "", error) && run.scene->SaveEntities() == "entity box\n    prefab chest\n    Transform.position 4 0 0\nend\n",
               "all of it, but for where it stands");
    }

    // --- Changes applied to the prefab ---
    {
        Run run;
        run.scene->LoadEntitiesFromText(kChanged, error);
        std::string prefab;
        std::string text = run.scene->MakeAppliedPrefab(run.Get("box::lid"), "Transform.position", prefab, error);
        Expect(prefab == "chest" && text.find("        Transform.position 0 2 0\n") != std::string::npos && text.find("handle") != std::string::npos &&
                   text.find("coins") == std::string::npos && text.find("prefab key") != std::string::npos,
               "one change goes to the prefab");
        Expect(run.scene->SaveEntities() == kChanged, "the entity stays as it is until then");
        run.files["chest"] = text;
        run.scene->ForgetPrefabs();
        Expect(run.scene->RevertToPrefab(run.Get("box::lid"), "Transform.position", error) && run.Get("box::lid").get<poligon::Transform>().position.y == 2.0,
               "then it is no change any more");
        text = run.scene->MakeAppliedPrefab(run.Get("box"), "", prefab, error);
        run.files["chest"] = text;
        run.scene->ForgetPrefabs();
        Expect(run.scene->RevertToPrefab(run.Get("box"), "", error) && run.Get("box::coins::spare::ring") && !run.Get("box::lid::handle") && !run.Get("box").has<poligon::SoundSource>() &&
                   run.scene->SaveEntities() == "entity box\n    prefab chest\n    Transform.position 4 0 0\nend\n",
               "all changes go to the prefab: the entity looks the same and has none");
        // A variant's changes go to the variant, its prefab stays.
        run.scene->LoadEntitiesFromText("entity gold\n    prefab gold_chest\n    child lid\n        Transform.position 0 5 0\n    end\nend\n", error);
        text = run.scene->MakeAppliedPrefab(run.Get("gold"), "", prefab, error);
        Expect(prefab == "gold_chest" && text.find("    prefab chest\n") != std::string::npos && text.find("Transform.position 0 5 0") != std::string::npos &&
                   text.find("handle") == std::string::npos && text.find("ShapeRenderer.color 1 0.8") != std::string::npos,
               "a change of one made from a variant goes to the variant");
        std::printf("%s", text.c_str());
    }

    // --- Unpacked; a prefab that does not read any more ---
    {
        Run run;
        run.scene->LoadEntitiesFromText("entity box\n    prefab chest\nend\n", error);
        run.scene->UnpackPrefab(run.Get("box"));
        const std::string whole = run.scene->SaveEntities();
        Expect(whole.find("prefab") == std::string::npos && whole.find("entity handle") != std::string::npos && whole.find("SoundSource.volume 0.5") != std::string::npos,
               "unpacked, it is written whole");
        run.files["chest"] = "poligon-prefab 1\nentity chest\n";
        run.scene->ForgetPrefabs();
        Expect(!run.scene->LoadEntitiesFromText("entity b\n    prefab chest\nend\n", error), "a prefab that does not read is an error");
        run.scene->TakeBackPrefabs();
        Expect(run.scene->LoadEntitiesFromText("entity c\n    prefab chest\nend\n", error) && run.Get("c::lid"), "the one known before can be taken back");
    }

    // --- What remembering the prefab's values costs when a game makes many ---
    {
        Run run;
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 1000; ++i) {
            run.scene->Spawn("key", poligon::Transform(), error);
        }
        std::printf("  1000 prefabs of two entities made in %.1f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    return test::ExitCode();
}
