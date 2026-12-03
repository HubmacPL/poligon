// Example: the simplest land, without the terrain generator and without maps. A level says "land heights":
// flat land of 256 x 256 m; a hill raised by a brush stroke and a path painted with a second ground layer
// (strength 0: it lies only where it is painted). The land is cooked by the tool side (CookLevelLand), then
// opened as a game opens it (LevelLand), here without a renderer: its heights and its bodies.
// Usage: example_simple_land OUTPUT_FOLDER
#include <cstdio>
#include <filesystem>
#include <memory>

#include "poligon/physics/physics.h"
#include "poligon/world/land_strokes.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_simple_land OUTPUT_FOLDER\n");
        return 2;
    }
    const std::string text = "poligon-level 1\n"
                             "land heights\n"
                             "land.size 256\n"
                             "world simple_land\n"
                             "world.patch_size 128\n"
                             "world.background_spacing 32\n"
                             "player_start 128 128 0\n"
                             "ground ground/grass\n"  // layer 0 covers where nothing else does
                             "ground ground/path\n"   // layer 1: only where it is painted
                             "strength 0\n";
    poligon::Level level;
    std::string error;
    if (!poligon::ParseLevel(text, level, error, poligon::GetLevelLandWords())) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    // Cooked by the tool side: a game gets the patches only.
    const std::string folder = (std::filesystem::path(argv[1]) / "example_simple_land").string();
    bool cooked = false;
    if (!poligon::CookLevelLand(level, folder, cooked, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    // Brush strokes over the cooked patches, as the editor's brushes leave them: a hill and a path.
    auto hill = std::make_shared<poligon::LandStroke>();
    hill->kind = poligon::LandStroke::Kind::Raise;
    hill->strength = 12.0f;  // meters at the middle
    hill->radius = 40.0f;
    hill->points = {{128.0f, 128.0f}};
    auto path = std::make_shared<poligon::LandStroke>();
    path->kind = poligon::LandStroke::Kind::Ground;
    path->what = "ground/path";
    path->radius = 3.0f;
    path->points = {{20.0f, 200.0f}, {236.0f, 200.0f}};

    poligon::LevelLandSettings settings;
    settings.folder = folder;
    settings.strokes = {hill, path};
    poligon::PhysicsWorld physics;
    poligon::LevelLand land;
    if (!land.Open({nullptr, nullptr, &physics}, level, settings, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    land.RequirePatches({glm::dvec3(128.0, 0.0, 128.0)});
    const double top = land.GetHeight(128.0, 128.0);
    const double plain = land.GetHeight(20.0, 20.0);
    // The path's layer in the patch under it (weights: red, green, blue, alpha = layers 0 to 3).
    const auto patch = land.GetLandSource()->GetPatch({0, 1});
    const poligon::Image& weights = patch->weights[0];
    const int x = static_cast<int>(100.0f / land.GetInfo().map_spacing);
    const int z = static_cast<int>((200.0f - 128.0f) / land.GetInfo().map_spacing);
    const int on_path = weights.pixels[(static_cast<size_t>(z) * static_cast<size_t>(weights.width) + static_cast<size_t>(x)) * 4 + 1];
    std::printf("cooked %s; %d x %d m, maps: %zu; hill %.2f m, plain %.2f m; the path's layer on the path %d of 255\n", cooked ? "now" : "already",
                static_cast<int>(land.GetInfo().size_x), static_cast<int>(land.GetInfo().size_z), land.GetInfo().map_names.size(), top, plain, on_path);
    return top > 10.0 && plain == 0.0 && on_path > 200 ? 0 : 1;
}
