// Example: the level editor driven from code (what its windows do, as an agent or a test would):
// opens the scene example's level, adds a crate from the prefab and a lamp above it, moves the
// sign, undoes the move, and saves the level to OUTPUT.
// Usage: example_editor OUTPUT.level
#include <cstdio>

#include "poligon/editor/editor.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_editor OUTPUT.level\n");
        return 2;
    }
    // The scene example's game component, so that its level loads (a game's own editor registers
    // its components the same way, in EditorConfig::register_components).
    struct Spinner {
        float degrees_per_second = 45.0f;
    };
    poligon::EditorDocument document(poligon::SceneServices{}, poligon::MakePrefabFolderSource(POLIGON_EXAMPLE_FOLDER "/prefabs"),
                                     [](poligon::Scene& scene) {
                                         scene.GetWorld().component<Spinner>("Spinner").member("degrees_per_second", &Spinner::degrees_per_second);
                                         scene.RegisterComponent<Spinner>();
                                     });
    std::string error;
    if (!document.Open(POLIGON_EXAMPLE_FOLDER "/scene.level", error)) {
        std::fprintf(stderr, "example_editor: %s\n", error.c_str());
        return 1;
    }
    const flecs::entity crate = document.AddPrefab("crate", poligon::Transform({3.0, 0.5, -1.0}), error);
    const flecs::entity lamp = document.AddEntity("lamp", crate);
    document.SetMember(lamp, "Transform.position", "0 1.5 0", error);
    document.SetMember(lamp, "Light.intensity", "3", error);
    flecs::entity sign = document.GetScene().FindEntity("sign");
    document.SetMember(sign, "Transform.position", "-3 1.5 4", error);
    document.Undo();  // the sign goes back
    // Undo and Redo read the level back: handles taken before them are of deleted entities.
    sign = document.GetScene().FindEntity("sign");
    std::printf("%d entities; the sign at x %.1f z %.1f\n", static_cast<int>(document.GetScene().ListEntities().size()),
                sign.get<poligon::Transform>().position.x, sign.get<poligon::Transform>().position.z);
    if (!document.SaveAs(argv[1], error)) {
        std::fprintf(stderr, "example_editor: %s\n", error.c_str());
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
