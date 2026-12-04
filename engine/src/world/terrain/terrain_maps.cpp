// The data every source of land gives and every rule reads (poligon/world/terrain_generator.h):
// TerrainMaps and its named maps, windows of them, conditions on them, and the generator's settings by
// name. Game side: the simulation itself is in the tool side's world/build/generator.
#include "poligon/world/terrain_generator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace poligon {

namespace {

// Raised whenever the generator's output changes (it names the cache files and the cooked worlds).
constexpr std::uint32_t kGeneratorVersion = 3;

// FNV-1a over the bytes of `count` values, continuing from `hash`.
template <typename T>
void HashBytes(std::uint64_t& hash, const T* data, size_t count) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(data);
    for (size_t i = 0; i < count * sizeof(T); ++i) {
        hash ^= bytes[i];
        hash *= 0x100000001B3ull;
    }
}

} // namespace

float TerrainMaps::Sample(const std::vector<float>& map, float x, float z) const {
    if (map.empty() || map_width < 2 || map_depth < 2) {
        return 0.0f;
    }
    // Grid coordinates of the whole maps, so that a window gives the same numbers.
    const float gx = glm::clamp(x / map_spacing, static_cast<float>(map_first_x), static_cast<float>(map_first_x + map_width - 1));
    const float gz = glm::clamp(z / map_spacing, static_cast<float>(map_first_z), static_cast<float>(map_first_z + map_depth - 1));
    const int ix = glm::min(static_cast<int>(gx), map_first_x + map_width - 2);
    const int iz = glm::min(static_cast<int>(gz), map_first_z + map_depth - 2);
    const float fx = gx - static_cast<float>(ix);
    const float fz = gz - static_cast<float>(iz);
    const float* row =
        &map[static_cast<size_t>(iz - map_first_z) * static_cast<size_t>(map_width) + static_cast<size_t>(ix - map_first_x)];
    const float* next_row = row + map_width;
    return glm::mix(glm::mix(row[0], row[1], fx), glm::mix(next_row[0], next_row[1], fx), fz);
}

bool TerrainMaps::HasMap(const std::vector<float>& map) const {
    return !map.empty() && map_width >= 2 && map_depth >= 2;
}

namespace {

// The generator's maps by their names, in the order they are listed and written.
template <typename Maps, typename Map>
std::vector<std::pair<const char*, Map*>> OwnMaps(Maps& maps) {
    return {{"water_level", &maps.water_level}, {"flow", &maps.flow},   {"moisture", &maps.moisture},
            {"sediment", &maps.sediment},       {"rock", &maps.rock},   {"water_distance", &maps.water_distance}};
}

} // namespace

const std::vector<float>* TerrainMaps::FindMap(const std::string& name) const {
    for (const auto& [own, map] : OwnMaps<const TerrainMaps, const std::vector<float>>(*this)) {
        if (name == own) {
            return map->empty() ? nullptr : map;
        }
    }
    for (const TerrainNamedMap& map : named_maps) {
        if (map.name == name) {
            return map.values.empty() ? nullptr : &map.values;
        }
    }
    return nullptr;
}

std::vector<float>* TerrainMaps::FindMap(const std::string& name) {
    return const_cast<std::vector<float>*>(static_cast<const TerrainMaps&>(*this).FindMap(name));
}

std::vector<std::string> TerrainMaps::ListMaps() const {
    std::vector<std::string> names;
    for (const auto& [own, map] : OwnMaps<const TerrainMaps, const std::vector<float>>(*this)) {
        if (!map->empty()) {
            names.push_back(own);
        }
    }
    for (const TerrainNamedMap& map : named_maps) {
        if (!map.values.empty()) {
            names.push_back(map.name);
        }
    }
    return names;
}

float TerrainMaps::GetWaterDepth(float x, float z) const {
    if (water_level.empty()) {
        return 0.0f;
    }
    const int ix = glm::clamp(static_cast<int>(std::lround(x / map_spacing)), map_first_x, map_first_x + map_width - 1) - map_first_x;
    const int iz = glm::clamp(static_cast<int>(std::lround(z / map_spacing)), map_first_z, map_first_z + map_depth - 1) - map_first_z;
    const float level = water_level[static_cast<size_t>(iz) * static_cast<size_t>(map_width) + static_cast<size_t>(ix)];
    if (level == kNoWater) {
        return 0.0f;
    }
    return glm::max(level - height.GetHeight(x, z), 0.0f);
}

TerrainMaps CutTerrainMaps(const TerrainMaps& maps, glm::vec2 low, glm::vec2 high, float margin) {
    TerrainMaps part;
    const HeightMap& height = maps.height;
    // Height points, then map points, covering the widened rectangle, inside the maps.
    const auto first_point = [margin](float place, float spacing, int first, int count) {
        return glm::clamp(static_cast<int>(std::floor((place - margin) / spacing)), first, first + count - 2);
    };
    const auto last_point = [margin](float place, float spacing, int first, int count) {
        return glm::clamp(static_cast<int>(std::ceil((place + margin) / spacing)), first + 1, first + count - 1);
    };
    const int hx0 = first_point(low.x, height.spacing, height.first_x, height.width);
    const int hz0 = first_point(low.y, height.spacing, height.first_z, height.depth);
    const int hx1 = last_point(high.x, height.spacing, height.first_x, height.width);
    const int hz1 = last_point(high.y, height.spacing, height.first_z, height.depth);
    part.height = CutHeightMap(height, hx0 - height.first_x, hz0 - height.first_z, hx1 - hx0 + 1, hz1 - hz0 + 1);
    part.map_spacing = maps.map_spacing;
    if (maps.map_width >= 2 && maps.map_depth >= 2) {
        const int mx0 = first_point(low.x, maps.map_spacing, maps.map_first_x, maps.map_width);
        const int mz0 = first_point(low.y, maps.map_spacing, maps.map_first_z, maps.map_depth);
        const int mx1 = last_point(high.x, maps.map_spacing, maps.map_first_x, maps.map_width);
        const int mz1 = last_point(high.y, maps.map_spacing, maps.map_first_z, maps.map_depth);
        part.map_first_x = mx0;
        part.map_first_z = mz0;
        part.map_width = mx1 - mx0 + 1;
        part.map_depth = mz1 - mz0 + 1;
        const auto cut = [&](const std::vector<float>& map, std::vector<float>& into) {
            if (map.empty()) {
                return;
            }
            into.resize(static_cast<size_t>(part.map_width) * static_cast<size_t>(part.map_depth));
            for (int row = 0; row < part.map_depth; ++row) {
                const size_t from = static_cast<size_t>(mz0 - maps.map_first_z + row) * static_cast<size_t>(maps.map_width) +
                                    static_cast<size_t>(mx0 - maps.map_first_x);
                std::copy(map.begin() + static_cast<std::ptrdiff_t>(from),
                          map.begin() + static_cast<std::ptrdiff_t>(from + static_cast<size_t>(part.map_width)),
                          into.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(row) * static_cast<size_t>(part.map_width)));
            }
        };
        cut(maps.water_level, part.water_level);
        cut(maps.flow, part.flow);
        cut(maps.moisture, part.moisture);
        cut(maps.sediment, part.sediment);
        cut(maps.rock, part.rock);
        cut(maps.water_distance, part.water_distance);
        for (const TerrainNamedMap& map : maps.named_maps) {
            part.named_maps.push_back({map.name, {}});
            cut(map.values, part.named_maps.back().values);
        }
    }
    part.lakes = maps.lakes;
    part.rivers = maps.rivers;
    return part;
}

float GetRiverLength(const River& river) {
    float length = 0.0f;
    for (size_t i = 1; i < river.stations.size(); ++i) {
        length += glm::length(river.stations[i].position - river.stations[i - 1].position);
    }
    return length;
}

float GetTightestBend(const River& river) {
    float tightest = std::numeric_limits<float>::infinity();
    for (size_t i = 1; i + 1 < river.stations.size(); ++i) {
        const glm::vec2 before = river.stations[i].position - river.stations[i - 1].position;
        const glm::vec2 after = river.stations[i + 1].position - river.stations[i].position;
        if (glm::length(before) < 1e-6f || glm::length(after) < 1e-6f) {
            continue;
        }
        const float turn = std::acos(std::clamp(glm::dot(glm::normalize(before), glm::normalize(after)), -1.0f, 1.0f));
        if (turn > 1e-4f) {
            const float radius = 0.5f * (glm::length(before) + glm::length(after)) / turn;
            tightest = std::min(tightest, radius / std::max(0.5f * river.stations[i].width, 1e-3f));
        }
    }
    return tightest;
}

std::uint64_t HashTerrainMaps(const TerrainMaps& maps) {
    std::uint64_t hash = 0xCBF29CE484222325ull;
    const int sizes[4] = {maps.height.width, maps.height.depth, maps.map_width, maps.map_depth};
    HashBytes(hash, sizes, 4);
    HashBytes(hash, &maps.height.spacing, 1);
    HashBytes(hash, &maps.map_spacing, 1);
    HashBytes(hash, maps.height.heights.data(), maps.height.heights.size());
    for (const std::vector<float>* map :
         {&maps.water_level, &maps.flow, &maps.moisture, &maps.sediment, &maps.rock, &maps.water_distance}) {
        HashBytes(hash, map->data(), map->size());
    }
    for (const Lake& lake : maps.lakes) {
        const float values[5] = {lake.center.x, lake.center.y, lake.level, lake.area, lake.max_depth};
        HashBytes(hash, values, 5);
    }
    // Rivers and named maps only when there are some: the generator's hash stays what it was.
    for (const River& river : maps.rivers) {
        for (const RiverStation& station : river.stations) {
            const float values[4] = {station.position.x, station.position.y, station.width, station.level};
            HashBytes(hash, values, 4);
        }
        const float cuts[6] = {river.start_left, river.start_right, river.end_left, river.end_right, river.area, river.raised};
        HashBytes(hash, cuts, 6);
    }
    for (const TerrainNamedMap& map : maps.named_maps) {
        HashBytes(hash, map.name.data(), map.name.size());
        HashBytes(hash, map.values.data(), map.values.size());
    }
    return hash;
}

std::uint64_t HashTerrainGeneratorSettings(const TerrainGeneratorSettings& s) {
    std::uint64_t hash = 0xCBF29CE484222325ull;
    HashBytes(hash, &kGeneratorVersion, 1);
    HashBytes(hash, &s.seed, 1);
    const float floats[] = {s.size, s.spacing, s.coarse_spacing, s.map_spacing, s.relief, s.initial_relief,
                            s.initial_hill_size, s.years_per_step, s.uplift,
                            s.erodibility, s.area_exponent, s.hillslope_diffusion, s.basin_radius, s.basin_start,
                            s.basin_sinking, s.detail_height,
                            s.talus_degrees, s.droplets_per_square_meter, s.droplet_strength, s.min_lake_area,
                            s.min_lake_depth};
    HashBytes(hash, floats, sizeof(floats) / sizeof(floats[0]));
    const int ints[] = {s.erosion_steps, s.basin_count, s.outlet_edges, s.thermal_iterations, s.droplet_steps};
    HashBytes(hash, ints, sizeof(ints) / sizeof(ints[0]));
    return hash;
}

namespace {

struct SettingField {
    const char* name;
    float* real = nullptr;
    int* whole = nullptr;
};

std::vector<SettingField> SettingFields(TerrainGeneratorSettings& s) {
    return {{"size", &s.size},
            {"spacing", &s.spacing},
            {"coarse_spacing", &s.coarse_spacing},
            {"map_spacing", &s.map_spacing},
            {"relief", &s.relief},
            {"initial_relief", &s.initial_relief},
            {"initial_hill_size", &s.initial_hill_size},
            {"erosion_steps", nullptr, &s.erosion_steps},
            {"years_per_step", &s.years_per_step},
            {"uplift", &s.uplift},
            {"erodibility", &s.erodibility},
            {"area_exponent", &s.area_exponent},
            {"hillslope_diffusion", &s.hillslope_diffusion},
            {"basin_count", nullptr, &s.basin_count},
            {"basin_radius", &s.basin_radius},
            {"basin_start", &s.basin_start},
            {"basin_sinking", &s.basin_sinking},
            {"outlet_edges", nullptr, &s.outlet_edges},
            {"detail_height", &s.detail_height},
            {"talus_degrees", &s.talus_degrees},
            {"thermal_iterations", nullptr, &s.thermal_iterations},
            {"droplets_per_square_meter", &s.droplets_per_square_meter},
            {"droplet_strength", &s.droplet_strength},
            {"droplet_steps", nullptr, &s.droplet_steps},
            {"min_lake_area", &s.min_lake_area},
            {"min_lake_depth", &s.min_lake_depth}};
}

} // namespace

namespace {

float RangeWeight(const TerrainRange& range, float value) {
    if (value < range.low) {
        const float t = std::clamp(1.0f - (range.low - value) / std::max(range.fade, 1e-6f), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    if (value > range.high) {
        const float t = std::clamp(1.0f - (value - range.high) / std::max(range.fade, 1e-6f), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    return 1.0f;
}

bool IsSet(const TerrainRange& range) {
    return range.low > -1.0e29f || range.high < 1.0e29f;
}

} // namespace

TerrainRange* FindMapCondition(MapConditions& c, const std::string& word) {
    return word == "slope"            ? &c.slope_degrees
           : word == "height"         ? &c.height
           : word == "moisture"       ? &c.moisture
           : word == "sediment"       ? &c.sediment
           : word == "rock"           ? &c.rock
           : word == "flow"           ? &c.flow
           : word == "water_distance" ? &c.water_distance
           : word == "water_depth"    ? &c.water_depth
                                      : nullptr;
}

const std::vector<std::string>& GetMapConditionWords() {
    static const std::vector<std::string> words = {"slope", "height",         "moisture",   "sediment", "rock",
                                                   "flow",  "water_distance", "water_depth"};
    return words;
}

std::vector<std::string> WriteMapConditions(const MapConditions& conditions) {
    std::vector<std::string> lines;
    MapConditions copy = conditions;
    for (const std::string& word : GetMapConditionWords()) {
        const TerrainRange& range = *FindMapCondition(copy, word);
        if (IsSet(range)) {
            char text[160];
            std::snprintf(text, sizeof(text), "%s %.9g %.9g %.9g", word.c_str(), static_cast<double>(range.low),
                          static_cast<double>(range.high), static_cast<double>(range.fade));
            lines.push_back(text);
        }
    }
    for (const NamedMapCondition& condition : conditions.named) {
        char text[160];
        std::snprintf(text, sizeof(text), " %.9g %.9g %.9g", static_cast<double>(condition.range.low), static_cast<double>(condition.range.high),
                      static_cast<double>(condition.range.fade));
        lines.push_back("map " + condition.map + text);
    }
    return lines;
}

bool ReadNamedMapCondition(MapConditions& conditions, const std::vector<std::string>& values, std::string& error) {
    TerrainRange range;
    if (values.size() != 4 || !ReadTerrainRange({values[1], values[2], values[3]}, range)) {
        error = "\"map\" takes a map's name, then low, high and fade (low not above high)";
        return false;
    }
    for (const char c : values[0]) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
            error = "a map's name takes letters, digits, _, - and ., not \"" + values[0] + "\"";
            return false;
        }
    }
    for (NamedMapCondition& condition : conditions.named) {
        if (condition.map == values[0]) {
            condition.range = range;
            return true;
        }
    }
    conditions.named.push_back({values[0], range});
    return true;
}

bool ReadTerrainRange(const std::vector<std::string>& values, TerrainRange& range) {
    if (values.size() != 3) {
        return false;
    }
    char* end = nullptr;
    float numbers[3];
    for (int i = 0; i < 3; ++i) {
        numbers[i] = std::strtof(values[static_cast<size_t>(i)].c_str(), &end);
        if (*end != '\0') {
            return false;
        }
    }
    range = {numbers[0], numbers[1], numbers[2]};
    return numbers[0] <= numbers[1] && numbers[2] >= 0.0f;
}

float MapConditions::Weight(const TerrainMaps& maps, glm::vec2 place) const {
    float weight = 1.0f;
    if (IsSet(slope_degrees)) {
        weight *= RangeWeight(slope_degrees, maps.height.GetSlopeDegrees(place.x, place.y));
    }
    if (weight > 0.0f && IsSet(height)) {
        weight *= RangeWeight(height, maps.height.GetHeight(place.x, place.y));
    }
    // A condition on a map the land does not have is not met (Sample would give 0, which
    // means "dry", "in the water" and so on).
    if (weight > 0.0f && IsSet(moisture)) {
        weight *= maps.HasMap(maps.moisture) ? RangeWeight(moisture, maps.Sample(maps.moisture, place.x, place.y)) : 0.0f;
    }
    if (weight > 0.0f && IsSet(sediment)) {
        weight *= maps.HasMap(maps.sediment) ? RangeWeight(sediment, maps.Sample(maps.sediment, place.x, place.y)) : 0.0f;
    }
    if (weight > 0.0f && IsSet(rock)) {
        weight *= maps.HasMap(maps.rock) ? RangeWeight(rock, maps.Sample(maps.rock, place.x, place.y)) : 0.0f;
    }
    if (weight > 0.0f && IsSet(flow)) {
        weight *= maps.HasMap(maps.flow) ? RangeWeight(flow, std::log10(std::max(maps.Sample(maps.flow, place.x, place.y), 1.0f))) : 0.0f;
    }
    // From the water: land without any is far from it and dry.
    if (weight > 0.0f && IsSet(water_distance)) {
        weight *= RangeWeight(water_distance, maps.HasMap(maps.water_distance) ? maps.Sample(maps.water_distance, place.x, place.y)
                                                                               : TerrainMaps::kFarFromWater);
    }
    if (weight > 0.0f && IsSet(water_depth)) {
        weight *= RangeWeight(water_depth, maps.HasMap(maps.water_level) ? maps.GetWaterDepth(place.x, place.y) : 0.0f);
    }
    for (const NamedMapCondition& condition : this->named) {
        if (weight <= 0.0f) {
            break;
        }
        const std::vector<float>* map = maps.FindMap(condition.map);
        weight *= map != nullptr && maps.HasMap(*map) ? RangeWeight(condition.range, maps.Sample(*map, place.x, place.y)) : 0.0f;
    }
    return weight;
}

bool SetTerrainGeneratorSetting(TerrainGeneratorSettings& settings, const std::string& name, const std::string& value) {
    if (value.empty()) {
        return false;
    }
    char* end = nullptr;
    if (name == "seed") {
        const unsigned long long seed = std::strtoull(value.c_str(), &end, 10);
        if (*end != '\0' || value[0] == '-') {
            return false;
        }
        settings.seed = seed;
        return true;
    }
    for (const SettingField& field : SettingFields(settings)) {
        if (name != field.name) {
            continue;
        }
        if (field.real != nullptr) {
            const float number = std::strtof(value.c_str(), &end);
            if (*end != '\0' || !std::isfinite(number)) {
                return false;
            }
            *field.real = number;
        } else {
            const long number = std::strtol(value.c_str(), &end, 10);
            if (*end != '\0') {
                return false;
            }
            *field.whole = static_cast<int>(number);
        }
        return true;
    }
    return false;
}

std::vector<std::pair<std::string, std::string>> GetTerrainGeneratorSettings(const TerrainGeneratorSettings& settings) {
    TerrainGeneratorSettings copy = settings;
    std::vector<std::pair<std::string, std::string>> result;
    result.emplace_back("seed", std::to_string(copy.seed));
    for (const SettingField& field : SettingFields(copy)) {
        char text[64];
        if (field.real != nullptr) {
            std::snprintf(text, sizeof(text), "%.9g", static_cast<double>(*field.real));
        } else {
            std::snprintf(text, sizeof(text), "%d", *field.whole);
        }
        result.emplace_back(field.name, text);
    }
    return result;
}

} // namespace poligon
