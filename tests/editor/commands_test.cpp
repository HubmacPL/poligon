// The editor's command layer without a window: calls as text, what changed, errors with what would
// have been right, the history with authors and series, an entity held by a person, the record run
// again, describe.
#include <cstdio>
#include <string>

#include "poligon/editor/commands.h"
#include "test_support.h"

namespace {

using test::Expect;

const char* kLevel =
    "poligon-level 1\n"
    "object rocks/boulder 10 -4 30 1.5\n"
    "\n"
    "entity ground\n"
    "    Transform.position 0 -0.5 0\n"
    "    ShapeRenderer\n"
    "end\n"
    "entity tower\n"
    "    Transform.position 5 0 0\n"
    "    entity flag\n"
    "        Transform.position 0 4 0\n"
    "        ShapeRenderer.color 1 0 0 1\n"
    "    end\n"
    "    entity\n"
    "        Light.range 3\n"
    "    end\n"
    "end\n";

bool Contains(const std::vector<std::string>& list, const std::string& value) {
    for (const std::string& entry : list) {
        if (entry == value) {
            return true;
        }
    }
    return false;
}

const poligon::CommandChange* FindChange(const poligon::CommandResult& result, const std::string& where) {
    for (const poligon::CommandChange& change : result.changes) {
        if (change.where == where) {
            return &change;
        }
    }
    return nullptr;
}

const poligon::PrefabSource kPrefabs = [](const std::string& name, std::string& text) {
    text = "poligon-prefab 1\nentity crate\n    ShapeRenderer.color 0.6 0.4 0.2 1\n    Collider\nend\n";
    return name == "crate";
};

void TestText() {
    poligon::CommandCall call;
    std::string error;
    Expect(poligon::ParseCommand("@author=ai @series=fix entity.add name=box position=\"1 2 3\" ", call, error) && call.name == "entity.add" &&
               call.author == "ai" && call.series == "fix" && call.Get("position") == "1 2 3",
           "a command's text is read");
    poligon::CommandCall odd;
    odd.name = "a.b";
    odd.arguments = {{"x", "two\nlines \"and\" a \\"}, {"y", ""}, {"z", "plain"}, {"w", "#1"}};
    Expect(poligon::ParseCommand(poligon::FormatCommand(odd), call, error) && call.arguments == odd.arguments, "any value comes back from its text");
    Expect(!poligon::ParseCommand("entity.add name=\"open", call, error) && error.find("quote") != std::string::npos, "an open quote is an error");
    Expect(!poligon::ParseCommand("entity.add name", call, error) && !poligon::ParseCommand("entity.add a=1 a=2", call, error) &&
               !poligon::ParseCommand("  ", call, error) && !poligon::ParseCommand("name=1", call, error),
           "a word that is no argument, an argument twice, nothing, and no name are errors");
    Expect(poligon::JsonText("a\"b\\c\nd\x01") == "\"a\\\"b\\\\c\\nd\\u0001\"", "text in JSON");
}

void TestChangesAndErrors() {
    poligon::EditorDocument document(poligon::SceneServices{}, kPrefabs);
    std::string error;
    Expect(document.OpenText(kLevel, error), "a level opens");
    poligon::EditorCommands commands(document);
    const std::string opened = document.GetText();

    poligon::CommandResult result = commands.Run("entity.set entity=tower/flag member=Transform.position value=\"0 5 0\"");
    const poligon::CommandChange* change = FindChange(result, "tower/flag.Transform.position");
    Expect(result.ok && result.changes.size() == 1 && change != nullptr && change->what == "changed" && change->before == "0 4 0" && change->after == "0 5 0",
           "a result says what changed, from what to what");
    result = commands.Run("entity.add_prefab prefab=crate position=\"1 0 2\"");
    Expect(result.ok && result.changes.size() == 1 && result.changes[0].what == "added" && result.changes[0].where == "crate" &&
               result.data == "{\"path\":\"crate\"}",
           "a new entity is one change, and its path is given");
    result = commands.Run("entity.delete entity=tower");
    Expect(result.ok && result.changes.size() == 1 && result.changes[0].what == "removed" && result.changes[0].where == "tower",
           "an entity deleted with what is under it is one change");
    commands.Run("history.undo");
    result = commands.Run("entity.set entity=tower/#0 member=Light.range value=9");
    Expect(result.ok && FindChange(result, "tower/#0.Light.range") != nullptr, "an entity without a name is #0");
    result = commands.Run("terrain.set name=size value=512");
    Expect(result.ok && result.changes.size() == 1 && result.changes[0].where == "terrain.size", "a land setting's change names its line");
    result = commands.Run("object.set object=0 x=12.5 scale=2");
    Expect(result.ok && result.changes.size() == 1 && result.changes[0].what == "changed" && result.changes[0].where == "object", "so does a thing put by hand");
    result = commands.Run("entity.set entity=ground member=ShapeRenderer.visible value=1");
    Expect(result.ok && result.changes.empty(), "what changes nothing has no changes");

    // Errors.
    const std::string before = document.GetText();
    const size_t steps = document.GetHistory().size();
    result = commands.Run("entity.ad name=x");
    Expect(!result.ok && Contains(result.error.allowed, "entity.add"), "an unknown command: the nearest names");
    result = commands.Run("entity.set entity=towr member=Transform.position value=\"0 0 0\"");
    Expect(!result.ok && result.error.argument == "entity" && Contains(result.error.allowed, "tower/flag"), "an unknown entity: those there are");
    result = commands.Run("entity.set entity=tower member=Transform.positon value=\"0 0 0\"");
    Expect(!result.ok && result.error.argument == "member" && Contains(result.error.allowed, "Transform.position"), "an unknown member: the component's");
    result = commands.Run("entity.set entity=ground member=ShapeRenderer.shape value=Ball");
    Expect(!result.ok && result.error.argument == "value" && Contains(result.error.allowed, "Cube") && Contains(result.error.allowed, "Plane"),
           "a wrong enum value: those there are");
    result = commands.Run("entity.set entity=tower/#0 member=Light.range value=-4");
    Expect(!result.ok && Contains(result.error.allowed, "0.01 to 10000"), "a number out of its range: the range");
    result = commands.Run("entity.set entity=tower value=1");
    Expect(!result.ok && result.error.argument == "member", "a missing argument is named");
    result = commands.Run("entity.set entity=tower member=a value=1 colour=2");
    Expect(!result.ok && result.error.argument == "colour" && Contains(result.error.allowed, "value"), "an unknown argument: those there are");
    result = commands.Run("entity.add position=\"1 2\"");
    Expect(!result.ok && result.error.argument == "position", "a place is three numbers");
    result = commands.Run("entity.place entity=tower position=\"1 1 1\" scale=\"1 1 1\" rotation=sideways");
    Expect(!result.ok && result.error.argument == "rotation", "a command that fails half way");
    result = commands.Run("plants.set_rules lines=\"plant a\\nno_such_word 3\"");
    Expect(!result.ok && result.error.line == 2, "wrong lines: which one");
    result = commands.Run("level.set_text text=\"poligon-level 1\\nentity a\\n\"");
    Expect(!result.ok && result.error.line > 0, "a level that does not read is refused");
    Expect(document.GetText() == before && document.GetHistory().size() == steps, "and none of them changed anything");
    result = commands.Run("entity.set");
    Expect(poligon::CommandResultToJson({"entity.set", {}, "person", ""}, result).find("\"ok\":false,\"command\":\"entity.set\",\"error\":{\"reason\":") != std::string::npos,
           "an error as JSON");

    Expect(commands.Run("history.undo steps=" + std::to_string(steps)).ok && document.GetText() == opened, "all steps taken back at once");
    Expect(commands.Run("history.redo steps=" + std::to_string(steps)).ok && document.GetText() == before, "and done again");
    Expect(!commands.Run("history.redo").ok, "nothing more to do again");
}

void TestAuthors() {
    poligon::EditorDocument document(poligon::SceneServices{}, kPrefabs);
    std::string error;
    document.OpenText(kLevel, error);
    poligon::EditorCommands commands(document);
    commands.Run("entity.add name=mine");
    const std::string mine = document.GetText();
    commands.Run("entity.add name=ai_1", "ai");
    commands.Run("entity.add name=ai_2", "ai");
    commands.Run("entity.set member=Transform.position value=\"1 2 3\"", "ai");
    const std::vector<poligon::EditorStep> history = document.GetHistory();
    Expect(history.size() == 4 && history[0].author == "person" && history[3].author == "ai" && history[3].series == "ai 1" &&
               history[3].label == "entity.set entity=ai_2 member=Transform.position value=\"1 2 3\"",
           "the history says who did what, with the selected entity named");
    commands.Run("history.new_series", "ai");
    commands.Run("entity.add name=ai_3", "ai");
    Expect(document.Undo() && document.GetScene().ListEntities().size() == 7, "a new series is taken back alone");
    const std::string series = document.GetText();
    Expect(document.Undo() && document.GetText() == mine, "one undo takes back the AI's whole series");
    Expect(document.Redo() && document.GetText() == series, "one redo does it again");
    document.Undo();
    Expect(document.Undo() && document.GetHistory().empty(), "a person's step stands alone");

    // What fails does not take away what could be done again.
    commands.Run("entity.set entity=ground member=Transform.position value=wrong");
    Expect(!document.GetRedoHistory().empty(), "a refused command keeps what can be done again");

    // An entity a person holds.
    const std::string free_text = document.GetText();
    commands.BeginLive("tower");
    commands.RunLive({"entity.place", {{"entity", "tower"}, {"position", "6 0 0"}}, "person", ""});
    Expect(!commands.Run("entity.set entity=tower/flag member=Transform.position value=\"0 0 0\"", "ai").ok, "an entity under the one held is locked");
    Expect(!commands.Run("entity.delete entity=tower", "ai").ok, "and the held one");
    Expect(commands.Run("entity.set entity=ground member=Transform.position value=\"0 -1 0\"", "ai").ok, "another is not");
    commands.RunLive({"entity.place", {{"entity", "tower"}, {"position", "7 0 0"}}, "person", ""});
    commands.RunLive({"entity.place", {{"entity", "tower"}, {"position", "8 0 0"}}, "person", ""});
    commands.EndLive();
    const std::vector<poligon::EditorStep> steps = document.GetHistory();
    Expect(steps.size() == 3 && steps[0].commands.size() == 1 && steps[0].commands[0] == "entity.place entity=tower position=\"6 0 0\"" &&
               steps[1].author == "ai" && steps[2].commands.size() == 1 && steps[2].commands[0] == "entity.place entity=tower position=\"8 0 0\"",
           "a drag is its last place; another's change splits it in two steps");
    document.UndoSteps(3);
    Expect(document.GetText() == free_text, "and all of it is taken back");
    commands.BeginLive("tower");
    commands.EndLive();
    Expect(document.GetHistory().empty() && !document.GetRedoHistory().empty(), "taking hold and letting go is no step");
}

void TestRecord() {
    poligon::EditorDocument document(poligon::SceneServices{}, kPrefabs);
    std::string error;
    document.OpenText(kLevel, error);
    poligon::EditorCommands commands(document);
    const char* const lines[] = {"entity.add name=a position=\"1.1 2 3\"", "selection.set entity=a", "component.add component=Light",
                                 "entity.set member=Light.color value=\"1 0.5 0.25 1\"", "selection.duplicate", "entity.rename name=b",
                                 "entity.reparent parent=tower", "entity.add name=gone", "selection.delete", "entity.add_prefab prefab=crate",
                                 "component.remove entity=tower/flag component=ShapeRenderer", "object.add asset=rocks/flat x=3 z=4 turn=45", "object.duplicate",
                                 "object.delete object=0", "terrain.set name=relief value=55", "water.set name=wave_strength value=0.4",
                                 "world.set name=valley patch_size=256", "level.set_start x=1 z=2 turn=90",
                                 "plants.set_rules lines=\"cover procedural/short_grass\\ndensity 2\"", "history.undo", "entity.add name=after"};
    for (const char* line : lines) {
        const poligon::CommandResult result = commands.Run(line);
        if (!result.ok) {
            std::printf("  %s: %s\n", line, poligon::FormatCommandResult(result).c_str());
        }
        Expect(result.ok, "a command of the record");
    }
    commands.BeginLive("a");
    commands.RunLive({"entity.set", {{"entity", "a"}, {"member", "Light.range"}, {"value", "4"}}, "person", ""});
    commands.RunLive({"entity.set", {{"entity", "a"}, {"member", "Light.range"}, {"value", "5.5"}}, "person", ""});
    commands.EndLive();
    bool complete = false;
    std::string script = "poligon-commands 1\n# comment\n\n";
    for (const std::string& line : commands.GetRecord(complete)) {
        script += line + "\n";
    }
    Expect(complete, "every step was made by commands");

    poligon::EditorDocument again(poligon::SceneServices{}, kPrefabs);
    again.OpenText(kLevel, error);
    poligon::EditorCommands again_commands(again);
    int failed_line = 0;
    const poligon::CommandResult result = again_commands.RunScript(script, "script", failed_line);
    if (!result.ok) {
        std::printf("  line %d: %s\n", failed_line, poligon::FormatCommandResult(result).c_str());
    }
    Expect(result.ok && again.GetText() == document.GetText(), "the record run as a script gives the same level");
    Expect(again.CountUndoSeries() == static_cast<int>(again.GetHistory().size()), "and is one series to undo");
    Expect(!again_commands.RunScript("\nentity.add name=x\nentity.nothing\n", "script", failed_line).ok && failed_line == 3, "a script stops at the line that fails");
}

void TestDescribe() {
    poligon::EditorDocument document(poligon::SceneServices{}, kPrefabs, [](poligon::Scene& scene) {
        struct Deer {
            float speed = 3.5f;
        };
        scene.GetWorld().component<Deer>("Deer").member<float>("speed");
        scene.RegisterComponent<Deer>();
        scene.Describe("Deer.speed", "Meters per second.", 0.0, 20.0);
    });
    std::string error;
    document.OpenText(kLevel, error);
    poligon::EditorCommands commands(document);
    const poligon::CommandResult all = commands.Run("describe");
    Expect(all.ok && all.data.find("\"name\":\"entity.set\"") != std::string::npos && all.data.find("\"name\":\"RigidBody.kind\",\"type\":\"RigidBodyKind\",\"default\":\"Static\",\"values\":[\"Static\",\"Dynamic\"]") != std::string::npos,
           "describe lists commands and components with their values");
    const poligon::CommandResult deer = commands.Run("describe name=Deer");
    Expect(deer.ok && deer.data.find("\"default\":\"3.5\",\"description\":\"Meters per second.\",\"minimum\":0,\"maximum\":20") != std::string::npos,
           "a game's own component is described like the engine's");
    Expect(!commands.Run("entity.set entity=tower member=Deer.speed value=21").ok && commands.Run("entity.set entity=tower member=Deer.speed value=19").ok,
           "and its range is kept");
    Expect(!commands.Run("describe name=Deeer").ok, "what is not there is an error");
    for (const poligon::Command& command : commands.GetCommands()) {
        bool good = !command.description.empty() && !command.title.empty();
        for (const poligon::CommandParameter& parameter : command.parameters) {
            good = good && !parameter.description.empty();
        }
        Expect(good, ("every command and argument is described: " + command.name).c_str());
    }
    for (const flecs::entity_t component : document.GetScene().GetComponents()) {
        const std::string name = ecs_get_name(document.GetWorld().c_ptr(), component);
        if (name == "Deer") {
            continue;
        }
        Expect(document.GetScene().FindDescription(name) != nullptr, ("the scene's components are described: " + name).c_str());
        for (const std::string& line : document.GetScene().GetDefaultLines(component)) {
            const std::string member = line.substr(0, line.find(' '));
            Expect(document.GetScene().FindDescription(member) != nullptr, ("the scene's members are described: " + member).c_str());
        }
    }
    const poligon::CommandResult get = commands.Run("entity.get entity=tower/flag");
    Expect(get.ok && get.data.find("\"world_position\":[5,4,0]") != std::string::npos && get.data.find("\"color\":\"1 0 0 1\"") != std::string::npos,
           "an entity's values are given");
    const poligon::CommandResult list = commands.Run("entity.list component=Light");
    Expect(list.ok && list.message == "tower/#0", "entities by component");
}

} // namespace

int main() {
    TestText();
    TestChangesAndErrors();
    TestAuthors();
    TestRecord();
    TestDescribe();
    return test::ExitCode();
}
