// A level's land put together (poligon/world/level_land.h): its lines read and written back the
// same, plant settings from the asset list, the land cooked when out of date and not otherwise,
// bodies that rest on it, plants of the rules made again when the rules change, and everything
// let go at the end. Drawn on both backends.
// Usage: level_land_test d3d12|vulkan OUTPUT_DIRECTORY
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/physics/physics.h"
#include "poligon/render/renderer.h"
#include "poligon/world/level_land.h"
#include "poligon/world/plants.h"
#include "test_support.h"

namespace fs = std::filesystem;

namespace {

using test::Expect;

const char* const kLevel = R"(poligon-level 1
terrain.seed 1
terrain.size 512
terrain.erosion_steps 40
terrain.initial_hill_size 300
terrain.initial_relief 20
terrain.relief 30
terrain.basin_count 1
terrain.basin_radius 110
terrain.basin_sinking 0.8
terrain.min_lake_area 100
terrain.min_lake_depth 0.2
terrain.thermal_iterations 6
terrain.droplets_per_square_meter 0.05
world tests/level_land
world.patch_size 128
world.background_spacing 16
water.wave_strength 0.2
water.color 0.1 0.2 0.3 1
player_start 250 260 30

weather rain

ground ground/grass
tile 3
strength 0.5

plant props/post
group things
spacing 8
density 0.01
slope 0 60 4
water_depth 0 0 0.01

ground ground/rock
tile 6
slope 25 90 5
patch 40 0.5

plant procedural/reed
group things
density 0.002
seed 77

cover procedural/short_grass
density 4
scale 0.8 1.3
align 1
)";

void CheckText() {
    // The level's lines: read, written back, read again.
    std::vector<std::string> words = poligon::GetLevelLandWords();
    words.push_back("weather");
    poligon::Level level;
    std::string error;
    Expect(poligon::ParseLevel(kLevel, level, error, words), "the level reads");
    Expect(level.water.wave_strength == 0.2f && level.water.color.b == 0.3f, "the water's lines are read");
    std::vector<poligon::GroundLayer> layers;
    std::vector<poligon::PlantRule> rules;
    Expect(poligon::ReadLevelLand(level, layers, rules, error) && layers.size() == 2 && rules.size() == 3,
           "layers and rules are read past the game's own line");
    poligon::WriteLevelLand(level, layers, rules);
    const std::string written = poligon::WriteLevel(level);
    poligon::Level again;
    std::vector<poligon::GroundLayer> layers_again;
    std::vector<poligon::PlantRule> rules_again;
    Expect(poligon::ParseLevel(written, again, error, words) && poligon::ReadLevelLand(again, layers_again, rules_again, error),
           "the written level reads");
    Expect(layers_again.size() == 2 && layers_again[1].rule.conditions.slope_degrees.low == 25.0f && layers_again[0].rule.strength == 0.5f &&
               layers_again[1].rule.patch_cover == 0.5f,
           "its layers are the same");
    Expect(rules_again.size() == 3 && rules_again[1].seed == 77 && rules_again[2].seed == 15 && rules_again[0].group == "things" &&
               rules_again[0].conditions.water_depth.fade == 0.01f && rules_again[2].align_to_ground && rules_again[2].is_cover,
           "its rules are the same, seeds too");
    poligon::WriteLevelLand(again, layers_again, rules_again);
    Expect(poligon::WriteLevel(again) == written, "written twice, the text is the same");
    Expect(written.find("weather rain\n") != std::string::npos, "the game's own line stays");
    Expect(written.find("water.wave_strength 0.2") != std::string::npos && written.find("water.roughness") == std::string::npos,
           "only the water settings that differ are written");
    // A rule taken out: the others keep their seeds, so their plants stay where they were.
    rules_again.erase(rules_again.begin());
    poligon::WriteLevelLand(again, layers_again, rules_again);
    poligon::ReadLevelLand(again, layers_again, rules_again, error);
    Expect(rules_again.size() == 2 && rules_again[0].seed == 77 && rules_again[1].seed == 15, "the others keep their seeds");
    Expect(!poligon::ParseLevel("poligon-level 1\nwater.color 1 2\n", level, error) && error.find("line 2") == 0,
           "a wrong water setting names its line");

    // Settings no land can be made of are refused with a message.
    const auto refused = [&words](const char* line) {
        poligon::Level odd;
        std::string message;
        return poligon::ParseLevel(std::string("poligon-level 1\nworld w\n") + line + "\n", odd, message, words) &&
               !poligon::CheckLevelLand(odd, message) && !message.empty();
    };
    for (const char* bad : {"terrain.size 100", "terrain.size 600000", "terrain.spacing 0", "terrain.map_spacing 1.5", "terrain.relief 0",
                            "terrain.outlet_edges 0", "world.patch_size 100", "world.patch_size 48", "world.background_spacing 1.5",
                            "plant a", "ground g"}) {
        const bool is_fine = std::string(bad) == "plant a" || std::string(bad) == "ground g";
        Expect(refused(bad) != is_fine, bad);
    }

    // Plant settings.
    poligon::AssetList list;
    Expect(poligon::ParseAssetList("poligon-assets 1\nmodel a\nsource a.obj\nplant_distances 10 20\nplant_collider trunk\n"
                                   "plant_wind 1.5 2\nplant_parameter sway 1 0.5\n",
                                   list, error) &&
               list.entries[0].plant_lines.size() == 4,
           "plant lines are kept by the asset list");
    for (const char* bad : {"plant_collider wall", "plant_wind 1", "plant_height 3", "plant_split 2", "plant_distances x", "plant_distances 20 10", "plant_trunk_radius nan"}) {
        Expect(!poligon::ParseAssetList(std::string("poligon-assets 1\nmodel a\nsource a.obj\n") + bad + "\n", list, error) &&
                   error.find("line 4") == 0,
               bad);
    }
    poligon::PlantSettings settings;
    // Every word the cooker takes is one the plants read.
    Expect(poligon::ParsePlantSettings("poligon-plant 1\nplant_split 1\nplant_keep_origin 1\nplant_distances 10 20\n"
                                       "plant_distance_without_impostor 450\nplant_shadow_distance 110\nplant_shadow_bias 1\n"
                                       "plant_wind 1.5 2\nplant_normal_up 0.5\nplant_casts_ambient_occlusion 0\n"
                                       "plant_occlusion_direct 1\nplant_collider block\nplant_trunk_radius 0.4\nplant_parameter sway 1 0.5\n",
                                       settings, error),
           "plant settings are read");
    Expect(settings.split_variants && settings.keep_origin && settings.level_distances.size() == 2 && settings.shadow_level_bias == 1 &&
               settings.wind_flutter == 2.0f && !settings.casts_ambient_occlusion && settings.collider == poligon::PlantCollider::Block &&
               settings.trunk_radius == 0.4f && settings.shader_parameters.size() == 1 && settings.shader_parameters[0].values[1] == 0.5f,
           "with their values");
}

} // namespace

int main(int argc, char** argv) {
    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: level_land_test d3d12|vulkan OUTPUT_DIRECTORY\n");
        return 2;
    }
    CheckText();
    const fs::path folder = fs::path(argv[2]) / (std::string("level_land_") + argv[1]);
    const std::string land_folder = (folder / "land").string();
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    fs::create_directories(folder / "source", ignored);

    // A post 0.4 m wide and 2 m high, planted by the rules; and ground textures of one color.
    {
        std::ofstream obj(folder / "source" / "post.obj");
        obj << "v -0.2 0 -0.2\nv 0.2 0 -0.2\nv 0.2 0 0.2\nv -0.2 0 0.2\nv -0.2 2 -0.2\nv 0.2 2 -0.2\nv 0.2 2 0.2\nv -0.2 2 0.2\n"
               "f 1 2 3 4\nf 8 7 6 5\nf 1 5 6 2\nf 2 6 7 3\nf 3 7 8 4\nf 4 8 5 1\n";
        poligon::SaveImageToPng((folder / "source" / "red.png").string().c_str(), poligon::MakeSolidImage(16, 16, 200, 40, 30, 255));
        poligon::SaveImageToPng((folder / "source" / "flat.png").string().c_str(), poligon::MakeSolidImage(16, 16, 128, 128, 255, 255));
    }
    std::string list_text = "poligon-assets 1\nmodel props/post\nsource post.obj\nplant_distances 200\nplant_collider block\n";
    for (const char* name : {"grass", "rock"}) {
        list_text += std::string("texture ground/") + name + "_color\nsource red.png\ntexture ground/" + name +
                     "_normal\nsource flat.png\nformat bc5\ncolor 0\n";
    }
    poligon::AssetList list;
    std::string error;
    Expect(poligon::ParseAssetList(list_text, list, error), "the asset list reads");

    poligon::RendererConfig config;
    config.width = 160;
    config.height = 120;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    poligon::Renderer renderer(config);
    const fs::path cooked = folder / "cooked";
    poligon::CookReport report = poligon::CookAssets(list, nullptr, (folder / "source").string().c_str(), cooked.string().c_str(), &renderer);
    Expect(report.errors.empty() && report.cooked == 5 && fs::exists(cooked / "props" / "post.pplant"),
           "the cooker writes the plant settings beside the model");
    // Other plant lines: the model is not cooked again.
    poligon::AssetList other;
    poligon::ParseAssetList(list_text.substr(0, list_text.find("texture")), other, error);
    other.entries[0].plant_lines = {"plant_distances 300", "plant_collider block"};
    report = poligon::CookAssets(other, nullptr, (folder / "source").string().c_str(), cooked.string().c_str(), &renderer);
    poligon::AssetLibrary library;
    Expect(library.Open(cooked.string().c_str(), error), "the cooked folder opens");
    poligon::PlantSettings plant;
    Expect(report.cooked == 0 && poligon::LoadPlantSettings(library, "props/post", plant, error) && plant.level_distances[0] == 300.0f,
           "changed plant lines change the .pplant alone");
    Expect(poligon::LoadPlantSettings(library, "props/none", plant, error) && plant.level_distances[0] == 150.0f,
           "a model without them has the defaults");

    std::vector<std::string> words = poligon::GetLevelLandWords();
    words.push_back("weather");
    poligon::Level level;
    poligon::ParseLevel(kLevel, level, error, words);
    Expect(!poligon::IsLevelLandCooked(level, land_folder), "nothing is cooked at first");
    poligon::PhysicsWorld physics;
    {
        poligon::LevelLand closed;
        poligon::LevelLandSettings no_cook;
        no_cook.folder = land_folder;
        no_cook.cook = false;
        Expect(!closed.Open({&renderer, &library, &physics}, level, no_cook, error) && error.find("not cooked") != std::string::npos,
               "without cooking, a land that is not there is an error");
    }
    Expect(poligon::GenerateLevelTerrain(level, land_folder, error), "the land is generated into the cache");
    poligon::Image reference;
    int reference_plants = 0;
    std::vector<glm::dvec4> heights;
    {
        poligon::LevelLand land;
        poligon::LevelLandSettings settings;
        settings.folder = land_folder;
        settings.cooker = &poligon::CookLevelLand;
        settings.synchronous = true;
        const bool opened = land.Open({&renderer, &library, &physics}, level, settings, error);
        Expect(opened, "the land opens, cooked on the way");
        if (!opened) {
            std::printf("  %s\n", error.c_str());
            return test::ExitCode();
        }
        for (const std::string& warning : land.GetWarnings()) {
            std::printf("  %s\n", warning.c_str());
        }
        Expect(land.GetWarnings().empty() && poligon::IsLevelLandCooked(level, land_folder), "with everything the level names");
        const poligon::LevelStart start = land.GetStart();
        Expect(start.position.x == 250.0 && start.position.z == 260.0 && start.turn_degrees == 30.0f &&
                   start.position.y == land.GetHeight(250.0, 260.0),
               "the start is where the level says, on the ground");

        // A box dropped on the land rests on it, held by bodies loaded around it alone.
        poligon::BodySettings dropped;
        dropped.position = start.position + glm::dvec3(0.0, 2.0, 0.0);
        dropped.mass = 10.0f;
        dropped.dynamic = true;
        const poligon::BodyHandle box = physics.AddBox(glm::vec3(0.25f), dropped);
        for (int tick = 0; tick < 240; ++tick) {
            land.RequirePatches({physics.GetPosition(box)});
            physics.Step(1.0f / 60.0f);
        }
        const glm::dvec3 rest = physics.GetPosition(box);
        const double above = rest.y - land.GetHeight(rest.x, rest.z);
        std::printf("  the box rests %.3f m above the ground\n", above);
        Expect(above > 0.1 && above < 0.6, "a box dropped on the land rests on it");
        Expect(physics.GetBodyCount() > 10, "the patches around it have the land's and the posts' bodies");

        // Drawn: seen from above, the ground is red and posts stand on it.
        poligon::GraphicsQuality quality = poligon::GetGraphicsPreset(poligon::GraphicsPreset::Medium);
        poligon::Camera camera;
        camera.position = start.position + glm::dvec3(0.0, 40.0, 0.0);
        camera.target = start.position + glm::dvec3(0.0, 0.0, -20.0);
        camera.far_plane = 3000.0f;
        poligon::DirectionalLight sun;
        sun.direction = {-0.4f, -0.8f, -0.3f};
        land.Update(camera.position, quality);
        land.FinishLoading();
        renderer.BeginFrame(camera, sun, poligon::Environment{});
        land.Draw(camera);
        renderer.EndFrame();
        poligon::Image picture;
        renderer.CaptureFrame(picture);
        const std::uint8_t* middle = &picture.pixels[static_cast<size_t>((90 * picture.width + 80) * 4)];
        std::printf("  ground pixel %d %d %d; %d plants, %d patches, %d lakes\n", middle[0], middle[1], middle[2], land.GetPlantCount(),
                    land.GetPatchCount(), land.GetWaterSurfaceCount());
        Expect(middle[0] > middle[2] + 20, "the ground has its texture");
        renderer.SaveFrameToPng((folder / "land.png").string().c_str());
        const int plants = land.GetPlantCount();
        Expect(plants > 300 && land.GetPatchCount() == 16, "the rules' plants and all patches are held");
        Expect(land.GetWaterSurfaceCount() > 0 && !land.GetInfo().lakes.empty(), "and the lake's water");

        // A ray down from the camera meets the ground.
        glm::dvec3 place(0.0);
        Expect(land.FindGround(camera.position, glm::vec3(0.0f, -1.0f, 0.0f), 200.0, place) &&
                   std::abs(place.y - land.GetHeight(place.x, place.z)) < 0.2,
               "a ray down meets the ground");
        Expect(!land.FindGround(camera.position, glm::vec3(0.0f, 1.0f, 0.0f), 200.0, place), "a ray up does not");

        // Other rules: the plants are made again, the land stays.
        poligon::Level changed = level;
        std::vector<poligon::GroundLayer> layers;
        std::vector<poligon::PlantRule> rules;
        poligon::ReadLevelLand(level, layers, rules, error);
        const int bodies = physics.GetBodyCount();
        rules.erase(rules.begin());  // no posts
        poligon::WriteLevelLand(changed, layers, rules);
        Expect(land.RebuildPlants(changed, error), "new rules are taken");
        land.Update(camera.position, quality);
        land.FinishLoading();
        Expect(land.GetPlantCount() < plants / 2 && land.GetPlantCount() > 0 && land.GetPatchCount() == 16,
               "the posts are gone, the reeds and the land stay");
        Expect(physics.GetBodyCount() < bodies, "the posts' bodies too");
        // A kind that is not there is left out and named.
        poligon::WriteLevelLand(changed, layers, {});
        changed.other_lines.emplace_back(0, "plant props/none");
        Expect(land.RebuildPlants(changed, error) && land.GetWarnings().size() == 1 &&
                   land.GetWarnings()[0].find("props/none") != std::string::npos,
               "a missing model is left out and named");
        changed.other_lines.emplace_back(0, "density x");
        Expect(!land.RebuildPlants(changed, error), "wrong rules are refused");
        // Back to the first rules: the same plants.
        Expect(land.RebuildPlants(level, error), "back to the first rules");
        land.Update(camera.position, quality);
        land.FinishLoading();
        Expect(land.GetPlantCount() == plants && physics.GetBodyCount() == bodies, "the same plants and bodies as before");
        renderer.BeginFrame(camera, sun, poligon::Environment{});
        land.Draw(camera);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        reference = picture;
        reference_plants = plants;
        for (int i = 0; i < 40; ++i) {
            const double x = 12.0 * i + 3.3;
            const double z = 505.0 - 12.5 * i;
            heights.push_back({x, land.GetHeight(x, z), z, static_cast<double>(land.GetWaterDepth(x, z))});
        }
    }
    Expect(physics.GetBodyCount() == 1, "closing the land takes its bodies away");

    // The same land elsewhere in the world: nothing is cooked, everything is there, moved.
    {
        poligon::Level moved = level;
        moved.world_origin = glm::dvec3(-256.25, 12.5, -200.75);
        moved.start_position += glm::dvec2(moved.world_origin.x, moved.world_origin.z);
        Expect(poligon::IsLevelLandCooked(moved, land_folder), "a land elsewhere is the same cooked land");
        poligon::Level read;
        Expect(poligon::ParseLevel(poligon::WriteLevel(moved), read, error, words) && read.world_origin == moved.world_origin, "its place is written and read");
        Expect(poligon::WriteLevel(level).find("world.origin") == std::string::npos, "and not written when it is none");
        Expect(!poligon::ParseLevel("poligon-level 1\nworld.origin 1 2\n", read, error, words), "two numbers are no place");
        poligon::PhysicsWorld own;
        poligon::LevelLand land;
        poligon::LevelLandSettings settings;
        settings.folder = land_folder;
        settings.synchronous = true;
        settings.cook = false;
        auto stroke = std::make_shared<poligon::LandStroke>();
        stroke->radius = 6.0f;
        stroke->strength = 3.0f;
        stroke->points = {glm::vec2(100.0f, 400.0f)};
        Expect(land.Open({&renderer, &library, &own}, moved, settings, error), "it opens");
        double wrong = 0.0;
        for (const glm::dvec4& point : heights) {
            const double x = point.x + moved.world_origin.x;
            const double z = point.z + moved.world_origin.z;
            wrong = std::max(wrong, std::abs(land.GetHeight(x, z) - moved.world_origin.y - point.y));
            wrong = std::max(wrong, std::abs(static_cast<double>(land.GetWaterDepth(x, z)) - point.w));
        }
        std::printf("  moved: heights and water differ by at most %.4f m\n", wrong);
        Expect(wrong < 0.01, "the same heights and water, moved");
        const poligon::LevelStart start = land.GetStart();
        Expect(std::abs(start.position.x - 250.0 - moved.world_origin.x) < 1.0e-6 && std::abs(start.position.y - land.GetHeight(start.position.x, start.position.z)) < 1.0e-9,
               "the start");
        poligon::BodySettings dropped;
        dropped.position = start.position + glm::dvec3(0.0, 2.0, 0.0);
        dropped.mass = 10.0f;
        dropped.dynamic = true;
        const poligon::BodyHandle box = own.AddBox(glm::vec3(0.25f), dropped);
        for (int tick = 0; tick < 240; ++tick) {
            land.RequirePatches({own.GetPosition(box)});
            own.Step(1.0f / 60.0f);
        }
        const double above = own.GetPosition(box).y - land.GetHeight(own.GetPosition(box).x, own.GetPosition(box).z);
        Expect(above > 0.1 && above < 0.6, "a box rests on it");
        poligon::Camera camera;
        camera.position = start.position + glm::dvec3(0.0, 40.0, 0.0);
        camera.target = start.position + glm::dvec3(0.0, 0.0, -20.0);
        camera.far_plane = 3000.0f;
        poligon::DirectionalLight sun;
        sun.direction = {-0.4f, -0.8f, -0.3f};
        const poligon::GraphicsQuality quality = poligon::GetGraphicsPreset(poligon::GraphicsPreset::Medium);
        // Far away and back: the plants leave with their patches.
        land.Update(camera.position + glm::dvec3(5000.0, 0.0, 0.0), quality);
        land.FinishLoading();
        Expect(land.GetPlantCount() == 0, "far away nothing is held");
        land.Update(camera.position, quality);
        land.FinishLoading();
        glm::dvec3 place(0.0);
        Expect(land.FindGround(camera.position, glm::vec3(0.0f, -1.0f, 0.0f), 200.0, place) && std::abs(place.y - land.GetHeight(place.x, place.z)) < 0.2, "a ray meets it");
        renderer.BeginFrame(camera, sun, poligon::Environment{});
        land.Draw(camera);
        renderer.EndFrame();
        poligon::Image picture;
        renderer.CaptureFrame(picture);
        double difference = 0.0;
        for (size_t i = 0; i < picture.pixels.size(); ++i) {
            difference += std::abs(static_cast<int>(picture.pixels[i]) - static_cast<int>(reference.pixels[i]));
        }
        difference /= static_cast<double>(picture.pixels.size());
        std::printf("  moved: %d plants (%d), picture differs by %.2f on average\n", land.GetPlantCount(), reference_plants, difference);
        renderer.SaveFrameToPng((folder / "moved.png").string().c_str());
        Expect(land.GetPlantCount() == reference_plants, "the same plants");
        Expect(difference < 6.0, "and it looks the same");
        // Strokes stay on the map.
        const double before = land.GetHeight(100.0 + moved.world_origin.x, 400.0 + moved.world_origin.z);
        land.SetStrokes({stroke});
        Expect(std::abs(land.GetHeight(100.0 + moved.world_origin.x, 400.0 + moved.world_origin.z) - before - 3.0) < 0.2, "a stroke goes along");
        // A stroke shown while it is drawn is what it is afterwards, across patches.
        for (const poligon::LandStroke::Kind kind : {poligon::LandStroke::Kind::Raise, poligon::LandStroke::Kind::Smooth, poligon::LandStroke::Kind::Flatten, poligon::LandStroke::Kind::Ground}) {
            auto drawn = std::make_shared<poligon::LandStroke>();
            drawn->kind = kind;
            drawn->radius = 20.0f;
            drawn->strength = kind == poligon::LandStroke::Kind::Raise ? 4.0f : 0.8f;
            drawn->height = 30.0f;
            drawn->what = kind == poligon::LandStroke::Kind::Ground ? "ground/rock" : "";
            double milliseconds = 0.0;
            for (int i = 0; i < 30; ++i) {
                drawn->points.push_back(glm::vec2(240.0f + 1.5f * static_cast<float>(i), 250.0f + static_cast<float>(i)));
                drawn->amounts.push_back(0.04f);
                const auto begun = std::chrono::steady_clock::now();
                land.ShowLive(*drawn);
                milliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count();
            }
            std::vector<double> live;
            for (int i = 0; i < 60; ++i) {
                live.push_back(land.GetTerrain()->GetHeight(moved.world_origin.x + 230.0 + i, moved.world_origin.z + 235.0 + i));
            }
            land.SetStrokes({stroke, drawn});
            double apart = 0.0;
            for (int i = 0; i < 60; ++i) {
                apart = std::max(apart, std::abs(live[static_cast<size_t>(i)] - land.GetTerrain()->GetHeight(moved.world_origin.x + 230.0 + i, moved.world_origin.z + 235.0 + i)));
            }
            std::printf("  a %s stroke shown in %.2f ms a frame, %.5f m from what it becomes\n", poligon::GetLandStrokeName(kind), milliseconds / 30.0, apart);
            Expect(apart < 0.002, "a stroke is shown as it becomes");
            land.SetStrokes({stroke});
        }
    }
    // Changed settings are out of date; the same land opens without cooking.
    {
        poligon::Level other_land = level;
        other_land.terrain.seed = 10;
        Expect(!poligon::IsLevelLandCooked(other_land, land_folder), "another seed is out of date");
        other_land.terrain = level.terrain;
        other_land.water.roughness = 0.5f;
        bool cooked_again = true;
        Expect(poligon::CookLevelLand(other_land, land_folder, cooked_again, error) && !cooked_again, "other water is not");
        // Without a renderer: heights and bodies only.
        poligon::PhysicsWorld own;
        poligon::LevelLand land;
        poligon::LevelLandSettings settings;
        settings.folder = land_folder;
        settings.cooker = &poligon::CookLevelLand;
        Expect(land.Open({nullptr, nullptr, &own}, level, settings, error), "the land opens without a renderer");
        land.RequirePatches({land.GetStart().position});
        Expect(own.GetBodyCount() == 9 && land.GetPlantCount() == 0, "with the land's bodies around a position, and no plants");
    }
    // Nothing of the land is left in the renderer: an empty frame draws.
    renderer.BeginFrame(poligon::Camera{}, poligon::DirectionalLight{});
    renderer.EndFrame();
    return test::ExitCode();
}
