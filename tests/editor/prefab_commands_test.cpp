// Prefabs through the editor's commands, without a window: saved from an entity, as a variant, changes
// listed, applied, taken back and undone, parts of a prefab edited and deleted, a prefab opened and edited,
// files changed beside, one that does not read.
// Usage: prefab_commands_test FOLDER
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "poligon/editor/commands.h"
#include "test_support.h"

namespace {

using test::Expect;
namespace fs = std::filesystem;

const char* kLevel =
    "poligon-level 1\n"
    "\n"
    "entity chest\n"
    "    Transform.position 4 0 2\n"
    "    ShapeRenderer.color 0.5 0.25 0 1\n"
    "    entity lid\n"
    "        Transform.position 0 1 0\n"
    "        ShapeRenderer\n"
    "    end\n"
    "end\n"
    "entity other\n"
    "end\n";

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

struct Editor {
    poligon::EditorDocument document;
    poligon::EditorCommands commands{document};
    explicit Editor(const fs::path& prefabs) : document(poligon::SceneServices{}, poligon::MakePrefabFolderSource(prefabs.string())) {
        document.SetPrefabFolder(prefabs.string());
    }
    bool Run(const std::string& line) {
        last = commands.Run(line, "ai");
        if (!last.ok) {
            std::printf("  %s: %s\n", line.c_str(), last.error.reason.c_str());
        }
        return last.ok;
    }
    double Y(const char* path) { return document.FindEntity(path).get<poligon::Transform>().position.y; }
    poligon::CommandResult last;
};

} // namespace

int main(int argc, char** argv) {
    const fs::path folder = fs::path(argc > 1 ? argv[1] : ".") / "prefab_commands";
    fs::remove_all(folder);
    fs::create_directories(folder);
    const fs::path chest_file = folder / "props" / "chest.prefab";
    Editor editor(folder);
    poligon::EditorDocument& document = editor.document;
    std::string error;
    Expect(document.OpenText(kLevel, error), "the level opens");

    // --- Saved from an entity, used, undone ---
    Expect(editor.Run("prefab.save entity=chest name=props/chest") && fs::exists(chest_file) && editor.last.data.find("props/chest") != std::string::npos, "an entity is saved as a prefab");
    Expect(document.GetLevelText().find("entity chest\n    prefab props/chest\n    Transform.position 4 0 2\nend\n") != std::string::npos, "and is made from it now");
    Expect(!editor.Run("prefab.save entity=other name=props/chest") && editor.last.error.allowed[0] == "overwrite=1", "one that is there is not written over");
    Expect(!editor.Run("prefab.save entity=other name=../up"), "not outside the folder");
    editor.Run("entity.add_prefab prefab=props/chest");
    Expect(document.FindEntity("chest_2/lid"), "another is made from it, with its children by path");
    Expect(editor.Run("prefab.list") && editor.last.data == "[{\"name\":\"props/chest\",\"used\":2}]", "prefabs are listed, with how many there are");

    // --- A part of it changed ---
    Expect(editor.Run("entity.set entity=chest/lid member=Transform.position value=\"0 3 0\"") && editor.last.changes.size() >= 1, "a child the prefab made is changed");
    Expect(document.GetLevelText().find("    child lid\n        Transform.position 0 3 0\n    end\n") != std::string::npos, "and the change is in the level");
    Expect(editor.Run("entity.get entity=chest/lid") && editor.last.data.find("\"made_by_prefab_of\":\"chest\"") != std::string::npos, "it is known whose it is");
    Expect(!editor.Run("entity.rename entity=chest/lid name=cover") && !editor.Run("entity.reparent entity=chest/lid parent=other"), "its name and parent are the prefab's");
    Expect(editor.Run("prefab.changes entity=chest") && editor.last.data ==
               "[{\"entity\":\"chest/lid\",\"change\":\"Transform.position\",\"value\":\"0 3 0\",\"prefab_value\":\"0 1 0\"}]",
           "the changes are listed");
    Expect(!editor.Run("prefab.changes entity=other"), "of one that is made from a prefab");
    Expect(editor.Run("entity.delete entity=chest_2/lid") && document.GetLevelText().find("without_child lid") != std::string::npos, "a part of a prefab is deleted");
    Expect(editor.Run("history.undo steps=1") && document.FindEntity("chest_2/lid") && editor.Y("chest/lid") == 3.0, "undo brings it back and keeps the rest");
    Expect(editor.Run("entity.duplicate entity=chest/lid") && document.FindEntity("chest/lid_2") && editor.Y("chest/lid_2") == 3.0, "a part is copied, an entity of its own then");
    editor.Run("history.undo steps=1");
    Expect(editor.Run("entity.add name=coin parent=chest"), "something is added to it");

    // --- Applied, taken back ---
    Expect(editor.Run("prefab.apply entity=chest/lid change=Transform.position") && editor.Y("chest_2/lid") == 3.0 && editor.Y("chest/lid") == 3.0, "one change goes to the prefab and to all made from it");
    Expect(editor.Run("prefab.changes entity=chest") && editor.last.message == "chest: entity coin", "the other is left");
    Expect(editor.Run("prefab.apply entity=chest") && document.FindEntity("chest_2/coin") && editor.Run("prefab.changes entity=chest") && editor.last.message == "nothing of it is changed",
           "then all of it");
    Expect(!editor.Run("prefab.apply entity=chest"), "nothing to apply is said");
    editor.Run("entity.set entity=\"chest chest_2\" member=ShapeRenderer.color value=\"0 0 1 1\"");
    Expect(editor.Run("prefab.revert entity=chest change=ShapeRenderer.color") && document.FindEntity("chest").get<poligon::ShapeRenderer>().color.b == 0.0f &&
               document.FindEntity("chest_2").get<poligon::ShapeRenderer>().color.b == 1.0f,
           "a change is taken back");
    Expect(editor.Run("history.undo steps=1") && document.FindEntity("chest").get<poligon::ShapeRenderer>().color.b == 1.0f, "and that can be undone");
    Expect(editor.Run("prefab.revert entity=chest") && document.FindEntity("chest").get<poligon::Transform>().position.x == 4.0, "where it stands stays");

    // --- A variant ---
    Expect(editor.Run("prefab.save entity=chest_2 name=props/blue_chest") && Read(folder / "props" / "blue_chest.prefab") ==
               "poligon-prefab 1\nentity blue_chest\n    prefab props/chest\n    ShapeRenderer.color 0 0 1 1\nend\n",
           "one made from a prefab is saved as a variant");
    Expect(editor.Run("prefab.list") && editor.last.data.find("\"variant_of\":\"props/chest\"") != std::string::npos, "which the list says");
    Expect(!editor.Run("prefab.save entity=chest_2 name=props/blue_chest overwrite=1"), "not as the one it is made from");
    Expect(!editor.Run("prefab.save entity=chest_2 name=props/chest overwrite=1") && Read(chest_file).find("blue") == std::string::npos, "nor as one it is a variant of: the file stays");
    Expect(document.FindEntity("chest_2/lid") && editor.Run("entity.set entity=chest/lid member=Transform.position value=\"0 4 0\"") && editor.Run("prefab.apply entity=chest") && editor.Y("chest_2/lid") == 4.0,
           "a change of the prefab reaches its variants");

    // --- Unpacked ---
    Expect(editor.Run("prefab.unpack entity=chest_2") && document.GetLevelText().find("prefab props/blue_chest") == std::string::npos && editor.Run("entity.rename entity=chest_2/lid name=cover"),
           "unpacked it is an ordinary entity");
    Expect(editor.Run("history.undo steps=2") && document.FindEntity("chest_2/lid"), "undone");

    // --- Files changed beside ---
    std::string text = Read(chest_file);
    const std::string good = text;
    text.replace(text.find("0 4 0"), 5, "0 7 0");
    Write(chest_file, text);
    document.Select(document.FindEntity("chest/lid"));
    Expect(editor.Run("prefab.refresh") && editor.Y("chest/lid") == 7.0 && editor.Y("chest_2/lid") == 7.0 && document.GetEntityPath(document.GetSelection().entity) == "chest/lid",
           "a file changed beside is read again, the selection stays");
    Write(chest_file, "poligon-prefab 1\nentity chest\n    NoSuch.member 3\nend\n");
    Expect(editor.Run("prefab.refresh"), "a line the code does not know is left out");
    Write(chest_file, "poligon-prefab 1\nentity chest\n");
    Expect(!editor.Run("prefab.refresh") && document.FindEntity("chest"), "one that does not read is an error, and what is there stays");
    Write(chest_file, "# A chest.\n" + good);
    Expect(editor.Run("prefab.refresh") && editor.Y("chest/lid") == 4.0, "and is read when it is right again");

    // --- A prefab opened and edited ---
    const std::string level_path = (folder / "test.level").string();
    Expect(document.SaveAs(level_path, error) && document.Open(chest_file.string(), error) && document.IsPrefab() && document.GetPrefabName(document.GetPath()) == "props/chest" &&
               !document.IsDirty(),
           "a prefab is opened");
    Expect(editor.Run("entity.add name=handle") && document.FindEntity("chest/handle"), "what is added goes under its entity");
    Expect(!editor.Run("object.add asset=rock x=0 z=0") && !editor.Run("terrain.set name=seed value=2"), "it has no land and no things put by hand");
    Expect(!editor.Run("level.set_text text=\"poligon-level 1\""), "and does not become a level");
    Expect(editor.Run("history.undo steps=1") && !document.FindEntity("chest/handle") && editor.Run("history.redo"), "undo and redo");
    Expect(document.Save(error) && Read(chest_file).find("entity handle") != std::string::npos && Read(chest_file).find("# A chest.") == 0 && !document.IsDirty(), "it is saved with its comments");
    editor.Run("entity.add_prefab prefab=props/blue_chest");
    Expect(!document.Save(error) && Read(chest_file).find("blue") == std::string::npos, "a prefab that would hold itself is not saved");
    std::printf("  error read: %s\n", error.c_str());
    editor.Run("history.undo steps=1");
    editor.Run("entity.duplicate entity=chest");
    Expect(!document.Save(error) && error.find("one entity") != std::string::npos, "nor one with two entities at the top");
    Expect(document.Open(level_path, error) && !document.IsPrefab() && document.FindEntity("chest/handle") && document.FindEntity("chest_2/handle"), "the level has what was changed");
    fs::remove_all(folder);
    return test::ExitCode();
}
