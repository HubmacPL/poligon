// Checks the general import of land (poligon/world/land_import.h) and land without the generator: heights
// read the same from every format (16- and 8-bit PNG, 8- and 16-bit and float TIFF, u16 and f32 raw);
// a mask becomes a named map stretched over the land; water from a mask and from shapes has its level
// from its shore (or given), the ground dug under it, water_level, distance and lakes; a patch of imported
// land equals the window of the whole land to the bit, also read back from cooked files; land with heights
// alone holds no maps, its rules on slope work and on maps it lacks plant nothing, and a rule on a named
// map plants only where the map holds; a level of heights opens as a LevelLand with its heights; old levels
// read and write back as they were. All data is made here.
// Usage: land_import_test OUTPUT_DIRECTORY
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <stb_image_write.h>

#include "poligon/assets/assets.h"
#include "poligon/core/binary_io.h"
#include "poligon/physics/physics.h"
#include "poligon/world/land.h"
#include "poligon/world/land_import.h"
#include "poligon/world/level.h"
#include "poligon/world/level_land.h"
#include "poligon/world/plant_rules.h"
#include "test_support.h"

namespace {

namespace fs = std::filesystem;

void PutBig32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

std::uint32_t Crc32(const std::uint8_t* data, size_t size, std::uint32_t crc = 0xFFFFFFFFu) {
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

// A 16-bit greyscale PNG with stored (not compressed) deflate blocks: stb_image_write writes 8 bits only.
void WritePng16(const fs::path& path, int width, int depth, const std::vector<std::uint16_t>& values) {
    std::vector<std::uint8_t> raw;
    for (int z = 0; z < depth; ++z) {
        raw.push_back(0);  // no filter
        for (int x = 0; x < width; ++x) {
            const std::uint16_t value = values[static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            raw.push_back(static_cast<std::uint8_t>(value >> 8));
            raw.push_back(static_cast<std::uint8_t>(value & 0xFF));
        }
    }
    std::vector<std::uint8_t> zlib = {0x78, 0x01};
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (const std::uint8_t byte : raw) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    for (size_t at = 0; at < raw.size();) {
        const size_t length = std::min<size_t>(raw.size() - at, 65535);
        zlib.push_back(at + length == raw.size() ? 1 : 0);
        zlib.push_back(static_cast<std::uint8_t>(length & 0xFF));
        zlib.push_back(static_cast<std::uint8_t>(length >> 8));
        zlib.push_back(static_cast<std::uint8_t>(~length & 0xFF));
        zlib.push_back(static_cast<std::uint8_t>((~length >> 8) & 0xFF));
        zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(at), raw.begin() + static_cast<std::ptrdiff_t>(at + length));
        at += length;
    }
    PutBig32(zlib, (b << 16) | a);
    std::vector<std::uint8_t> file = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    const auto chunk = [&file](const char* type, const std::vector<std::uint8_t>& data) {
        PutBig32(file, static_cast<std::uint32_t>(data.size()));
        std::vector<std::uint8_t> body(type, type + 4);
        body.insert(body.end(), data.begin(), data.end());
        file.insert(file.end(), body.begin(), body.end());
        PutBig32(file, Crc32(body.data(), body.size()) ^ 0xFFFFFFFFu);
    };
    std::vector<std::uint8_t> header;
    PutBig32(header, static_cast<std::uint32_t>(width));
    PutBig32(header, static_cast<std::uint32_t>(depth));
    header.insert(header.end(), {16, 0, 0, 0, 0});  // 16 bits, greyscale
    chunk("IHDR", header);
    chunk("IDAT", zlib);
    chunk("IEND", {});
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
}

void Put16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xFF));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

void Put32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    Put16(out, static_cast<std::uint16_t>(value & 0xFFFF));
    Put16(out, static_cast<std::uint16_t>(value >> 16));
}

// A little-endian TIFF of one strip: `bits` 8 or 16 (whole numbers) or 32 (float).
void WriteTiff(const fs::path& path, int width, int depth, int bits, const std::vector<float>& values) {
    std::vector<std::uint8_t> pixels;
    for (const float value : values) {
        if (bits == 8) {
            pixels.push_back(static_cast<std::uint8_t>(value));
        } else if (bits == 16) {
            Put16(pixels, static_cast<std::uint16_t>(value));
        } else {
            std::uint32_t word = 0;
            std::memcpy(&word, &value, 4);
            Put32(pixels, word);
        }
    }
    std::vector<std::uint8_t> file = {'I', 'I', 42, 0};
    Put32(file, 8);
    const std::uint32_t data_at = 8 + 2 + 9 * 12 + 4;
    const std::uint16_t entries[9][2] = {{256, 0}, {257, 0}, {258, 0}, {259, 1}, {262, 1}, {273, 0}, {277, 1}, {279, 0}, {339, 0}};
    Put16(file, 9);
    for (const auto& entry : entries) {
        Put16(file, entry[0]);
        const bool long_value = entry[0] == 256 || entry[0] == 257 || entry[0] == 273 || entry[0] == 279;
        Put16(file, long_value ? 4 : 3);
        Put32(file, 1);
        const std::uint32_t value = entry[0] == 256   ? static_cast<std::uint32_t>(width)
                                    : entry[0] == 257 ? static_cast<std::uint32_t>(depth)
                                    : entry[0] == 258 ? static_cast<std::uint32_t>(bits)
                                    : entry[0] == 273 ? data_at
                                    : entry[0] == 279 ? static_cast<std::uint32_t>(pixels.size())
                                    : entry[0] == 339 ? (bits == 32 ? 3u : 1u)
                                                      : entry[1];
        if (long_value) {
            Put32(file, value);
        } else {
            Put16(file, static_cast<std::uint16_t>(value));
            Put16(file, 0);
        }
    }
    Put32(file, 0);
    file.insert(file.end(), pixels.begin(), pixels.end());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
}

bool SameMaps(const poligon::TerrainMaps& a, const poligon::TerrainMaps& b) {
    return poligon::HashTerrainMaps(a) == poligon::HashTerrainMaps(b) && a.map_first_x == b.map_first_x && a.map_first_z == b.map_first_z &&
           a.height.first_x == b.height.first_x && a.height.first_z == b.height.first_z;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    if (argc != 2) {
        std::printf("usage: land_import_test OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path folder = fs::path(argv[1]) / "land_import_test";
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder, ec);
    std::string error;

    // --- Heights: one hill over 257 x 257 points, the same from every format ---
    const int side = 257;
    std::vector<float> hill(static_cast<size_t>(side) * side);
    for (int z = 0; z < side; ++z) {
        for (int x = 0; x < side; ++x) {
            const float dx = static_cast<float>(x - 128) / 60.0f;
            const float dz = static_cast<float>(z - 100) / 60.0f;
            hill[static_cast<size_t>(z) * side + static_cast<size_t>(x)] = std::round(200.0f * std::exp(-(dx * dx + dz * dz)));  // whole units
        }
    }
    std::vector<std::uint16_t> hill16;
    std::vector<std::uint8_t> hill8;
    for (const float value : hill) {
        hill16.push_back(static_cast<std::uint16_t>(value));
        hill8.push_back(static_cast<std::uint8_t>(value));
    }
    WritePng16(folder / "hill16.png", side, side, hill16);
    stbi_write_png((folder / "hill8.png").string().c_str(), side, side, 1, hill8.data(), side);
    WriteTiff(folder / "hill8.tif", side, side, 8, hill);
    WriteTiff(folder / "hill16.tif", side, side, 16, hill);
    WriteTiff(folder / "hill32.tif", side, side, 32, hill);
    {
        std::vector<std::uint8_t> raw16;
        std::vector<std::uint8_t> raw32;
        for (const float value : hill) {
            Put16(raw16, static_cast<std::uint16_t>(value));
            std::uint32_t word = 0;
            std::memcpy(&word, &value, 4);
            Put32(raw32, word);
        }
        std::ofstream(folder / "hill.r16", std::ios::binary).write(reinterpret_cast<const char*>(raw16.data()), static_cast<std::streamsize>(raw16.size()));
        std::ofstream(folder / "hill.r32", std::ios::binary).write(reinterpret_cast<const char*>(raw32.data()), static_cast<std::streamsize>(raw32.size()));
    }
    poligon::HeightFileSettings file;
    file.spacing = 2.0f;
    file.scale = 0.1f;
    file.offset = 100.0f;
    std::vector<std::pair<std::string, std::string>> formats = {{"hill16.png", "u16"}, {"hill8.png", "u16"}, {"hill8.tif", "u16"},
                                                                {"hill16.tif", "u16"}, {"hill32.tif", "u16"}, {"hill.r16", "u16"},
                                                                {"hill.r32", "f32"}};
    poligon::HeightMap first;
    bool all_same = true;
    for (const auto& [name, format] : formats) {
        poligon::HeightMap map;
        file.raw_format = format;
        const bool read = poligon::ImportHeightMap((folder / name).string(), file, map, error);
        if (!read) {
            std::printf("  %s: %s\n", name.c_str(), error.c_str());
        }
        all_same = all_same && read && map.width == side && map.depth == side && map.spacing == 2.0f;
        if (read && first.IsEmpty()) {
            first = map;
        }
        all_same = all_same && read && map.heights == first.heights;
    }
    Expect(all_same, "heights read the same from 16- and 8-bit PNG, 8-, 16- and 32-bit TIFF and u16 and f32 raw");
    float lowest = 0.0f;
    float highest = 0.0f;
    first.GetHeightRange(lowest, highest);
    Expect(lowest == 100.0f && std::fabs(highest - 120.0f) < 1e-4f, "with the scale and offset: 100 to 120 m");
    file.raw_format = "u16";
    file.raw_width = 100;
    file.raw_depth = 100;
    Expect(!poligon::ImportHeightMap((folder / "hill.r16").string(), file, first, error) && error.find("land.raw") != std::string::npos,
           "a raw file of another size is refused, naming land.raw");

    // --- A level of heights with a mask, water from a mask and from shapes ---
    // forest: the western half (bright), field: nothing; water: a pool from the mask in the north-east corner,
    // a lake drawn as a shape with its level given in the south-west.
    std::vector<std::uint8_t> forest(64 * 64);
    std::vector<std::uint8_t> water_mask(64 * 64);
    for (int z = 0; z < 64; ++z) {
        for (int x = 0; x < 64; ++x) {
            forest[static_cast<size_t>(z) * 64 + static_cast<size_t>(x)] = x < 32 ? 255 : 0;
            const float dx = static_cast<float>(x) - 54.0f;
            const float dz = static_cast<float>(z) - 10.0f;
            water_mask[static_cast<size_t>(z) * 64 + static_cast<size_t>(x)] = dx * dx + dz * dz < 25.0f ? 255 : 0;
        }
    }
    stbi_write_png((folder / "forest.png").string().c_str(), 64, 64, 1, forest.data(), 64);
    stbi_write_png((folder / "water.png").string().c_str(), 64, 64, 1, water_mask.data(), 64);
    std::ofstream(folder / "lakes.txt", std::ios::binary) << "poligon-water 1\n# a lake with its level\nwater 99\npoint 40 400\npoint 120 400\npoint 120 470\npoint 40 470\n";
    std::ofstream(folder / "import.level", std::ios::binary) << "poligon-level 1\n"
                                                                 "land heights\n"
                                                                 "land.heights hill16.png\n"
                                                                 "land.spacing 2\n"
                                                                 "land.map_spacing 4\n"
                                                                 "land.scale 0.1\n"
                                                                 "land.offset 100\n"
                                                                 "land.map forest forest.png\n"
                                                                 "land.water_mask water.png\n"
                                                                 "land.water lakes.txt\n"
                                                                 "world tests/import\n"
                                                                 "world.patch_size 128\n"
                                                                 "world.background_spacing 16\n"
                                                                 "player_start 256 256 0\n"
                                                                 "plant trees/pine\n"
                                                                 "spacing 8\n"
                                                                 "density 0.05\n"
                                                                 "map forest 0.5 1 0.05\n";
    poligon::Level level;
    Expect(poligon::LoadLevel((folder / "import.level").string().c_str(), level, error, poligon::GetLevelLandWords()), "the level of heights is read");
    Expect(level.land_source == poligon::LevelLandSource::Heights && level.land.maps.size() == 1 && level.land.water == "lakes.txt" &&
               fs::equivalent(level.folder, folder, ec),
           "its source, map, water and folder are read");
    Expect(poligon::CheckLevelLand(level, error), "its settings fit");
    poligon::TerrainMaps maps;
    Expect(poligon::LoadLevelLandHeights(level, maps, error), "its land is read");
    Expect(maps.height.width == side && maps.map_width == 129 && maps.map_spacing == 4.0f, "heights and the map grid");
    const std::vector<std::string> names = maps.ListMaps();
    Expect(names == std::vector<std::string>({"water_level", "water_distance", "forest"}), "the land has water and the forest map, nothing else");
    const std::vector<float>* forest_map = maps.FindMap("forest");
    Expect(forest_map != nullptr && maps.Sample(*forest_map, 20.0f, 256.0f) > 0.99f && maps.Sample(*forest_map, 480.0f, 256.0f) < 0.01f,
           "the mask is stretched over the land: forest in the west, none in the east");
    Expect(maps.lakes.size() == 2, "two pieces of water: the pool from the mask, the lake from the shape");
    if (maps.lakes.size() == 2) {
        // The pool lies on the hill's flank in the north-east: its level is the lowest ground on its shore.
        const poligon::Lake& pool = maps.lakes[0].center.y < maps.lakes[1].center.y ? maps.lakes[0] : maps.lakes[1];
        const poligon::Lake& lake = maps.lakes[0].center.y < maps.lakes[1].center.y ? maps.lakes[1] : maps.lakes[0];
        std::printf("  pool: level %.3f depth %.3f area %.0f; lake: level %.3f depth %.3f area %.0f\n", static_cast<double>(pool.level), static_cast<double>(pool.max_depth),
                    static_cast<double>(pool.area), static_cast<double>(lake.level), static_cast<double>(lake.max_depth), static_cast<double>(lake.area));
        Expect(lake.level == 99.0f, "the shape's level is kept");
        Expect(std::fabs(maps.GetWaterDepth(80.0f, 435.0f) - 2.0f) < 0.5f, "the ground is dug about 2 m under the middle of the lake");
        Expect(pool.level > 100.0f && pool.max_depth > 0.0f, "the pool's level comes from its shore");
        Expect(maps.GetWaterDepth(80.0f, 300.0f) == 0.0f && maps.Sample(maps.water_distance, 80.0f, 435.0f) == 0.0f &&
                   std::fabs(maps.Sample(maps.water_distance, 80.0f, 300.0f) - 96.0f) < 8.0f,
               "dry land has no depth; the distance to water is 0 in it and about 96 m north of the lake");
    }

    // --- Its patches equal the windows of the whole land, cut and cooked ---
    std::vector<poligon::GroundLayer> layers;
    std::vector<poligon::PlantRule> rules;
    Expect(poligon::ReadLevelLand(level, layers, rules, error) && rules.size() == 1 && rules[0].conditions.named.size() == 1,
           "the rule on the named map is read");
    const poligon::LandFromMaps land(maps, 128.0, glm::dvec3(0.0), nullptr, 0, 1u, 16.0f);
    bool windows = true;
    for (int z = 0; z < 4; ++z) {
        for (int x = 0; x < 4; ++x) {
            const glm::vec2 low(static_cast<float>(x) * 128.0f, static_cast<float>(z) * 128.0f);
            windows = windows && SameMaps(land.CutPatch({x, z}).maps, poligon::CutTerrainMaps(maps, low, low + glm::vec2(128.0f), poligon::kLandPatchMargin));
        }
    }
    Expect(windows, "every patch is the window of the whole land, its named maps too");
    Expect(land.GetInfo().map_names == names, "the land's description names its maps");
    bool cooked = false;
    const fs::path cooked_folder = folder / "land";
    Expect(poligon::CookLevelLand(level, cooked_folder.string(), cooked, error) && cooked, "the level's land is cooked");
    Expect(poligon::IsLevelLandCooked(level, cooked_folder.string()), "and is up to date");
    poligon::AssetLibrary library;
    Expect(library.Open(cooked_folder.string().c_str(), error), "the cooked folder opens");
    poligon::LandFromFiles from_files(library, "tests/import", glm::dvec3(0.0));
    bool read_back = from_files.IsOpen() && from_files.GetInfo().map_names == names;
    for (int z = 0; z < 4 && read_back; ++z) {
        for (int x = 0; x < 4; ++x) {
            read_back = read_back && SameMaps(from_files.GetPatch({x, z})->maps, land.CutPatch({x, z}).maps);
        }
    }
    Expect(read_back, "the cooked patches read back equal to the bit, named maps and names too");
    // A rule on the named map plants only where the forest is.
    int west = 0;
    int east = 0;
    for (int z = 0; z < 4; ++z) {
        for (int x = 0; x < 4; ++x) {
            const glm::vec2 low(static_cast<float>(x) * 128.0f, static_cast<float>(z) * 128.0f);
            for (const poligon::PlantPlacement& plant :
                 poligon::PlacePlantsInRectangle(from_files.GetPatch({x, z})->maps, rules[0], glm::vec2(256.0f), 1000.0f, low, low + glm::vec2(128.0f), 1)) {
                (plant.position.x < 256.0f ? west : east) += 1;
            }
        }
    }
    std::printf("  trees where forest > 0.5: %d in the west, %d in the east\n", west, east);
    Expect(west > 100 && east < west / 50, "trees where forest > 0.5: in the western half only");
    // A changed mask cooks it again.
    stbi_write_png((folder / "forest.png").string().c_str(), 64, 64, 1, water_mask.data(), 64);
    std::filesystem::last_write_time(folder / "forest.png", std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5), ec);
    Expect(!poligon::IsLevelLandCooked(level, cooked_folder.string()), "a changed picture makes the cooked land out of date");

    // --- Land of heights alone: flat, no maps; a LevelLand opens on it ---
    poligon::Level flat;
    Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.size 512 256\nland.height 3\nworld tests/flat\nworld.patch_size 128\nworld.background_spacing 32\n"
                               "player_start 10 10 0\nground ground/grass\nslope 0 30 5\n",
                               flat, error, poligon::GetLevelLandWords()),
           "a flat level is read");
    poligon::TerrainMaps flat_maps;
    Expect(poligon::LoadLevelLandHeights(flat, flat_maps, error) && flat_maps.ListMaps().empty() && flat_maps.height.width == 513 &&
               flat_maps.height.depth == 257 && flat_maps.map_width == 257,
           "flat land of 512 x 256 m has heights and a map grid, no maps");
    const poligon::LandFromMaps flat_land(flat_maps, 128.0, glm::dvec3(0.0), nullptr, 0, 1u, 32.0f);
    const poligon::LandPatch flat_patch = flat_land.CutPatch({1, 1});
    Expect(flat_patch.maps.ListMaps().empty() && flat_patch.maps.water_level.empty() && flat_patch.maps.named_maps.empty(), "its patches hold heights alone");
    poligon::PlantRule on_slope;
    on_slope.density = 0.05f;
    on_slope.spacing = 4.0f;
    on_slope.conditions.slope_degrees = {0.0f, 10.0f, 2.0f};
    poligon::PlantRule on_moisture = on_slope;
    on_moisture.conditions.moisture = {0.0f, 1.0f, 0.1f};
    poligon::PlantRule on_forest = on_slope;
    on_forest.conditions.named.push_back({"forest", {0.5f, 1.0f, 0.1f}});
    const auto count = [&](const poligon::PlantRule& rule) {
        return poligon::PlacePlantsInRectangle(flat_patch.maps, rule, glm::vec2(256.0f), 1000.0f, glm::vec2(128.0f), glm::vec2(256.0f), 1).size();
    };
    Expect(count(on_slope) > 20 && count(on_moisture) == 0 && count(on_forest) == 0, "rules on slope plant on it, rules on maps it lacks plant nothing");
    const fs::path flat_folder = folder / "flat_land";
    bool flat_cooked = false;
    Expect(poligon::CookLevelLand(flat, flat_folder.string(), flat_cooked, error) && flat_cooked, "the flat land is cooked");
    poligon::PhysicsWorld physics;
    poligon::LevelLand opened;
    poligon::LevelLandSettings settings;
    settings.folder = flat_folder.string();
    Expect(opened.Open({nullptr, nullptr, &physics}, flat, settings, error), "a LevelLand without a cooker opens the cooked flat land");
    Expect(opened.GetHeight(100.0, 50.0) == 3.0 && opened.GetInfo().size_x == 512.0f && opened.GetInfo().size_z == 256.0f, "with its heights and size");
    poligon::Level other = flat;
    other.land.height = 4.0f;
    poligon::LevelLand refused;
    Expect(!refused.Open({nullptr, nullptr, &physics}, other, settings, error) && error.find("asset_cooker --level") != std::string::npos,
           "without a cooker, land out of date is an error that says how to cook it");

    // --- Old levels read and write back as they were ---
    const fs::path source = fs::path(__FILE__).parent_path().parent_path().parent_path();
    for (const char* name : {"tools/forest_scene/forest.level", "tests/editor/land.level", "examples/scene/scene_land/land.level"}) {
        poligon::Level old;
        std::string text;
        poligon::ReadFileText(source / name, text);
        // The level's own lines: the scene's entity blocks are not ParseLevel's.
        std::string own;
        int depth = 0;
        for (size_t start = 0; start < text.size();) {
            const size_t end = std::min(text.find('\n', start), text.size());
            const std::string line = text.substr(start, end - start);
            const std::string word = line.substr(0, line.find_first_of(" \t\r"));
            if (word == "entity") {
                ++depth;
            } else if (word == "end" && depth > 0) {
                --depth;
            } else if (depth == 0) {
                own += line + "\n";
            }
            start = end + 1;
        }
        text = own;
        const bool read = poligon::ParseLevel(text, old, error, poligon::GetLevelLandWords());
        poligon::Level again;
        const bool same = read && poligon::ParseLevel(poligon::WriteLevel(old), again, error, poligon::GetLevelLandWords()) &&
                          poligon::WriteLevel(again) == poligon::WriteLevel(old) && old.land_source == poligon::LevelLandSource::Generator &&
                          poligon::WriteLevel(old).find("land ") == std::string::npos;
        Expect(same, (std::string(name) + " reads as the generator's land and writes back as it was").c_str());
    }
    return test::ExitCode();
}
