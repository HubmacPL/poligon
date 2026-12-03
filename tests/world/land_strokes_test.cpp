// Strokes painted on a land: read and written, errors that name the line; heights raised, flattened and
// smoothed with patches that meet to the bit, ground painted, only touched patches computed, the land
// without strokes untouched; and through a LevelLand without a renderer, heights and bodies.
// Usage: land_strokes_test FOLDER
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "poligon/physics/physics.h"
#include "poligon/world/land_strokes.h"
#include "poligon/world/level_land.h"
#include "test_support.h"

namespace {

using test::Expect;
using poligon::LandStroke;

std::shared_ptr<const LandStroke> Make(LandStroke::Kind kind, float strength, std::vector<glm::vec2> points, float radius = 30.0f, const std::string& what = "", float height = 0.0f) {
    auto stroke = std::make_shared<LandStroke>();
    stroke->kind = kind;
    stroke->strength = strength;
    stroke->points = std::move(points);
    stroke->radius = radius;
    stroke->what = what;
    stroke->height = height;
    return stroke;
}

void TestText() {
    const std::string text =
        "poligon-strokes 1\nstroke raise\nradius 20\nstrength 3\nfalloff 1\npoints 120 40 125.5 48\nend\n"
        "stroke flatten\nradius 5\nstrength 0.5\nfalloff 0.25\nheight 101.5\npoints 1 2\nend\n"
        "stroke clear trees/pine\nradius 8\nstrength 1\nfalloff 0\npoints 3 4\nend\n";
    poligon::LandStrokes strokes;
    std::string error;
    Expect(poligon::ParseLandStrokes(text, strokes, error) && strokes.size() == 3 && strokes[2]->what == "trees/pine" && poligon::WriteLandStrokes(strokes) == text, "strokes are read and written the same");
    for (const char* wrong : {"poligon-strokes 1\nstroke raise\nradius x\nend\n", "poligon-strokes 1\nstroke dig\n", "poligon-strokes 1\nstroke raise\npoints 1 2 3\nend\n",
                              "poligon-strokes 1\nstroke raise\nend\n", "poligon-strokes 1\nstroke raise\npoints 1 2\n", "stroke raise\n", "poligon-strokes 1\nradius 3\n",
                              "poligon-strokes 1\nstroke smooth\nstrength 2\npoints 1 2\nend\n", "poligon-strokes 1\nstroke ground\npoints 1 2\nend\n"}) {
        Expect(!poligon::ParseLandStrokes(wrong, strokes, error) && error.compare(0, 5, "line ") == 0, "an error names its line");
    }
    std::printf("  error read: %s\n", error.c_str());
    const auto stroke = Make(LandStroke::Kind::Raise, 1.0f, {{0.0f, 0.0f}, {100.0f, 0.0f}}, 10.0f);
    Expect(stroke->GetWeight({50.0f, 0.0f}) == 1.0f && stroke->GetWeight({50.0f, 10.0f}) == 0.0f && std::fabs(stroke->GetWeight({50.0f, 5.0f}) - 0.5f) < 1e-5f &&
               stroke->GetWeight({-5.0f, 0.0f}) == stroke->GetWeight({50.0f, 5.0f}),
           "it acts by the distance to its line, its ends rounded");
}

} // namespace

int main(int argc, char** argv) {
    TestText();
    const std::filesystem::path folder = std::filesystem::path(argc > 1 ? argv[1] : ".") / "land_strokes";
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    poligon::TerrainGeneratorSettings settings;
    settings.size = 1024.0f;
    settings.spacing = 2.0f;
    settings.coarse_spacing = 16.0f;
    settings.map_spacing = 4.0f;
    settings.erosion_steps = 20;
    settings.droplets_per_square_meter = 0.0f;
    settings.thermal_iterations = 4;
    poligon::TerrainMaps maps;
    Expect(poligon::GenerateTerrain(settings, maps), "a small land");
    std::atomic<bool> stop{true};
    poligon::TerrainMaps stopped;
    Expect(!poligon::GenerateTerrain(settings, stopped, &stop), "one that is stopped");

    poligon::TerrainLayerRule rules[2];
    const poligon::LandFromMaps base_const(maps, 256.0, glm::dvec3(0.0), rules, 2, 1u, 64.0f);
    poligon::LandFromMaps base(maps, 256.0, glm::dvec3(0.0), rules, 2, 1u, 64.0f);
    std::vector<poligon::GroundLayer> layers(2);
    layers[0].texture = "ground/a";
    layers[1].texture = "ground/b";
    poligon::LandWithStrokes land(base, layers, {});
    Expect(land.GetPatch({1, 1}) == base.GetPatch({1, 1}), "without strokes the patches are the land's own");

    // Raised across the corner of four patches.
    const glm::vec2 corner(256.0f, 256.0f);
    const float before = maps.height.GetHeight(corner.x, corner.y);
    const std::set<poligon::PatchCoord> touched = land.SetStrokes({Make(LandStroke::Kind::Raise, 5.0f, {corner})});
    Expect(touched.size() == 4 && touched.count({0, 0}) == 1 && touched.count({1, 1}) == 1, "four patches are touched");
    Expect(std::fabs(land.GetPatch({0, 0})->maps.height.GetHeight(corner.x, corner.y) - before - 5.0f) < 1e-3f, "the middle is raised by its meters");
    Expect(land.GetPatch({2, 2}) == base.GetPatch({2, 2}) && land.GetPatch({0, 0}) != base.GetPatch({0, 0}), "the others stay as they are");
    const auto meets = [&]() {
        bool good = true;
        for (int i = 0; i <= 128; ++i) {
            const float along = static_cast<float>(i) * 2.0f;
            const float a = land.GetPatch({0, 0})->maps.height.GetHeight(256.0f, along);
            const float b = land.GetPatch({1, 0})->maps.height.GetHeight(256.0f, along);
            const float c = land.GetPatch({0, 1})->maps.height.GetHeight(along, 256.0f);
            const float d = land.GetPatch({0, 0})->maps.height.GetHeight(along, 256.0f);
            good = good && a == b && c == d;
        }
        return good;
    };
    Expect(meets(), "neighbors meet to the bit");

    // Smoothed and flattened over the same corner.
    const poligon::LandStrokes many = {Make(LandStroke::Kind::Raise, 5.0f, {corner}), Make(LandStroke::Kind::Smooth, 1.0f, {corner}, 40.0f), Make(LandStroke::Kind::Smooth, 1.0f, {{250.0f, 240.0f}, {262.0f, 270.0f}}, 40.0f)};
    land.SetStrokes(many);
    Expect(meets(), "so do smoothed ones");
    const float smooth = land.GetPatch({0, 0})->maps.height.GetHeight(corner.x, corner.y);
    Expect(smooth < before + 5.0f && smooth > before, "a raised place is smoothed lower");
    poligon::LandStrokes flat = many;
    flat.push_back(Make(LandStroke::Kind::Flatten, 1.0f, {corner}, 20.0f, "", 77.0f));
    const std::set<poligon::PatchCoord> added = land.SetStrokes(flat);
    Expect(added.size() == 4 && std::fabs(land.GetPatch({1, 1})->maps.height.GetHeight(corner.x, corner.y) - 77.0f) < 1e-3f && meets(), "flattened to a height");
    // The same strokes give the same land, whatever was before.
    poligon::LandWithStrokes again(base, layers, flat);
    Expect(again.GetPatch({0, 0})->maps.height.heights == land.GetPatch({0, 0})->maps.height.heights && again.GetPatch({1, 0})->maps.height.heights == land.GetPatch({1, 0})->maps.height.heights,
           "the same strokes make the same land");
    Expect(land.SetStrokes({}).size() == 4 && land.GetPatch({0, 0}) == base.GetPatch({0, 0}), "taken away it is as before");

    // Ground painted.
    land.SetStrokes({Make(LandStroke::Kind::Ground, 1.0f, {{100.0f, 100.0f}}, 20.0f, "ground/b")});
    const std::shared_ptr<const poligon::LandPatch> painted = land.GetPatch({0, 0});
    const size_t at = (25u * static_cast<size_t>(painted->weights[0].width) + 25u) * 4u;
    Expect(painted->weights[0].pixels[at + 1] == 255 && painted->weights[0].pixels[at] == 0, "a layer is painted over the others");
    Expect(painted->maps.height.heights == base.GetPatch({0, 0})->maps.height.heights, "the height stays");
    land.SetStrokes({Make(LandStroke::Kind::Clear, 1.0f, {{100.0f, 100.0f}}, 20.0f), Make(LandStroke::Kind::Plant, 1.0f, {{100.0f, 100.0f}}, 5.0f, "trees/pine")});
    Expect(land.GetKeptShare({100.0f, 100.0f}, "x") == 0.0f && land.GetKeptShare({200.0f, 100.0f}, "x") == 1.0f, "plants are cleared");
    Expect(land.GetAddedShare({100.0f, 100.0f}, "trees/pine") == 1.0f && land.GetAddedShare({112.0f, 100.0f}, "trees/pine") == 0.0f && land.GetAddedShare({100.0f, 100.0f}, "x") == 0.0f, "and planted again after");
    const poligon::HeightMap& floor = land.GetInfo().occlusion_floor;
    // Held strokes: what they do grows with the time, adding one to others gives what all give at once, and
    // taking it away gives what there was.
    {
        const auto held = [](LandStroke::Kind kind, float strength, glm::vec2 from, int count, float radius) {
            auto made = std::make_shared<LandStroke>();
            made->kind = kind;
            made->strength = strength;
            made->radius = radius;
            made->height = 60.0f;
            for (int i = 0; i < count; ++i) {
                made->points.push_back(from + glm::vec2(1.7f, 0.9f) * static_cast<float>(i));
                made->amounts.push_back(0.1f);
            }
            return std::shared_ptr<const LandStroke>(made);
        };
        poligon::LandStrokes read;
        std::string error;
        const poligon::LandStrokes one = {held(LandStroke::Kind::Raise, 4.0f, corner, 3, 12.0f)};
        Expect(poligon::ParseLandStrokes(poligon::WriteLandStrokes(one), read, error) && read[0]->amounts == one[0]->amounts && read[0]->IsHeld(), "amounts are written and read");
        auto wrong = std::make_shared<LandStroke>(*one[0]);
        wrong->amounts.pop_back();
        Expect(!poligon::CheckLandStroke(*wrong).empty(), "one for each point");
        auto twice = std::make_shared<LandStroke>(*one[0]);
        twice->amounts = {0.2f, 0.2f, 0.2f};
        Expect(std::fabs(twice->GetWeight(corner) - 2.0f * one[0]->GetWeight(corner)) < 1e-6f, "twice as long is twice as much");
        poligon::LandStrokes all;
        land.SetStrokes({});
        for (int i = 0; i < 40; ++i) {
            const LandStroke::Kind kinds[] = {LandStroke::Kind::Raise, LandStroke::Kind::Smooth, LandStroke::Kind::Flatten, LandStroke::Kind::Smooth, LandStroke::Kind::Raise};
            all.push_back(held(kinds[i % 5], i % 5 == 0 ? 5.0f : i % 5 == 4 ? -3.0f : 0.7f, corner + glm::vec2(static_cast<float>(i % 7) * 9.0f - 40.0f, static_cast<float>(i % 4) * 11.0f - 25.0f), 12, 18.0f));
        }
        for (int i = 0; i < 4; ++i) {
            land.GetPatch({i % 2, i / 2});
        }
        double slowest = 0.0;
        std::vector<float> before_last;
        for (size_t i = 1; i <= all.size(); ++i) {
            const auto start = std::chrono::steady_clock::now();
            land.SetStrokes(poligon::LandStrokes(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(i)));
            for (int k = 0; k < 4; ++k) {
                land.GetPatch({k % 2, k / 2});
            }
            slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            if (i + 1 == all.size()) {
                before_last = land.GetPatch({1, 0})->maps.height.heights;
            }
        }
        Expect(meets(), "neighbors meet after 40 held strokes");
        poligon::LandWithStrokes whole(base, layers, all);
        const auto start = std::chrono::steady_clock::now();
        bool same = true;
        for (int k = 0; k < 4; ++k) {
            same = same && whole.GetPatch({k % 2, k / 2})->maps.height.heights == land.GetPatch({k % 2, k / 2})->maps.height.heights;
        }
        std::printf("  one stroke added to 39: at most %.1f ms; all 40 at once: %.1f ms\n", slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        Expect(same, "one after another they give what they give at once");
        land.SetStrokes(poligon::LandStrokes(all.begin(), all.end() - 1));
        Expect(land.GetPatch({1, 0})->maps.height.heights == before_last, "the last taken away");
        land.SetStrokes({});
    }
    land.SetStrokes({Make(LandStroke::Kind::Raise, -30.0f, {{512.0f, 512.0f}}, 60.0f)});
    Expect(floor.GetHeight(512.0f, 512.0f) <= base.GetInfo().occlusion_floor.GetHeight(512.0f, 512.0f) - 30.0f + 1e-3f, "what hides is never taken for higher than it is");

    // Through a level's land: heights and bodies, without a renderer.
    poligon::Level level;
    level.terrain = settings;
    level.world = "worlds/strokes";
    level.world_patch_size = 256.0;
    poligon::PhysicsWorld physics;
    poligon::LevelLand level_land;
    poligon::LevelLandSettings land_settings;
    land_settings.folder = (folder / "land").string();
    land_settings.cooker = &poligon::CookLevelLand;
    land_settings.synchronous = true;
    land_settings.strokes = {Make(LandStroke::Kind::Raise, 12.0f, {{400.0f, 400.0f}})};
    std::string error;
    Expect(level_land.Open({nullptr, nullptr, &physics}, level, land_settings, error), "a level's land with strokes opens");
    const double height = static_cast<double>(maps.height.GetHeight(400.0f, 400.0f));
    Expect(std::fabs(level_land.GetHeight(400.0, 400.0) - height - 12.0) < 1e-2, "its heights have them");
    level_land.RequirePatches({glm::dvec3(400.0, height, 400.0)});
    const poligon::RayHit hit = physics.CastRay(glm::dvec3(400.0, height + 50.0, 400.0), glm::vec3(0.0f, -1.0f, 0.0f), 200.0f);
    Expect(hit.hit && std::fabs(hit.position.y - height - 12.0) < 0.1, "so do its bodies");
    level_land.SetStrokes({});
    Expect(level_land.GetTouchedPatchCount() >= 1 && std::fabs(level_land.GetHeight(400.0, 400.0) - height) < 1e-2, "taken away while it is open");
    const poligon::RayHit lower = physics.CastRay(glm::dvec3(400.0, height + 50.0, 400.0), glm::vec3(0.0f, -1.0f, 0.0f), 200.0f);
    Expect(lower.hit && std::fabs(lower.position.y - height) < 0.1, "the bodies follow");
    Expect(poligon::GetLevelLandCacheSize(land_settings.folder) > 1000 && poligon::ClearLevelLandCache(level, land_settings.folder) == 0, "the level's own generated land is kept");
    level.terrain.seed = 99;
    Expect(poligon::ClearLevelLandCache(level, land_settings.folder) > 1000 && poligon::GetLevelLandCacheSize(land_settings.folder) == 0, "another level's is deleted");
    return test::ExitCode();
}
