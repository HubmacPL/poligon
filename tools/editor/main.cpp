// The level editor for the engine's own components (docs/en/editor.md). A game that has
// components of its own builds an editor of its own the same way, with EditorConfig's
// register_components set.
// Usage: editor [PROJECT.poligon] [--level PATH] [--assets PATH;PATH] [--asset-list PATH] [--prefabs FOLDER] [--land FOLDER] [--game PROGRAM]
#include "poligon/editor/editor.h"

int main(int argc, char** argv) {
    poligon::EditorConfig config;
    return poligon::RunEditor(config, argc, argv);
}
