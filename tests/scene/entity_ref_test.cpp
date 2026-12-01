// References between entities: as text and back, renamed, moved, deleted, in prefabs, in structs and arrays;
// and components that need others.
#include <cstdio>
#include <map>
#include <string>

#include "poligon/ecs/state_dump.h"
#include "poligon/scene/scene.h"
#include "test_support.h"

namespace {

using test::Expect;

struct Link {
    poligon::EntityRef to;
    float strength = 1.0f;
};

struct Wires {
    poligon::EntityRef main;
    Link link;
    poligon::EntityRef more[2];
};

struct Run {
    std::map<std::string, std::string> files;
    flecs::world world;
    std::unique_ptr<poligon::Scene> scene;
    std::string error;

    Run() {
        poligon::RegisterEngineTypes(world);
        scene = std::make_unique<poligon::Scene>(world, poligon::SceneServices());
        world.component<Link>("Link").member<poligon::EntityRef>("to").member<float>("strength");
        world.component<Wires>("Wires").member<poligon::EntityRef>("main").member<Link>("link").member<poligon::EntityRef>("more", 2);
        scene->RegisterComponent<Wires>();
        scene->SetPrefabSource([this](const std::string& name, std::string& text) {
            const auto found = files.find(name);
            text = found != files.end() ? found->second : std::string();
            return found != files.end();
        });
    }
    ~Run() { scene.reset(); }
    bool Load(const std::string& text) {
        const bool done = scene->LoadEntitiesFromText(text, error);
        if (!done) {
            std::printf("  %s\n", error.c_str());
        }
        return done;
    }
    flecs::entity Get(const char* path) { return scene->FindEntityByPath(path); }
    std::string Main(const char* path) {
        const flecs::entity target = Get(path).get<Wires>().main.Get(world);
        return target ? scene->GetEntityPath(target) : "none";
    }
    bool Saves(const std::string& line) { return scene->SaveEntities().find(line) != std::string::npos; }
};

void TestText() {
    Run run;
    // The target comes after; one in a struct, two in an array.
    const std::string level =
        "entity a\n    Wires.main b\n    Wires.link b/c 2\n    entity d\n        Wires.main ..\n    end\nend\n"
        "entity b\n    Wires.main .\n    entity c\n        Wires.main ../e\n        Wires.link.to a\n    end\n    entity e\n    end\nend\n";
    Expect(run.Load(level), "a level with references is read");
    Expect(run.Main("a") == "b" && run.Main("a/d") == "a" && run.Main("b") == "b" && run.Main("b/c") == "b/e", "to those after it, above, beside and itself");
    Wires& wires = run.Get("a").get_mut<Wires>();
    Expect(wires.link.to.Get(run.world) == run.Get("b/c") && wires.link.strength == 2.0f, "in a struct");
    wires.more[0].id = run.Get("a/d").id();
    Expect(run.Saves("Wires.more ./d -"), "in an array");
    wires.more[0].id = 0;
    const std::string saved = run.scene->SaveEntities();
    Run again;
    Expect(again.Load(saved) && again.scene->SaveEntities() == saved, "written and read again the same");
    Expect(run.Saves("Wires.main b\n") && run.Saves("Wires.link b/c 2") && run.Saves("Wires.main ../e"), "as it was written");
    Expect(run.scene->FindLostEntityRefs().empty(), "none is lost");

    // Renamed and moved.
    run.Get("b").set_name("bee");
    Expect(run.Main("a") == "bee" && run.Saves("Wires.main bee") && run.Saves("Wires.link bee/c 2"), "renaming breaks nothing");
    run.Get("bee/e").child_of(run.Get("a"));
    Expect(run.Main("bee/c") == "a/e" && run.Saves("Wires.main a/e"), "nor moving");

    // By hand: strictly.
    Expect(run.scene->SetMemberFromText(run.Get("a"), "Wires.main", "a/e", run.error) && run.Main("a") == "a/e" && run.Saves("Wires.main ./e"), "set to a path from the top");
    Expect(!run.scene->SetMemberFromText(run.Get("a"), "Wires.main", "nothing", run.error) && run.error.find("nothing") != std::string::npos && run.Main("a") == "a/e",
           "not to what is not there");
    Expect(run.scene->SetMemberFromText(run.Get("a"), "Wires.main", "-", run.error) && run.Main("a") == "none", "taken away");

    // Deleted.
    run.Get("bee/c").destruct();
    Expect(!run.Get("a").get<Wires>().link.to.Get(run.world), "a deleted one is none");
    const std::vector<poligon::LostEntityRef> lost = run.scene->FindLostEntityRefs();
    Expect(lost.size() == 1 && lost[0].holder == run.Get("a") && lost[0].member == "Wires.link.to" && lost[0].text.empty(), "and is found");
    run.scene->CreateEntity("new");
    Expect(!run.Get("a").get<Wires>().link.to.Get(run.world), "also when its number is used again");
    Expect(poligon::DumpWorldStateToJson(run.world).find("Wires") != std::string::npos, "the dump has it");
}

void TestLost() {
    Run run;
    Expect(run.Load("entity a\n    Wires.main gone/far\nend\n"), "a target that is not there is no error");
    Expect(run.Main("a") == "none" && run.Saves("Wires.main gone/far"), "and is kept");
    const std::vector<poligon::LostEntityRef> lost = run.scene->FindLostEntityRefs();
    Expect(lost.size() == 1 && lost[0].text == "gone/far", "and found");
    Expect(run.Load("entity gone\n    entity far\n    end\nend\n"), "it comes later");
    run.scene->ResolveEntityRefs();
    Expect(run.Main("a") == "gone/far" && run.scene->FindLostEntityRefs().empty(), "and is found then");
}

void TestPrefabs() {
    Run run;
    run.files["room"] =
        "poligon-prefab 1\nentity room\n    Wires.main ./door\n    entity button\n        Wires.main ../door\n    end\n    entity door\n        Wires.main ..\n    end\nend\n";
    const std::string level =
        "entity one\n    prefab room\nend\nentity two\n    prefab room\n    child button\n        Wires.main outside\n    end\nend\nentity outside\n    Wires.main two/door\nend\n";
    Expect(run.Load(level), "prefabs with references");
    Expect(run.Main("one") == "one/door" && run.Main("one/button") == "one/door" && run.Main("two") == "two/door" && run.Main("two/door") == "two", "each points at its own");
    Expect(run.Main("two/button") == "outside" && run.Main("outside") == "two/door", "changed in a level; and into a prefab");
    Expect(run.scene->SaveEntities() == level, "only what is changed is written");
    std::string error;
    const flecs::entity three = run.scene->Spawn("room", poligon::Transform(), error, "three");
    Expect(three && run.Main("three/button") == "three/door", "a spawned one too");
    Expect(run.scene->RevertToPrefab(run.Get("two/button"), "Wires.main", error) && run.Main("two/button") == "two/door", "taken back to the prefab's");
    Expect(run.Main("outside") == "two/door", "what points into it finds what was made anew");
    Expect(run.scene->GetPrefabChanges(run.Get("two")).empty(), "then nothing is changed");

    // Points outside: no prefab can hold it.
    Expect(run.scene->SetMemberFromText(run.Get("two/button"), "Wires.main", "outside", error), "outside again");
    std::string prefab;
    error.clear();
    Expect(run.scene->MakeAppliedPrefab(run.Get("two/button"), "Wires.main", prefab, error).empty() && error.find("outside") != std::string::npos, "is not applied to the prefab");
    Expect(run.Main("two/button") == "outside" && run.Main("outside") == "two/door", "and stays");

    // Saved as a prefab: its own go along, others stay this one's.
    error.clear();
    Expect(run.Load("entity lamp\n    Wires.main ./bulb\n    entity bulb\n    end\n    entity switch\n        Wires.main outside\n    end\nend\nentity cable\n    Wires.main lamp/bulb\nend\n"), "a lamp");
    run.files["lamp"] = run.scene->MakePrefabText(run.Get("lamp"), "lamp", "", error);
    Expect(run.files["lamp"].find("Wires.main ./bulb") != std::string::npos && run.files["lamp"].find("outside") == std::string::npos, "its file holds its own only");
    Expect(run.scene->TurnIntoPrefab(run.Get("lamp"), "lamp", error), "made from it");
    Expect(run.Main("lamp") == "lamp/bulb" && run.Main("lamp/switch") == "outside" && run.Main("cable") == "lamp/bulb", "all point as before");
    Expect(run.Saves("child switch\n        Wires.main outside"), "the one outside is this one's change");
    Run again;
    again.files = run.files;
    const std::string whole = run.scene->SaveEntities();
    Expect(again.Load(whole) && again.scene->SaveEntities() == whole, "and read again the same");
}

void TestRequired() {
    Run run;
    run.scene->RequireComponent("Wires", "Light");
    run.scene->RequireComponent("Wires", "Light");
    Expect(run.scene->GetRequiredComponents("Wires") == std::vector<std::string>{"Light"} && run.scene->GetRequiredComponents("Light").empty(), "what is needed");
    const flecs::entity entity = run.scene->CreateEntity("a");
    Expect(run.scene->FindMissingComponents(entity).empty(), "nothing is missing");
    entity.add<Wires>();
    const std::vector<poligon::MissingComponent> missing = run.scene->FindMissingComponents(entity);
    Expect(missing.size() == 1 && missing[0].component == "Wires" && missing[0].needed == "Light", "one is");
    entity.add<poligon::Light>();
    Expect(run.scene->FindMissingComponents(entity).empty() && run.scene->FindComponentsNeeding(entity, "Light") == std::vector<std::string>{"Wires"}, "it is there, and needed");
}

} // namespace

int main() {
    TestText();
    TestLost();
    TestPrefabs();
    TestRequired();
    return test::ExitCode();
}
