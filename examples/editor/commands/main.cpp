// Example: the editor's commands from code, as an agent or a script runs them: adds a crate and a lamp to
// a level, shows what changed and what an error says, takes the script's series back with one undo, and
// prints the commands that would make the level again.
// Usage: example_commands
#include <cstdio>

#include "poligon/editor/commands.h"

int main() {
    poligon::EditorDocument document(poligon::SceneServices{}, poligon::PrefabSource());
    std::string error;
    if (!document.OpenText("poligon-level 1\nentity ground\n    Transform.scale 30 1 30\n    ShapeRenderer\nend\n", error)) {
        std::fprintf(stderr, "example_commands: %s\n", error.c_str());
        return 1;
    }
    poligon::EditorCommands commands(document);
    const auto run = [&commands](const char* line) {
        const poligon::CommandResult result = commands.Run(line, "example");
        std::printf("> %s\n%s\n", line, poligon::FormatCommandResult(result).c_str());
        return result.ok;
    };
    bool good = run("entity.add name=crate position=\"3 0.5 -1\"");
    good = run("entity.set entity=crate member=ShapeRenderer.color value=\"0.6 0.4 0.2 1\"") && good;
    good = run("entity.add name=lamp parent=crate position=\"0 1.5 0\"") && good;
    good = run("entity.set entity=crate/lamp member=Light.intensity value=3") && good;
    // Refused, with what would have been right; nothing is changed.
    good = !run("entity.set entity=crate member=ShapeRenderer.shape value=Ball") && good;

    bool complete = false;
    std::printf("\nthe commands that make this level again:\n");
    for (const std::string& line : commands.GetRecord(complete)) {
        std::printf("%s\n", line.c_str());
    }
    // One undo for the whole series of one author that is not a person.
    good = run("history.undo") && complete && document.GetHistory().empty() && good;
    std::printf("%d entity left\n", static_cast<int>(document.GetScene().ListEntities().size()));
    return good ? 0 : 1;
}
