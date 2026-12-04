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

// Water on sloping land (2026-12-04): a lake dug into a hillside has slopes, not walls, as far as they take; a lake
// with a level over its low side is held by a dam; a river ending on a slope does not flood the land below it; a river
// comes down into the lake it ends in gently; nowhere a step between neighbouring points.
void CheckSlopes(const fs::path& folder) {
    using test::Expect;
    std::string error;
    const int side = 513;
    std::vector<std::uint16_t> heights(static_cast<size_t>(side) * side);
    const auto ground_at = [](float x, float z) {
        return z < 256.0f ? 5.0f + 0.15f * x : 10.0f + 0.01f * (512.0f - x) + 0.08f * std::fabs(z - 384.0f);
    };
    for (int z = 0; z < side; ++z) {
        for (int x = 0; x < side; ++x) {
            heights[static_cast<size_t>(z) * side + static_cast<size_t>(x)] = static_cast<std::uint16_t>(std::lround(ground_at(static_cast<float>(x), static_cast<float>(z)) * 100.0f));
        }
    }
    WritePng16(folder / "slopes.png", side, side, heights);
    std::ofstream(folder / "slopes.txt", std::ios::binary)
        << "poligon-water 1\n"
           "water\nbank 0.3\nbank_slope 8\nbed natural\npoint 150 60\npoint 250 60\npoint 250 180\npoint 150 180\n"  // into the hillside, a bank
           "water\npoint 320 60\npoint 420 60\npoint 420 180\npoint 320 180\n"                                         // into the hillside, no bank
           "water 20\nbank 0.5\nbank_slope 3\npoint 40 120\npoint 100 120\npoint 100 200\npoint 40 200\n"        // a level over its low side
           "water\nbank 0.3\nbank_slope 8\nbed natural\npoint 440 340\npoint 510 340\npoint 510 430\npoint 440 430\n"  // in the valley
           "river\nbank 0.5\nbank_slope 2\nbed channel\ndepth 1.5\npoint 20 384 20\npoint 150 384 20\npoint 260 384 20\npoint 460 384 20\n"
           "river\nbank 0.5\nbank_slope 2\nbed channel\ndepth 1.5\npoint 300 470 6\npoint 400 470 6\n"  // ends on a slope
           "river\nbank 0.5\nbank_slope 2\nbed channel\ndepth 1.5\npoint 40 470 16\npoint 120 470 16\npoint 150 455 16\npoint 120 440 16\npoint 40 440 16\n";  // a hairpin
    poligon::Level level;
    Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.heights slopes.png\nland.scale 0.01\nland.water slopes.txt\nworld tests/slopes\n"
                               "world.patch_size 256\nworld.background_spacing 32\nplayer_start 10 10 0\n",
                               level, error, poligon::GetLevelLandWords()),
           "a level on sloping land is read");
    level.folder = folder.string();
    poligon::TerrainMaps maps;
    const bool loaded = poligon::LoadLevelLandHeights(level, maps, error);
    Expect(loaded && maps.lakes.size() == 4 && maps.rivers.size() == 3,
           ("its land is read: " + std::to_string(loaded) + ", " + std::to_string(maps.height.width) + " wide, " + std::to_string(maps.lakes.size()) + " lakes, " + std::to_string(maps.rivers.size()) + " rivers " + error).c_str());
    if (maps.lakes.size() != 4 || maps.rivers.size() != 3) {
        return;
    }
    const poligon::HeightMap& ground = maps.height;
    float step = 0.0f;
    int step_x = 0;
    int step_z = 0;
    for (int z = 0; z + 1 < side; ++z) {
        for (int x = 0; x + 1 < side; ++x) {
            if ((z >= 250 && z <= 262) || (x >= 125 && x <= 155 && z >= 445 && z <= 465)) {
                continue;  // where the two lands of the test meet; the inside of the hairpin, pinched (it is told)
            }
            const float here = ground.heights[static_cast<size_t>(z) * side + static_cast<size_t>(x)];
            for (const float there : {ground.heights[static_cast<size_t>(z) * side + static_cast<size_t>(x + 1)], ground.heights[static_cast<size_t>(z + 1) * side + static_cast<size_t>(x)]}) {
                if (std::fabs(there - here) > step) {
                    step = std::fabs(there - here);
                    step_x = x;
                    step_z = z;
                }
            }
        }
    }
    std::printf("  slopes: largest step %.3f m at %d %d\n", static_cast<double>(step), step_x, step_z);
    for (size_t i = 0; i < maps.lakes.size(); ++i) {
        std::printf("  lake %zu: level %.2f, %.0f m2, deepest %.2f\n", i, static_cast<double>(maps.lakes[i].level), static_cast<double>(maps.lakes[i].area), static_cast<double>(maps.lakes[i].max_depth));
    }
    for (size_t r = 0; r < maps.rivers.size(); ++r) {
        const poligon::River& river = maps.rivers[r];
        float fall = 0.0f;
        for (size_t k = 1; k < river.stations.size(); ++k) {
            const float run = glm::length(river.stations[k].position - river.stations[k - 1].position);
            fall = std::max(fall, (river.stations[k - 1].level - river.stations[k].level) / std::max(run, 1e-3f));
        }
        std::printf("  river %zu: %.2f to %.2f, %.0f m2, steepest fall %.3f\n", r, static_cast<double>(river.stations.front().level), static_cast<double>(river.stations.back().level),
                    static_cast<double>(river.area), static_cast<double>(fall));
        if (r == 0) {
            Expect(fall < 0.04f, "the river comes down into the lake it ends in gently (its drop spread out, no step at its mouth)");
        } else if (r == 2) {
            std::printf("  hairpin: tightest bend %.2f, ground at its axis %.2f under its level %.2f\n", static_cast<double>(poligon::GetTightestBend(river)),
                        static_cast<double>(ground.GetHeight(100.0f, 470.0f)), static_cast<double>(river.stations[river.stations.size() / 4].level));
            Expect(poligon::GetTightestBend(river) < 1.0f && ground.GetHeight(100.0f, 470.0f) < river.stations[river.stations.size() / 4].level - 1.0f,
                   "a hairpin is laid: its channel dug, its bend told as tighter than half its width");
        } else {
            Expect(river.area < 3.0f * 6.0f * 100.0f, "a river ending on a slope does not flood the land below it");
        }
    }
    Expect(step < 1.2f, "nowhere a step between neighbouring points: banks cut back up the hillside (at most 1 in 1.5), no walls");
    const poligon::Lake& no_bank = maps.lakes[1];
    Expect(ground.GetHeight(423.0f, 120.0f) < no_bank.level + 2.0f && ground.GetHeight(380.0f, 179.0f) < no_bank.level,
           "a lake dug into the hillside without a bank: the ground beside it comes down to its water, no wall");
    const poligon::Lake& dammed = maps.lakes[2];
    Expect(dammed.level == 20.0f && dammed.area > 0.9f * 60.0f * 80.0f && ground.GetHeight(38.0f, 160.0f) > 20.2f && ground.GetHeight(30.0f, 160.0f) < 20.0f,
           "a lake with its level over its low side is held by a dam: its crest over the water, its outer side going down");

    // A reservoir: a lake in the valley with its level over the valley's floor lifts the river ending in it, and backs up
    // its valley beside the river (no river standing over its banks); a river leaving a dammed lake does not drain it.
    std::ofstream(folder / "reservoir.txt", std::ios::binary)
        << "poligon-water 1\n"
           "water 13\nbank 0.5\nbank_slope 3\npoint 440 340\npoint 510 340\npoint 510 430\npoint 440 430\n"
           "river\nbank 0.5\nbank_slope 2\nbed channel\ndepth 1.5\npoint 200 384 10\npoint 470 384 10\n"
           "water 20\nbank 0.5\nbank_slope 3\npoint 40 120\npoint 100 120\npoint 100 200\npoint 40 200\n"
           "river\nbank 0.5\nbank_slope 2\nbed channel\ndepth 1\npoint 80 160 6\npoint 160 160 6\n";
    poligon::Level reservoir_level = level;
    reservoir_level.land.water = "reservoir.txt";
    poligon::TerrainMaps reservoir;
    Expect(poligon::LoadLevelLandHeights(reservoir_level, reservoir, error) && reservoir.lakes.size() == 2 && reservoir.rivers.size() == 2, "a reservoir's land is read");
    if (reservoir.lakes.size() == 2 && reservoir.rivers.size() == 2) {
        const poligon::Lake& backed = reservoir.lakes[0].level == 13.0f ? reservoir.lakes[0] : reservoir.lakes[1];
        const poligon::Lake& held = reservoir.lakes[0].level == 13.0f ? reservoir.lakes[1] : reservoir.lakes[0];
        std::printf("  reservoir: %.0f m2 (drawn 6300), river lifted %.2f, depth beside the river at x 420 %.2f; dammed lake %.0f m2\n", static_cast<double>(backed.area),
                    static_cast<double>(reservoir.rivers[0].raised), static_cast<double>(reservoir.GetWaterDepth(420.0f, 392.0f)), static_cast<double>(held.area));
        Expect(reservoir.rivers[0].raised > 0.5f && backed.area > 6300.0f && reservoir.GetWaterDepth(420.0f, 392.0f) > 0.0f,
               "the reservoir lifts the river and backs up its valley beside it");
        Expect(held.area < 1.1f * 60.0f * 80.0f, "a river leaving a dammed lake does not drain it over the land");
    }
}

// Rivers: their lines, levels on sloping land, joins, given levels on flat land, banks, a curved axis, a mouth in a lake.
void CheckRivers(const fs::path& folder) {
    using test::Expect;
    std::string error;
    // --- Rivers ---
    {
        const char* text = "poligon-water 1\nriver\ndepth 2\nbed natural\npoint 10 20 6\nlevel 9.5\npoint 100 20.5 8\npoint 200 30 10\nlevel 8\n";
        std::vector<poligon::WaterShape> shapes;
        Expect(poligon::ParseWaterShapes(text, shapes, error) && shapes.size() == 1 && shapes[0].kind == poligon::WaterKind::River && shapes[0].points.size() == 3 &&
                   shapes[0].widths[1] == 8.0f && shapes[0].levels[0] == 9.5f && std::isnan(shapes[0].levels[1]) && shapes[0].levels[2] == 8.0f,
               "a river's points with widths and levels given at some of them are read");
        Expect(poligon::WriteWaterShapes(shapes) == text, "and written back as they were");
        for (const char* wrong : {"poligon-water 1\nriver\npoint 1 2\npoint 3 4 5\n", "poligon-water 1\nriver\npoint 1 2 3\n", "poligon-water 1\nwater\npoint 1 2\nlevel 3\n",
                                  "poligon-water 1\nriver\nlevel 3\n", "poligon-water 1\nriver\npoint 1 2 0\npoint 3 4 5\n"}) {
            Expect(!poligon::ParseWaterShapes(wrong, shapes, error) && error.find("line ") == 0, (std::string("refused, naming the line: ") + error).c_str());
        }
    }
    // Sloping land: 512 x 512 m, falling 2 m every 100 m along z, a valley along x = 256 rising 1 in 20 to the sides.
    {
        std::ofstream slope(folder / "slope.r32", std::ios::binary);
        for (int z = 0; z < 257; ++z) {
            for (int x = 0; x < 257; ++x) {
                const float meters = 50.0f - 0.02f * (2.0f * static_cast<float>(z)) + 0.05f * std::fabs(2.0f * static_cast<float>(x) - 256.0f);
                slope.write(reinterpret_cast<const char*>(&meters), 4);
            }
        }
    }
    std::ofstream(folder / "rivers.txt", std::ios::binary) << "poligon-water 1\n"
                                                              "water\nbed natural\npoint 200 440\npoint 320 440\npoint 320 500\npoint 200 500\n"  // a lake in the south
                                                              "river\nbed natural\ndepth 1.5\npoint 256 20 10\npoint 258 200 12\npoint 256 470 14\n"  // down the valley into it
                                                              "river\ndepth 0.8\npoint 60 240 5\npoint 254 260 5\n";  // a stream into the river from the west
    poligon::Level river_level;
    Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.heights slope.r32\nland.raw 257 257 f32\nland.spacing 2\nland.map_spacing 2\nland.water rivers.txt\n"
                               "world tests/rivers\nworld.patch_size 256\nworld.background_spacing 32\nplayer_start 10 10 0\n",
                               river_level, error, poligon::GetLevelLandWords()),
           "a level with rivers is read");
    river_level.folder = folder.string();
    poligon::TerrainMaps river_maps;
    Expect(poligon::LoadLevelLandHeights(river_level, river_maps, error) && river_maps.rivers.size() == 2 && river_maps.lakes.size() == 1, ("two rivers and a lake: " + error).c_str());
    if (river_maps.rivers.size() == 2 && river_maps.lakes.size() == 1) {
        const poligon::River& main = river_maps.rivers[0];
        const poligon::River& stream = river_maps.rivers[1];
        bool falling = true;
        for (const poligon::River* river : {&main, &stream}) {
            for (size_t i = 1; i < river->stations.size(); ++i) {
                falling = falling && river->stations[i].level <= river->stations[i - 1].level;
            }
        }
        Expect(falling, "levels never rise downstream");
        // From the banks: on the valley's floor the level stands just under the ground beside the water (half its width
        // and a point out), not on the ground at its axis; a slope of 2% gives about 2 m every 100 m.
        const poligon::RiverStation& middle = main.stations[main.stations.size() / 2];
        const float bank = 50.0f - 0.02f * middle.position.y + 0.05f * (0.5f * middle.width + 2.0f);
        std::printf("  river: %.2f at the source, %.2f in the middle (bank %.2f), %.2f at the mouth, %.0f m2 of water; stream %.2f to %.2f, %.0f m2\n",
                    static_cast<double>(main.stations.front().level), static_cast<double>(middle.level), static_cast<double>(bank),
                    static_cast<double>(main.stations.back().level), static_cast<double>(main.area), static_cast<double>(stream.stations.front().level),
                    static_cast<double>(stream.stations.back().level), static_cast<double>(stream.area));
        Expect(std::fabs(middle.level - bank) < 0.4f && middle.level <= bank + 0.01f, "the level comes from the banks on sloping land");
        Expect(main.area < 1.3f * 470.0f * 12.0f && stream.area < 1.3f * 195.0f * 5.0f && main.area > 0.7f * 450.0f * 12.0f,
               "the water stays between the banks: about its length times its width");
        Expect(std::fabs(main.stations.back().level - river_maps.lakes[0].level) < 1e-4f, "the river ends at the lake's level");
        // The stream ends in the river at the river's level there.
        float nearest = 1.0e9f;
        float there = 0.0f;
        for (const poligon::RiverStation& station : main.stations) {
            const float away = glm::length(station.position - stream.stations.back().position);
            if (away < nearest) {
                nearest = away;
                there = station.level;
            }
        }
        Expect(std::fabs(stream.stations.back().level - there) < 0.05f, "the stream ends at the river's level where it joins it");
        Expect(stream.end_left < poligon::GetRiverLength(stream) || stream.end_right < poligon::GetRiverLength(stream), "its water is drawn up to the river's edge");
        // The maps rules read.
        const std::vector<float>* wet = river_maps.FindMap("river");
        const glm::vec2 axis = main.stations[main.stations.size() / 3].position;
        Expect(wet != nullptr && river_maps.Sample(*wet, axis.x, axis.y) > 0.5f && river_maps.Sample(*wet, 100.0f, 100.0f) < 0.5f,
               "the map \"river\" is 1 on a river's water, 0 away from it");
        Expect(river_maps.GetWaterDepth(axis.x, axis.y) > 0.5f && river_maps.Sample(river_maps.water_distance, axis.x, axis.y) == 0.0f &&
                   std::fabs(river_maps.Sample(river_maps.water_distance, axis.x + 30.0f, axis.y) - 24.0f) < 4.0f,
               "water depth on its axis, the distance to water beside it, as at a lake");
    }
    // Flat land: levels given at the source and the mouth give the fall, the bed is dug under it and the banks cut 1 in 2.
    std::ofstream(folder / "flat_river.txt", std::ios::binary) << "poligon-water 1\nriver\nbed dish\ndepth 1\nshore 2\npoint 20 100 8\nlevel 9.5\npoint 220 100 8\nlevel 7.5\n";
    poligon::Level flat_river;
    Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.size 256\nland.height 10\nland.water flat_river.txt\nworld tests/flat_river\nworld.patch_size 128\n"
                               "world.background_spacing 32\nplayer_start 10 10 0\n",
                               flat_river, error, poligon::GetLevelLandWords()),
           "a flat level with a river is read");
    flat_river.folder = folder.string();
    poligon::TerrainMaps flat_river_maps;
    Expect(poligon::LoadLevelLandHeights(flat_river, flat_river_maps, error) && flat_river_maps.rivers.size() == 1, "its land is read");
    if (flat_river_maps.rivers.size() == 1) {
        const poligon::River& river = flat_river_maps.rivers[0];
        float half_way = 0.0f;
        for (const poligon::RiverStation& station : river.stations) {
            half_way = std::fabs(station.position.x - 120.0f) < 2.0f ? station.level : half_way;
        }
        const poligon::HeightMap& ground = flat_river_maps.height;
        std::printf("  flat: %.2f at the source, %.2f half way, %.2f at the mouth; the axis half way at %.2f, the bank 2 m out at %.2f\n",
                    static_cast<double>(river.stations.front().level), static_cast<double>(half_way), static_cast<double>(river.stations.back().level),
                    static_cast<double>(ground.GetHeight(120.0f, 100.0f)), static_cast<double>(ground.GetHeight(120.0f, 106.0f)));
        Expect(river.stations.front().level == 9.5f && river.stations.back().level == 7.5f && std::fabs(half_way - 8.5f) < 0.05f,
               "the given levels at the source and the mouth, along the axis between them");
        Expect(std::fabs(ground.GetHeight(120.0f, 100.0f) - (half_way - 1.0f)) < 0.05f, "the bed dug 1 m under the water in the middle");
        Expect(std::fabs(ground.GetHeight(120.0f, 106.0f) - (half_way + 1.0f)) < 0.1f && ground.GetHeight(120.0f, 120.0f) == 10.0f,
               "the bank cut down 1 in 2 beside the water, the land beyond as it was");
    }

    // A channel: on flat land at 10 m, banks 0.5 m above the water and 1 in 2, the slope going on under the water to 1.5 m.
    std::ofstream(folder / "channel.txt", std::ios::binary) << "poligon-water 1\nriver\nbed channel\ndepth 1.5\nbank 0.5\nbank_slope 2\npoint 20 100 10\npoint 220 100 10\n";
    poligon::Level channel_level;
    Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.size 256\nland.height 10\nland.water channel.txt\nworld tests/channel\nworld.patch_size 128\n"
                               "world.background_spacing 32\nplayer_start 10 10 0\n",
                               channel_level, error, poligon::GetLevelLandWords()),
           "a level with a channel is read");
    channel_level.folder = folder.string();
    poligon::TerrainMaps channel;
    Expect(poligon::LoadLevelLandHeights(channel_level, channel, error) && channel.rivers.size() == 1, "its land is read");
    if (channel.rivers.size() == 1) {
        const poligon::HeightMap& ground = channel.height;
        std::printf("  channel: level %.2f; the ground across it %.2f (axis) %.2f (1 m in) %.2f (0.5 m out) %.2f (2 m out)\n",
                    static_cast<double>(channel.rivers[0].stations[10].level), static_cast<double>(ground.GetHeight(120.0f, 100.0f)),
                    static_cast<double>(ground.GetHeight(120.0f, 104.0f)), static_cast<double>(ground.GetHeight(120.0f, 105.5f)), static_cast<double>(ground.GetHeight(120.0f, 107.0f)));
        Expect(std::fabs(channel.rivers[0].stations[10].level - 9.5f) < 1e-4f, "its water stands its bank, 0.5 m, under the land");
        Expect(std::fabs(ground.GetHeight(120.0f, 100.0f) - 8.0f) < 0.01f && std::fabs(ground.GetHeight(120.0f, 104.0f) - 9.0f) < 0.05f,
               "under the water its bank's slope goes on: 0.5 m deep a meter in, 1.5 m on its flat bottom");
        Expect(std::fabs(ground.GetHeight(120.0f, 105.5f) - 9.75f) < 0.05f && ground.GetHeight(120.0f, 107.0f) == 10.0f, "above the water the bank rises 1 in 2 to the land");
    }
    // --- Banks above the water, a curved axis, a river's bed going on into a lake ---
    {
        const char* text = "poligon-water 1\nwater\nbank 0.3\nbank_slope 8\npoint 1 2\npoint 3 4\npoint 5 6\nriver\nbank 0.5\nbank_slope 2\npoint 0 0 4\npoint 10 0 4\n";
        std::vector<poligon::WaterShape> shapes;
        Expect(poligon::ParseWaterShapes(text, shapes, error) && shapes.size() == 2 && shapes[0].bank == 0.3f && shapes[0].bank_slope == 8.0f && shapes[1].bank == 0.5f &&
                   poligon::WriteWaterShapes(shapes) == text,
               "banks and their slopes are read and written back");
        const std::vector<glm::vec2> axis = {{0.0f, 0.0f}, {50.0f, 40.0f}, {100.0f, 0.0f}};
        const glm::vec2 middle = poligon::RiverCurvePoint(axis, 0, 0.5f);
        const float off_chord = std::fabs((middle.x - 0.0f) * 40.0f - (middle.y - 0.0f) * 50.0f) / std::sqrt(50.0f * 50.0f + 40.0f * 40.0f);
        Expect(glm::length(poligon::RiverCurvePoint(axis, 0, 0.0f) - axis[0]) < 1e-4f && glm::length(poligon::RiverCurvePoint(axis, 0, 1.0f) - axis[1]) < 1e-3f &&
                   off_chord > 1.0f,
               "a river's axis is a curve through its points, bowing off the straight line between them");
    }
    // --- A lake's outline straight or curved (2026-12-04) ---
    {
        const char* text = "poligon-water 1\nwater\noutline curved\npoint 300 100\npoint 400 100\npoint 400 200\npoint 300 200\nwater\npoint 100 100\npoint 200 100\npoint 200 200\npoint 100 200\n";
        std::vector<poligon::WaterShape> shapes;
        Expect(poligon::ParseWaterShapes(text, shapes, error) && shapes.size() == 2 && shapes[0].outline == poligon::WaterOutline::Curved &&
                   shapes[1].outline == poligon::WaterOutline::Straight && poligon::WriteWaterShapes(shapes) == text,
               "a lake's outline, curved or straight (the default, not written), is read and written back");
        std::vector<poligon::WaterShape> wrong;
        Expect(!poligon::ParseWaterShapes("poligon-water 1\nriver\noutline curved\npoint 0 0 4\npoint 10 0 4\n", wrong, error) &&
                   !poligon::ParseWaterShapes("poligon-water 1\nwater\noutline round\npoint 0 0\npoint 10 0\npoint 0 10\n", wrong, error),
               "an outline for a river, or one that is neither, is refused");
        if (shapes.size() == 2) {
            const std::vector<glm::vec2> curve = poligon::GetLakeOutline(shapes[0]);
            bool through = true;
            for (const glm::vec2& corner : shapes[0].points) {
                through = through && std::any_of(curve.begin(), curve.end(), [corner](const glm::vec2& at) { return glm::length(at - corner) < 1e-3f; });
            }
            std::printf("  curved square: %.0f m2 (straight %.0f), %zu points on its curve\n", static_cast<double>(poligon::GetWaterShapeArea(shapes[0])),
                        static_cast<double>(poligon::GetWaterShapeArea(shapes[1])), curve.size());
            Expect(through && poligon::GetWaterShapeArea(shapes[0]) > 1.1f * poligon::GetWaterShapeArea(shapes[1]) && poligon::GetLakeOutline(shapes[1]) == shapes[1].points,
                   "a curved outline goes through its points and bows out between them; a straight one is its points");
        }
        std::ofstream(folder / "outlines.txt", std::ios::binary) << text;
        poligon::Level outline_level;
        Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.size 512\nland.height 10\nland.water outlines.txt\nworld tests/outlines\nworld.patch_size 256\n"
                                   "world.background_spacing 32\nplayer_start 10 10 0\n",
                                   outline_level, error, poligon::GetLevelLandWords()),
               "a level with a curved and a straight lake is read");
        outline_level.folder = folder.string();
        poligon::TerrainMaps outlines;
        Expect(poligon::LoadLevelLandHeights(outline_level, outlines, error) && outlines.lakes.size() == 2, "its land is read");
        Expect(outlines.GetWaterDepth(350.0f, 95.0f) > 0.0f && outlines.GetWaterDepth(150.0f, 95.0f) == 0.0f && outlines.GetWaterDepth(150.0f, 105.0f) > 0.0f,
               "the land lays the curve: water 5 m past the middle of the curved square's side, none past the straight one's");
    }
    // Flat land at 10 m: a lake with a gentle bank, a river with banks 1 in 2 curving into it.
    std::ofstream(folder / "banks.txt", std::ios::binary) << "poligon-water 1\n"
                                                             "water\nbank 0.3\nbank_slope 8\nbed natural\ndepth 3\npoint 300 100\npoint 400 100\npoint 400 200\npoint 300 200\n"
                                                             "river\nbank 0.5\nbank_slope 2\nbed natural\ndepth 1.5\npoint 60 150 8\npoint 180 110 8\npoint 330 150 8\n";
    poligon::Level banks_level;
    Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.size 512\nland.height 10\nland.water banks.txt\nworld tests/banks\nworld.patch_size 256\n"
                               "world.background_spacing 32\nplayer_start 10 10 0\n",
                               banks_level, error, poligon::GetLevelLandWords()),
           "a level with banks is read");
    banks_level.folder = folder.string();
    poligon::TerrainMaps banks;
    Expect(poligon::LoadLevelLandHeights(banks_level, banks, error) && banks.lakes.size() == 1 && banks.rivers.size() == 1, "its land is read");
    if (banks.lakes.size() == 1 && banks.rivers.size() == 1) {
        const poligon::HeightMap& ground = banks.height;
        std::printf("  lake %.3f, beside it %.3f %.3f %.3f; river raised %.3f, %.3f to %.3f\n", static_cast<double>(banks.lakes[0].level),
                    static_cast<double>(ground.GetHeight(401.0f, 120.0f)), static_cast<double>(ground.GetHeight(402.0f, 120.0f)), static_cast<double>(ground.GetHeight(406.0f, 120.0f)),
                    static_cast<double>(banks.rivers[0].raised), static_cast<double>(banks.rivers[0].stations.front().level), static_cast<double>(banks.rivers[0].stations.back().level));
        Expect(std::fabs(banks.lakes[0].level - 9.7f) < 1e-4f, "the lake's water stands its bank, 0.3 m, under the land");
        Expect(std::fabs(ground.GetHeight(400.0f, 120.0f) - 9.7f) < 0.01f && std::fabs(ground.GetHeight(401.0f, 120.0f) - (9.7f + 1.0f / 8.0f)) < 0.01f && std::fabs(ground.GetHeight(400.5f, 120.0f) - (9.7f + 0.5f / 8.0f)) < 0.01f && ground.GetHeight(399.5f, 120.0f) < 9.7f - 0.05f && ground.GetHeight(406.0f, 120.0f) == 10.0f,
               "the land comes down to it gently, 1 in 8 from its outline (x 400) on both sides, so its water ends on the outline, and is as it was beyond");
        float lowest = 1.0e9f;
        for (float z = 101.0f; z < 200.0f; z += 1.0f) {
            for (float x = 301.0f; x < 400.0f; x += 1.0f) {
                lowest = std::min(lowest, ground.GetHeight(x, z));
            }
        }
        std::printf("  lake's lowest %.3f, its middle %.3f\n", static_cast<double>(lowest), static_cast<double>(ground.GetHeight(350.0f, 150.0f)));
        float rises = 0.0f;  // going from the edge to the middle the bed never rises: no step where the bank ends
        for (float x = 401.0f; x > 350.0f; x -= 0.5f) {
            rises = std::max(rises, ground.GetHeight(x - 0.5f, 150.0f) - ground.GetHeight(x, 150.0f));
        }
        std::printf("  lake's bed rises at most %.4f toward the middle\n", static_cast<double>(rises));
        Expect(lowest >= 9.7f - 3.0f - 0.01f && ground.GetHeight(350.0f, 150.0f) < 9.7f - 2.9f && rises < 0.005f,
               "under the water the bank's slope fades into the bed: no pit or step, the middle is the deepest");
        Expect(banks.rivers[0].raised > 0.15f && banks.rivers[0].raised < 0.25f, "the lake stands higher than the river's banks would have it: the river is lifted about 0.2 m, and says so");
        // Its axis bows through its middle point, and its bed goes on into the lake: no sill of the lake's shallows at its mouth.
        float nearest = 1.0e9f;
        for (const poligon::RiverStation& station : banks.rivers[0].stations) {
            nearest = std::min(nearest, glm::length(station.position - glm::vec2(180.0f, 110.0f)));
        }
        Expect(nearest < 0.5f, "the river runs through its middle point");
        float rise = 0.0f;
        float before = ground.GetHeight(285.0f, 145.0f);
        for (float x = 286.0f; x <= 315.0f; x += 1.0f) {
            const glm::vec2 on_axis = [&]() {
                glm::vec2 best(x, 150.0f);
                float best_away = 1.0e9f;
                for (const poligon::RiverStation& station : banks.rivers[0].stations) {
                    if (std::fabs(station.position.x - x) < best_away) {
                        best_away = std::fabs(station.position.x - x);
                        best = station.position;
                    }
                }
                return best;
            }();
            const float here = ground.GetHeight(on_axis.x, on_axis.y);
            rise = std::max(rise, here - before);
            before = here;
        }
        std::printf("  along the axis into the lake the ground rises at most %.3f m\n", static_cast<double>(rise));
        Expect(rise < 0.1f, "the river's bed goes on into the lake without a sill");
    }

}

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
    {
        // Old water files are still read; the land they give is pinned by its hash, so that a change of it is seen and
        // made on purpose (last on 2026-12-04: banks cut back up slopes, dams, no walls; before it, to the bit since
        // commit d52c3c9).
        std::ofstream(folder / "old_lake.txt", std::ios::binary)
            << "poligon-water 1\nwater\npoint 300 340\npoint 360 310\npoint 440 325\npoint 470 380\npoint 450 440\npoint 390 470\npoint 320 450\npoint 285 400\n";
        poligon::Level old_flat;
        Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.size 512 512\nland.height 10\nland.water old_lake.txt\nland.water_depth 3\nland.water_shore 8\n"
                                   "world tests/old_flat\nworld.patch_size 128\nworld.background_spacing 32\nplayer_start 10 10 0\n",
                                   old_flat, error, poligon::GetLevelLandWords()),
               "a flat level with an old lake is read");
        old_flat.folder = folder.string();
        poligon::TerrainMaps old_maps;
        Expect(poligon::LoadLevelLandHeights(old_flat, old_maps, error), "its land is read");
        std::printf("  old water: %016llx %016llx\n", static_cast<unsigned long long>(poligon::HashTerrainMaps(maps)), static_cast<unsigned long long>(poligon::HashTerrainMaps(old_maps)));
        Expect(poligon::HashTerrainMaps(maps) == 0xed99e0d19dd84b04ull && poligon::HashTerrainMaps(old_maps) == 0x825bc3fb00dd9237ull,
               "old water files give the land they gave (a mask, a shape with its level, a shape on flat land)");
    }

    // --- Lakes of their own: the file, depth and shore per lake, the natural bed ---
    {
        const char* text = "poligon-water 1\nwater 12.5\ndepth 6\nshore 20\nbed natural\npoint 1 2\npoint 3.25 4\npoint 5 -6\nwater\npoint 0 0\npoint 1 0\npoint 0 1\n";
        std::vector<poligon::WaterShape> shapes;
        Expect(poligon::ParseWaterShapes(text, shapes, error) && shapes.size() == 2 && shapes[0].has_level && shapes[0].has_depth && shapes[0].depth == 6.0f &&
                   shapes[0].has_shore && shapes[0].shore == 20.0f && shapes[0].bed == poligon::WaterBed::Natural && !shapes[1].has_depth &&
                   shapes[1].bed == poligon::WaterBed::Default,
               "a lake's depth, shore and bed are read; one without them takes the land's");
        Expect(poligon::WriteWaterShapes(shapes) == text, "and written back as they were");
        for (const char* wrong : {"poligon-water 1\ndepth 3\n", "poligon-water 1\nwater\nbed flat\n", "poligon-water 1\nwater\ndepth 0\n", "poligon-water 1\nwater\nshore -1\n"}) {
            Expect(!poligon::ParseWaterShapes(wrong, shapes, error) && error.find("line ") == 0, (std::string("refused, naming the line: ") + error).c_str());
        }
    }
    // Flat land at 10 m: a dish of its own depth, a lake of the land's, a natural lake and a small natural pond.
    const auto circle = [](float x, float z, float radius) {
        std::string points;
        for (int i = 0; i < 48; ++i) {
            const float angle = 6.2831853f * static_cast<float>(i) / 48.0f;
            points += "point " + std::to_string(x + radius * std::cos(angle)) + " " + std::to_string(z + radius * std::sin(angle)) + "\n";
        }
        return points;
    };
    std::ofstream(folder / "own_lakes.txt", std::ios::binary) << "poligon-water 1\nwater\ndepth 3\nshore 4\npoint 80 80\npoint 140 80\npoint 140 140\npoint 80 140\n"
                                                                 "water\npoint 80 300\npoint 140 300\npoint 140 360\npoint 80 360\n"
                                                                 "water\ndepth 6\nshore 10\nbed natural\n"
                                                              << circle(300.0f, 300.0f, 60.0f) << "water\ndepth 6\nbed natural\n" << circle(440.0f, 80.0f, 10.0f);
    poligon::Level lakes_level;
    Expect(poligon::ParseLevel("poligon-level 1\nland heights\nland.size 512 512\nland.height 10\nland.water own_lakes.txt\nland.water_depth 2\nland.water_shore 6\n"
                               "world tests/own_lakes\nworld.patch_size 128\nworld.background_spacing 32\nplayer_start 10 10 0\nstrokes own_lakes.strokes\n",
                               lakes_level, error, poligon::GetLevelLandWords()),
           "a level with lakes of their own is read");
    lakes_level.folder = folder.string();
    poligon::TerrainMaps lakes_maps;
    Expect(poligon::LoadLevelLandHeights(lakes_level, lakes_maps, error) && lakes_maps.lakes.size() == 4, "four lakes (no strokes file yet)");
    const auto depth_at = [&lakes_maps](float x, float z) { return lakes_maps.GetWaterDepth(x, z); };
    std::printf("  dish %.3f, land's %.3f, natural middle %.3f, 3 m in %.3f, 10 m in %.3f, pond %.3f\n", static_cast<double>(depth_at(110.0f, 110.0f)),
                static_cast<double>(depth_at(110.0f, 330.0f)), static_cast<double>(depth_at(300.0f, 300.0f)), static_cast<double>(depth_at(357.0f, 300.0f)),
                static_cast<double>(depth_at(350.0f, 300.0f)), static_cast<double>(depth_at(440.0f, 80.0f)));
    Expect(std::fabs(depth_at(110.0f, 110.0f) - 3.0f) < 0.01f && std::fabs(depth_at(110.0f, 330.0f) - 2.0f) < 0.01f,
           "a dish of its own depth (3 m), and one of the land's (2 m)");
    Expect(std::fabs(depth_at(300.0f, 300.0f) - 6.0f) < 0.2f, "the natural lake is 6 m deep in its middle");
    Expect(depth_at(357.0f, 300.0f) > 0.0f && depth_at(357.0f, 300.0f) < 0.6f && depth_at(350.0f, 300.0f) < 1.5f, "and shallow by the shore: its shelf");
    bool smooth = true;
    bool deepening = true;
    for (int r = 1; r < 59; ++r) {
        const float inner = depth_at(300.0f + static_cast<float>(r - 1), 300.0f);
        const float outer = depth_at(300.0f + static_cast<float>(r), 300.0f);
        // The last 4 m: its bank's slope (1 in 2) goes on under the water, so its edge lies on its outline.
        smooth = smooth && std::fabs(inner - outer) < (r < 56 ? 0.3f : 0.55f);
        deepening = deepening && outer <= inner + 0.02f;
    }
    Expect(smooth && deepening, "from the middle to the shore it gets shallower, never by more than 0.3 m a meter (by its bank's slope at the edge)");
    Expect(depth_at(440.0f, 80.0f) < 2.2f && depth_at(440.0f, 80.0f) > 1.0f, "a pond 20 m across is shallower than its 6 m: at most a fifth of the way to its middle");
    // Reeds by the depth there is now: only on the natural lake's shelf.
    poligon::PlantRule reeds;
    reeds.density = 1.0f;
    reeds.spacing = 1.0f;
    reeds.conditions.water_depth = {0.05f, 0.5f, 0.02f};
    const std::vector<poligon::PlantPlacement> placed = poligon::PlacePlantsInRectangle(lakes_maps, reeds, glm::vec2(300.0f), 1000.0f, glm::vec2(230.0f), glm::vec2(370.0f), 1);
    bool by_depth = !placed.empty();
    int in_middle = 0;
    for (const poligon::PlantPlacement& plant : placed) {
        const float there = lakes_maps.GetWaterDepth(plant.position.x, plant.position.y);
        by_depth = by_depth && there >= 0.03f && there <= 0.52f;
        in_middle += glm::length(plant.position - glm::vec2(300.0f)) < 40.0f ? 1 : 0;
    }
    std::printf("  reeds on the natural lake: %d, %d of them in its middle\n", static_cast<int>(placed.size()), in_middle);
    Expect(by_depth && in_middle == 0, "reeds grow where the new bed is 5 to 50 cm under the water, none in the middle");

    // --- The water lies on the land as its brushes left it ---
    const auto lake_at = [](const poligon::TerrainMaps& maps, float x, float z) {
        const int ix = static_cast<int>(std::lround(x / maps.map_spacing)) - maps.map_first_x;
        const int iz = static_cast<int>(std::lround(z / maps.map_spacing)) - maps.map_first_z;
        return maps.water_level[static_cast<size_t>(iz) * static_cast<size_t>(maps.map_width) + static_cast<size_t>(ix)] != poligon::TerrainMaps::kNoWater;
    };
    const float level_before = lakes_maps.lakes[2].level;
    const std::uint64_t hash_before = poligon::HashLevelWorld(lakes_level, {});
    // Held, not on disk: as an editor's strokes before they are saved.
    lakes_level.held_files["own_lakes.strokes"] = "poligon-strokes 1\n"
                                                  "stroke raise\nradius 8\nstrength 10\npoints 300 300\nend\n"         // an island in the middle
                                                  "stroke raise\nradius 12\nstrength -3\npoints 366 300\nend\n"        // a bay dug through the shore
                                                  "stroke raise\nradius 6\nstrength -3\npoints 450 450\nend\n"         // a hole far away
                                                  "stroke smooth\nradius 10\nstrength 1\npoints 320 300 330 300\nend\n";  // the bed smoothed
    const std::uint64_t hash_stroked = poligon::HashLevelWorld(lakes_level, {});
    poligon::TerrainMaps stroked;
    Expect(poligon::LoadLevelLandHeights(lakes_level, stroked, error), "the land with strokes is read");
    Expect(stroked.lakes.size() == 4 && stroked.lakes[2].level == level_before, "the lake's level stays as it was");
    Expect(lake_at(lakes_maps, 300.0f, 300.0f) && !lake_at(stroked, 300.0f, 300.0f), "raised above its level, the middle is an island");
    Expect(!lake_at(lakes_maps, 374.0f, 300.0f) && lake_at(stroked, 374.0f, 300.0f), "a bay dug through its shore fills with its water");
    Expect(!lake_at(stroked, 450.0f, 450.0f), "a hole dug far from it stays dry");
    Expect(lake_at(stroked, 330.0f, 300.0f) && stroked.height.heights == lakes_maps.height.heights, "the smoothed bed stays under water; the land's heights stay without the strokes");
    lakes_level.held_files["own_lakes.strokes"] += "stroke ground ground/sand\nradius 5\nstrength 1\npoints 100 100\nend\n"
                                                   "stroke raise\nradius 10\nstrength 3\npoints 30 480\nend\n";  // far from every lake
    Expect(hash_stroked != hash_before && poligon::HashLevelWorld(lakes_level, {}) == hash_stroked,
           "strokes that change heights near the water make the cooked land out of date; a ground stroke, and one far from the water, do not");
    {
        poligon::LandStrokes all;
        std::vector<poligon::WaterShape> shapes;
        std::string shapes_text;
        poligon::ParseLandStrokes(lakes_level.held_files["own_lakes.strokes"], all, error);
        poligon::ReadFileText(folder / "own_lakes.txt", shapes_text);
        poligon::ParseWaterShapes(shapes_text, shapes, error);
        // The island, the bay, the smoothing; not the far hole (450 450), not the far hill, not the ground.
        Expect(all.size() == 6 && poligon::FindWaterStrokes(shapes, false, all).size() == 3 && poligon::FindWaterStrokes(shapes, true, all).size() == 5,
               "the strokes that can reach the water: near its shapes; with a water mask every one that changes heights");
    }
    lakes_level.held_files["own_lakes.txt"] = "poligon-water 1\nwater\npoint 80 80\npoint 140 80\npoint 140 140\n";
    poligon::TerrainMaps held_lakes;
    Expect(poligon::HashLevelWorld(lakes_level, {}) != hash_stroked && poligon::LoadLevelLandHeights(lakes_level, held_lakes, error) && held_lakes.lakes.size() == 1,
           "the lakes held in place of their file are what the land is made with");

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

    CheckRivers(folder);
    CheckSlopes(folder);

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
