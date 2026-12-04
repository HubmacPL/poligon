// The general import of land (poligon/world/land_import.h). Tool side (poligon_world_build).
#include "poligon/world/land_import.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <sstream>

#include <stb_image.h>

#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;

// The most points along a side: the whole land is held in memory while it is cooked.
constexpr int kMaxPoints = 16385;

std::string Lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// A picture's first channel as numbers, and the largest value it can hold.
bool LoadPictureChannel(const std::string& path, int& width, int& depth, std::vector<float>& values, float& full, std::string& error) {
    int channels = 0;
    if (stbi_is_16_bit(path.c_str())) {
        stbi_us* pixels = stbi_load_16(path.c_str(), &width, &depth, &channels, 1);
        if (pixels == nullptr) {
            error = path + ": " + (stbi_failure_reason() != nullptr ? stbi_failure_reason() : "cannot read the picture");
            return false;
        }
        values.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(depth));
        stbi_image_free(pixels);
        full = 65535.0f;
        return true;
    }
    stbi_uc* pixels = stbi_load(path.c_str(), &width, &depth, &channels, 1);
    if (pixels == nullptr) {
        error = path + ": " + (stbi_failure_reason() != nullptr ? stbi_failure_reason() : "cannot read the picture");
        return false;
    }
    values.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(depth));
    stbi_image_free(pixels);
    full = 255.0f;
    return true;
}

// Two passes of a 3-4 chamfer: about the distance in points from each point to the nearest point
// where `is_source` holds (0 there). Points with no source anywhere get `far`.
std::vector<float> ChamferDistance(int width, int depth, const std::vector<std::uint8_t>& is_source, float far) {
    const float infinity = std::numeric_limits<float>::max();
    std::vector<float> distance(is_source.size());
    for (size_t i = 0; i < distance.size(); ++i) {
        distance[i] = is_source[i] != 0 ? 0.0f : infinity;
    }
    const auto at = [width](int x, int z) { return static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x); };
    const auto relax = [&](size_t i, int x, int z, float step) {
        if (x >= 0 && z >= 0 && x < width && z < depth && distance[at(x, z)] != infinity) {
            distance[i] = std::min(distance[i], distance[at(x, z)] + step);
        }
    };
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            const size_t i = at(x, z);
            relax(i, x - 1, z, 3.0f);
            relax(i, x - 1, z - 1, 4.0f);
            relax(i, x, z - 1, 3.0f);
            relax(i, x + 1, z - 1, 4.0f);
        }
    }
    for (int z = depth - 1; z >= 0; --z) {
        for (int x = width - 1; x >= 0; --x) {
            const size_t i = at(x, z);
            relax(i, x + 1, z, 3.0f);
            relax(i, x + 1, z + 1, 4.0f);
            relax(i, x, z + 1, 3.0f);
            relax(i, x - 1, z + 1, 4.0f);
        }
    }
    for (float& value : distance) {
        value = value == infinity ? far : value / 3.0f;
    }
    return distance;
}

// The chamfer distance (in points) from every point to the nearest point of any piece (piece >= 0), and which piece that
// is (-1 where there is none).
std::vector<float> ChamferDistanceFrom(int width, int depth, const std::vector<int>& piece, std::vector<int>& nearest) {
    const float infinity = std::numeric_limits<float>::max();
    std::vector<float> distance(piece.size());
    nearest = piece;
    for (size_t i = 0; i < distance.size(); ++i) {
        distance[i] = piece[i] >= 0 ? 0.0f : infinity;
    }
    const auto at = [width](int x, int z) { return static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x); };
    const auto relax = [&](size_t i, int x, int z, float step) {
        if (x >= 0 && z >= 0 && x < width && z < depth && distance[at(x, z)] != infinity && distance[at(x, z)] + step < distance[i]) {
            distance[i] = distance[at(x, z)] + step;
            nearest[i] = nearest[at(x, z)];
        }
    };
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            const size_t i = at(x, z);
            relax(i, x - 1, z, 3.0f);
            relax(i, x - 1, z - 1, 4.0f);
            relax(i, x, z - 1, 3.0f);
            relax(i, x + 1, z - 1, 4.0f);
        }
    }
    for (int z = depth - 1; z >= 0; --z) {
        for (int x = width - 1; x >= 0; --x) {
            const size_t i = at(x, z);
            relax(i, x + 1, z, 3.0f);
            relax(i, x + 1, z + 1, 4.0f);
            relax(i, x, z + 1, 3.0f);
            relax(i, x - 1, z + 1, 4.0f);
        }
    }
    for (float& value : distance) {
        value = value == infinity ? 1.0e9f : value / 3.0f;
    }
    return distance;
}

bool IsWhole(double value) {
    return std::fabs(value - std::round(value)) < 1e-4;
}

// 0 at 0, 1 at 1, flat at both ends.
float Smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// The lower of two heights with the crease between them rounded over `round` meters of height (a polynomial smooth
// minimum): where a bank's slope meets the hillside the edge is soft, not a line on the steps of the height grid.
float SoftMin(float a, float b, float round) {
    if (!(round > 0.0f)) {
        return std::min(a, b);
    }
    const float h = std::max(round - std::fabs(a - b), 0.0f) / round;
    return std::min(a, b) - h * h * round * 0.25f;
}

// A bank's height over the water at `away` meters from it: by its slope (`slope` meters across per meter up) up to 1 m
// over its top (`bank`), then cut back no gentler than loose earth stands, 1 in 1.5: a lake or river dug into a
// hillside steeper than its bank's slope does not shave the hillside away.
float BankRise(float away, float slope, float bank) {
    const float gentle = std::max(bank, 0.0f) + 1.0f;
    const float run = gentle * slope;
    return away <= run ? away / slope : gentle + (away - run) / std::min(slope, 1.5f);
}

// How far from its water a bank may reach at most.
constexpr float kBankReach = 200.0f;

// Three passes of a box `reach` points to each side over a grid of `width` x `depth` (outside it: 0): near a
// Gaussian, so the distance to the shore loses the ridge it has along the middle of a lake.
void Blur(std::vector<float>& values, int width, int depth, int reach) {
    std::vector<float> line;
    for (int pass = 0; pass < 3; ++pass) {
        for (int direction = 0; direction < 2; ++direction) {
            const int count = direction == 0 ? width : depth;
            const int lines = direction == 0 ? depth : width;
            line.resize(static_cast<size_t>(count));
            for (int l = 0; l < lines; ++l) {
                const auto at = [&](int i) -> float& {
                    return direction == 0 ? values[static_cast<size_t>(l) * static_cast<size_t>(width) + static_cast<size_t>(i)]
                                          : values[static_cast<size_t>(i) * static_cast<size_t>(width) + static_cast<size_t>(l)];
                };
                double sum = 0.0;
                for (int i = 0; i < std::min(reach, count); ++i) {
                    sum += static_cast<double>(at(i));
                }
                for (int i = 0; i < count; ++i) {
                    if (i + reach < count) {
                        sum += static_cast<double>(at(i + reach));
                    }
                    if (i - reach - 1 >= 0) {
                        sum -= static_cast<double>(line[static_cast<size_t>(i - reach - 1)]);
                    }
                    line[static_cast<size_t>(i)] = at(i);
                    at(i) = static_cast<float>(sum / static_cast<double>(2 * reach + 1));
                }
            }
        }
    }
}

// --- Rivers (AddWater) ---

// A station of a river while it is laid: its place, the unit vector to its left bank, its width, meters from the
// source, its level, and the level given there.
struct LaidStation {
    glm::vec2 position{0.0f};
    glm::vec2 left{0.0f};
    float width = 0.0f;
    float along = 0.0f;
    float level = 0.0f;
    bool given = false;
    float given_level = 0.0f;
    bool from_banks = false;  // its level is the ground around its water
    float cap = std::numeric_limits<float>::infinity();  // which its level never passes: the lowest ground beside it
};

struct LaidRiver {
    std::vector<LaidStation> stations;
    WaterSettings settings;
    // What its mouth and its source lie in: -1 nothing, else a lake (piece) or a river (lakes' count + river).
    int mouth_in = -1;
    int source_in = -1;
    float mouth_at = 0.0f;   // meters along the river it ends in
    float source_at = 0.0f;  // meters along the river it leaves
    float raised = 0.0f;     // how far the water it ends in lifted it
};

// Stations along a river's axis, a few meters apart (at most half its width, 1 to 20 m), its points among them.
std::vector<LaidStation> MakeStations(const RiverInput& river, float spacing) {
    std::vector<LaidStation> stations;
    float along = 0.0f;
    // Along the smooth curve through its points (RiverCurvePoint); the stations' distance measured along it.
    for (size_t i = 0; i + 1 < river.points.size(); ++i) {
        const float chord = glm::length(river.points[i + 1] - river.points[i]);
        const float step = std::clamp(0.5f * std::min(river.widths[i], river.widths[i + 1]), std::max(spacing, 1.0f), 20.0f);
        const int count = std::max(1, static_cast<int>(std::ceil(chord * 1.2f / step)));
        for (int k = 0; k < count; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(count);
            LaidStation station;
            station.position = RiverCurvePoint(river.points, i, t);
            station.width = glm::mix(river.widths[i], river.widths[i + 1], t);
            if (!stations.empty()) {
                along += glm::length(station.position - stations.back().position);
            }
            station.along = along;
            if (k == 0 && i < river.levels.size() && !std::isnan(river.levels[i])) {
                station.given = true;
                station.given_level = river.levels[i];
            }
            stations.push_back(station);
        }
    }
    LaidStation last;
    last.position = river.points.back();
    last.width = river.widths.back();
    along += stations.empty() ? 0.0f : glm::length(last.position - stations.back().position);
    last.along = along;
    if (!river.levels.empty() && !std::isnan(river.levels.back())) {
        last.given = true;
        last.given_level = river.levels.back();
    }
    stations.push_back(last);
    for (size_t i = 0; i < stations.size(); ++i) {
        const glm::vec2 from = stations[i > 0 ? i - 1 : i].position;
        const glm::vec2 to = stations[i + 1 < stations.size() ? i + 1 : i].position;
        const glm::vec2 along_axis = glm::length(to - from) > 1e-6f ? glm::normalize(to - from) : glm::vec2(1.0f, 0.0f);
        stations[i].left = glm::vec2(-along_axis.y, along_axis.x);
    }
    return stations;
}

// A river's level at meters from its source (between its stations).
float LevelAlong(const std::vector<LaidStation>& stations, float along) {
    if (along <= stations.front().along) {
        return stations.front().level;
    }
    for (size_t i = 1; i < stations.size(); ++i) {
        if (along <= stations[i].along) {
            const float span = stations[i].along - stations[i - 1].along;
            return glm::mix(stations[i - 1].level, stations[i].level, span > 0.0f ? (along - stations[i - 1].along) / span : 0.0f);
        }
    }
    return stations.back().level;
}

// The nearest place on a river's axis: meters from its source, the distance and the half width there.
void NearestOnRiver(const std::vector<LaidStation>& stations, glm::vec2 point, float& along, float& distance, float& half_width) {
    distance = std::numeric_limits<float>::infinity();
    along = 0.0f;
    half_width = 0.0f;
    for (size_t i = 0; i + 1 < stations.size(); ++i) {
        const glm::vec2 a = stations[i].position;
        const glm::vec2 d = stations[i + 1].position - a;
        const float t = std::clamp(glm::dot(point - a, d) / std::max(glm::dot(d, d), 1e-12f), 0.0f, 1.0f);
        const float away = glm::length(point - (a + d * t));
        if (away < distance) {
            distance = away;
            along = glm::mix(stations[i].along, stations[i + 1].along, t);
            half_width = 0.5f * glm::mix(stations[i].width, stations[i + 1].width, t);
        }
    }
}

// Levels never rising downstream, ending at `mouth` when the river ends in another water, smoothed. Gives how far the
// mouth lifted it most: water it ends in standing higher than the river would have it flow uphill. Water it ends in
// standing lower takes it down gently: the drop is spread over the stretch before it, about 1 in 100 (30 to 500 m, not
// past a level given upstream), not a step at its mouth. Its stations from `inside` on lie in the water it ends in and
// take that water's level.
float SettleLevels(std::vector<LaidStation>& stations, const float* source, const float* mouth, size_t inside) {
    float raised = 0.0f;
    float free_end = 0.0f;  // its level at its mouth before the water it ends in was taken
    const auto pin = [&]() {
        for (LaidStation& station : stations) {
            station.level = station.given ? station.given_level : std::min(station.level, station.cap);
        }
        if (source != nullptr) {
            stations.front().level = *source;
        }
        for (size_t i = 1; i < stations.size(); ++i) {
            stations[i].level = std::min(stations[i].level, stations[i - 1].level);
        }
        if (mouth != nullptr) {
            const size_t first_in = std::min(inside, stations.size() - 1);
            free_end = stations[first_in].level;
            raised = std::max(raised, *mouth - stations[first_in].level);
            for (size_t k = first_in; k < stations.size(); ++k) {
                stations[k].level = *mouth;
            }
            for (size_t i = stations.size() - 1; i-- > 0;) {
                raised = std::max(raised, stations[i + 1].level - stations[i].level);
                stations[i].level = std::max(stations[i].level, stations[i + 1].level);
            }
        }
    };
    pin();
    // A moving average over seven stations keeps the levels falling and takes the steps out of them.
    std::vector<float> smoothed(stations.size());
    for (size_t i = 0; i < stations.size(); ++i) {
        double sum = 0.0;
        int count = 0;
        for (size_t j = i >= 3 ? i - 3 : 0; j <= std::min(stations.size() - 1, i + 3); ++j) {
            sum += static_cast<double>(stations[j].level);
            ++count;
        }
        smoothed[i] = static_cast<float>(sum / count);
    }
    for (size_t i = 0; i < stations.size(); ++i) {
        stations[i].level = smoothed[i];
    }
    pin();
    if (mouth != nullptr && free_end > *mouth + 0.01f && stations.size() >= 2) {
        const size_t first_in = std::min(inside, stations.size() - 1);
        const float drop = free_end - *mouth;
        const float end = stations[first_in].along;
        float length = std::clamp(drop / 0.01f, 30.0f, 500.0f);
        for (size_t i = first_in; i-- > 0;) {
            if (stations[i].given) {
                length = std::min(length, end - stations[i].along);
                break;
            }
        }
        for (size_t i = 0; i < first_in; ++i) {
            const float from_end = end - stations[i].along;
            if (from_end < length && !stations[i].given) {
                stations[i].level -= drop * (1.0f - from_end / length);
            }
        }
    }
    return raised;
}

// Lays the rivers into the land after the lakes were dug: their levels (given, else from their banks in `source`, the
// heights before anything was dug; joined to the water they end in), their beds dug under their water and their banks
// cut down to 1 in 2. Gives per height point the river whose water it is (-1) and its level there; near a river (its
// water and banks) that river and its level at the nearest place of its axis; and the rivers.
void LayRivers(HeightMap& height, const HeightMap& source, const std::vector<int>& piece, const std::vector<float>& piece_levels,
               const std::vector<RiverInput>& inputs, std::vector<int>& river_of, std::vector<float>& river_level, std::vector<int>& near_river,
               std::vector<float>& near_level, std::vector<River>& rivers) {
    const int width = height.width;
    const int depth = height.depth;
    const float spacing = height.spacing;
    const auto at = [width](int x, int z) { return static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x); };
    const auto cell_of = [&](glm::vec2 point, int& x, int& z) {
        x = static_cast<int>(std::lround(point.x / spacing));
        z = static_cast<int>(std::lround(point.y / spacing));
        return x >= 0 && z >= 0 && x < width && z < depth;
    };
    const int lake_count = static_cast<int>(piece_levels.size());
    std::vector<LaidRiver> laid(inputs.size());
    for (size_t r = 0; r < inputs.size(); ++r) {
        laid[r].settings = inputs[r].settings;
        laid[r].stations = MakeStations(inputs[r], spacing);
        std::vector<LaidStation>& stations = laid[r].stations;
        // Given levels rule between the first and the last given one, along the axis; elsewhere the lower bank, just
        // past half the width (laser data shows a river as a flat strip: its banks, not its bed).
        int first = -1;
        int last = -1;
        for (size_t i = 0; i < stations.size(); ++i) {
            if (stations[i].given) {
                first = first < 0 ? static_cast<int>(i) : first;
                last = static_cast<int>(i);
            }
        }
        int before = -1;
        for (size_t i = 0; i < stations.size(); ++i) {
            LaidStation& station = stations[i];
            if (station.given) {
                station.level = station.given_level;
                before = static_cast<int>(i);
            } else if (first >= 0 && static_cast<int>(i) > first && static_cast<int>(i) < last) {
                size_t after = i + 1;
                while (!stations[after].given) {
                    ++after;
                }
                const LaidStation& a = stations[static_cast<size_t>(before)];
                const LaidStation& b = stations[after];
                station.level = glm::mix(a.given_level, b.given_level, (station.along - a.along) / std::max(b.along - a.along, 1e-6f));
            } else {
                station.from_banks = true;  // a first guess, for how far the banks reach; then the ring around its water
                const float reach = 0.5f * station.width + std::max(spacing, 1.0f);
                const glm::vec2 l = station.position + station.left * reach;
                const glm::vec2 r2 = station.position - station.left * reach;
                station.level = std::min(source.GetHeight(l.x, l.y), source.GetHeight(r2.x, r2.y)) - laid[r].settings.bank;
            }
        }
    }
    // The nearest river's edge for every point near one: inside it (below zero) its water, outside its bank. How far
    // from its water its bank reaches at each station: across the valley on both sides, as far as the ground stands
    // above the bank's slope from its level (then 10 m more without it, and 2 m to spare; at most 400 m).
    river_of.assign(height.heights.size(), -1);
    river_level.assign(height.heights.size(), 0.0f);
    std::vector<float> edge;
    std::vector<float> along_of;
    std::vector<int> nearest;
    std::vector<float> half_of;
    // The lowest bank over a point from all the rivers' stretches near it (not only the nearest: where two stretches at
    // different levels meet, as the arms of a bend, the bank has no step).
    std::vector<float> bank_line;
    const auto measure = [&]() {
    edge.assign(height.heights.size(), std::numeric_limits<float>::infinity());
    bank_line.assign(height.heights.size(), std::numeric_limits<float>::infinity());
    along_of.assign(height.heights.size(), 0.0f);
    nearest.assign(height.heights.size(), -1);
    half_of.assign(height.heights.size(), 0.0f);
    for (size_t r = 0; r < laid.size(); ++r) {
        const std::vector<LaidStation>& stations = laid[r].stations;
        const float slope = std::max(laid[r].settings.bank_slope, 0.05f);
        std::vector<float> bank_reach(stations.size(), 2.0f * spacing);
        for (size_t k = 0; k < stations.size(); ++k) {
            const LaidStation& station = stations[k];
            for (const float side : {1.0f, -1.0f}) {
                float last = 0.0f;
                const float step = std::max(spacing, 1.0f);
                for (float d = 0.0f; d <= kBankReach && d <= last + 10.0f; d += step) {
                    const glm::vec2 point = station.position + station.left * (side * (0.5f * station.width + d));
                    if (height.GetHeight(point.x, point.y) > station.level + BankRise(d, slope, laid[r].settings.bank) - 0.5f) {
                        last = d;
                    }
                }
                bank_reach[k] = std::max(bank_reach[k], last + 2.0f * spacing + 2.0f);
            }
        }
        for (size_t i = 0; i + 1 < stations.size(); ++i) {
            const LaidStation& a = stations[i];
            const LaidStation& b = stations[i + 1];
            const float reach = 0.5f * std::max(a.width, b.width) + std::max(bank_reach[i], bank_reach[i + 1]);
            const glm::vec2 low = glm::min(a.position, b.position) - glm::vec2(reach);
            const glm::vec2 high = glm::max(a.position, b.position) + glm::vec2(reach);
            const int x0 = std::max(0, static_cast<int>(std::floor(low.x / spacing)));
            const int z0 = std::max(0, static_cast<int>(std::floor(low.y / spacing)));
            const int x1 = std::min(width - 1, static_cast<int>(std::ceil(high.x / spacing)));
            const int z1 = std::min(depth - 1, static_cast<int>(std::ceil(high.y / spacing)));
            const glm::vec2 d = b.position - a.position;
            const float length2 = std::max(glm::dot(d, d), 1e-12f);
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) {
                    const glm::vec2 point(static_cast<float>(x) * spacing, static_cast<float>(z) * spacing);
                    const float t = std::clamp(glm::dot(point - a.position, d) / length2, 0.0f, 1.0f);
                    const float away = glm::length(point - (a.position + d * t)) - 0.5f * glm::mix(a.width, b.width, t);
                    if (away > reach - 0.5f * std::min(a.width, b.width)) {
                        continue;
                    }
                    const size_t c = at(x, z);
                    if (away >= 0.0f) {
                        bank_line[c] = std::min(bank_line[c], glm::mix(a.level, b.level, t) + BankRise(away, slope, laid[r].settings.bank));
                    }
                    if (away < edge[c]) {
                        edge[c] = away;
                        nearest[c] = static_cast<int>(r);
                        along_of[c] = glm::mix(a.along, b.along, t);
                        half_of[c] = 0.5f * glm::mix(a.width, b.width, t);
                    }
                }
            }
        }
    }
    };
    measure();  // with the levels from the banks, for the ring around their water
    // Its level where it comes from its banks: the lowest ground just past its water near each station (the points
    // beside its water, as a lake's shore), so that it does not spill over a bank lower than the two beside its axis.
    std::vector<std::vector<float>> ring(laid.size());
    for (size_t r = 0; r < laid.size(); ++r) {
        ring[r].assign(laid[r].stations.size(), std::numeric_limits<float>::infinity());
    }
    for (size_t c = 0; c < edge.size(); ++c) {
        if (nearest[c] < 0 || edge[c] >= 0.0f || piece[c] >= 0) {
            continue;
        }
        const int r = nearest[c];
        const int px = static_cast<int>(c % static_cast<size_t>(width));
        const int pz = static_cast<int>(c / static_cast<size_t>(width));
        const int around[4][2] = {{px - 1, pz}, {px + 1, pz}, {px, pz - 1}, {px, pz + 1}};
        for (const auto& [nx, nz] : around) {
            if (nx < 0 || nz < 0 || nx >= width || nz >= depth) {
                continue;
            }
            const size_t n = at(nx, nz);
            if ((nearest[n] == r && edge[n] < 0.0f) || piece[n] >= 0) {
                continue;
            }
            // Both stations around its own place on the axis: its level is mixed from theirs.
            const std::vector<LaidStation>& stations = laid[static_cast<size_t>(r)].stations;
            const float along = nearest[n] == r ? along_of[n] : along_of[c];
            const auto found = std::lower_bound(stations.begin(), stations.end(), along, [](const LaidStation& station, float at) { return station.along < at; });
            const size_t k = static_cast<size_t>(std::min<std::ptrdiff_t>(found - stations.begin(), static_cast<std::ptrdiff_t>(stations.size()) - 1));
            for (const size_t one : {k > 0 ? k - 1 : k, k}) {
                ring[static_cast<size_t>(r)][one] = std::min(ring[static_cast<size_t>(r)][one], source.heights[n]);
            }
        }
    }
    for (size_t r = 0; r < laid.size(); ++r) {
        for (size_t k = 0; k < laid[r].stations.size(); ++k) {
            LaidStation& station = laid[r].stations[k];
            if (station.from_banks && std::isfinite(ring[r][k])) {
                station.level = ring[r][k] - laid[r].settings.bank;  // its banks stand `bank` above it
                station.cap = station.level;  // smoothing never lifts it over the bank: it would spill
            }
        }
    }
    // What each river's mouth and source lie in: a lake, or another river's water.
    for (size_t r = 0; r < laid.size(); ++r) {
        for (int end = 0; end < 2; ++end) {
            const glm::vec2 point = end == 0 ? laid[r].stations.back().position : laid[r].stations.front().position;
            int in = -1;
            float in_at = 0.0f;
            int x = 0;
            int z = 0;
            if (cell_of(point, x, z) && piece[at(x, z)] >= 0) {
                in = piece[at(x, z)];
            }
            for (size_t q = 0; q < laid.size() && in < 0; ++q) {
                float along = 0.0f;
                float distance = 0.0f;
                float half = 0.0f;
                if (q != r) {
                    NearestOnRiver(laid[q].stations, point, along, distance, half);
                    if (distance < half) {
                        in = lake_count + static_cast<int>(q);
                        in_at = along;
                    }
                }
            }
            (end == 0 ? laid[r].mouth_in : laid[r].source_in) = in;
            (end == 0 ? laid[r].mouth_at : laid[r].source_at) = in_at;
        }
    }
    // Receivers first: a river's levels are settled after those of the rivers it leaves or ends in (a ring is cut).
    std::vector<int> order;
    std::vector<int> state(laid.size(), 0);  // 0 not seen, 1 being settled, 2 settled
    std::function<void(int)> visit = [&](int r) {
        if (state[static_cast<size_t>(r)] != 0) {
            return;
        }
        state[static_cast<size_t>(r)] = 1;
        for (const int in : {laid[static_cast<size_t>(r)].mouth_in, laid[static_cast<size_t>(r)].source_in}) {
            if (in >= lake_count && state[static_cast<size_t>(in - lake_count)] == 0) {
                visit(in - lake_count);
            }
        }
        state[static_cast<size_t>(r)] = 2;
        order.push_back(r);
    };
    for (size_t r = 0; r < laid.size(); ++r) {
        visit(static_cast<int>(r));
    }
    for (const int r : order) {
        LaidRiver& river = laid[static_cast<size_t>(r)];
        const auto level_in = [&](int in, float in_at, float& level) {
            if (in < 0) {
                return false;
            }
            level = in < lake_count ? piece_levels[static_cast<size_t>(in)] : LevelAlong(laid[static_cast<size_t>(in - lake_count)].stations, in_at);
            return true;
        };
        float mouth = 0.0f;
        float source_level = 0.0f;
        const bool has_mouth = level_in(river.mouth_in, river.mouth_at, mouth);
        const bool has_source = level_in(river.source_in, river.source_at, source_level);
        // Its first station in the water it ends in: from there on it is that water.
        size_t inside = river.stations.size() - 1;
        if (has_mouth) {
            while (inside > 0) {
                const glm::vec2 point = river.stations[inside - 1].position;
                int x = 0;
                int z = 0;
                bool in = false;
                if (river.mouth_in < lake_count) {
                    in = cell_of(point, x, z) && piece[at(x, z)] == river.mouth_in;
                } else {
                    float along = 0.0f;
                    float distance = 0.0f;
                    float half = 0.0f;
                    NearestOnRiver(laid[static_cast<size_t>(river.mouth_in - lake_count)].stations, point, along, distance, half);
                    in = distance < half;
                }
                if (!in) {
                    break;
                }
                --inside;
            }
        }
        river.raised = SettleLevels(river.stations, has_source ? &source_level : nullptr, has_mouth ? &mouth : nullptr, inside);
    }
    measure();  // again with the settled levels: a lower river reaches farther up its banks
    near_river = nearest;
    near_level.assign(edge.size(), 0.0f);
    for (size_t c = 0; c < edge.size(); ++c) {
        if (nearest[c] >= 0) {
            near_level[c] = LevelAlong(laid[static_cast<size_t>(nearest[c])].stations, along_of[c]);
        }
        if (nearest[c] < 0 || (piece[c] >= 0 && edge[c] >= 0.0f)) {
            continue;  // a lake's water is the lake's, and its shore is no river's bank
        }
        const LaidRiver& river = laid[static_cast<size_t>(nearest[c])];
        const float level = near_level[c];
        if (edge[c] < 0.0f) {
            // Its bed, by the distance from its edge, as a lake's.
            const float half = half_of[c];
            const WaterSettings& own = river.settings;
            const float away = -edge[c];
            float dig = 0.0f;
            if (own.bed == WaterBed::Natural) {
                const float deepest = std::min(own.depth, half * 0.2f);
                const float shelf = std::min(own.shore, half * 0.5f);
                const float profile = shelf > 0.0f ? 0.2f * Smooth(away / shelf) + 0.8f * Smooth((away - shelf) / std::max(half - shelf, 1e-3f))
                                                   : Smooth(away / std::max(half, 1e-3f));
                dig = std::max(deepest * profile, 0.02f);
            } else if (own.bed == WaterBed::Channel) {
                // A channel: its bank's slope goes on under the water down to `depth`, flat below.
                dig = std::max(std::min(own.depth, away / std::max(own.bank_slope, 1e-3f)), 0.02f);
            } else {
                const float t = std::clamp(away / std::max(own.shore, 1e-3f), 0.0f, 1.0f);
                dig = std::max(own.depth * t * t * (3.0f - 2.0f * t), 0.02f);
            }
            height.heights[c] = std::min(height.heights[c], level - dig);
            if (piece[c] >= 0) {
                continue;  // its bed goes on through the lake's shallows (no bank across its mouth), the water is the lake's
            }
            river_of[c] = nearest[c];
            river_level[c] = level;
        } else {
            // Its bank, rounded where it meets the ground (never at the water's edge); never raised.
            const float slope = std::max(river.settings.bank_slope, 0.05f);
            height.heights[c] = SoftMin(height.heights[c], std::min(bank_line[c], level + BankRise(edge[c], slope, river.settings.bank)), std::min(0.5f, 0.5f * edge[c] / slope));
        }
    }
    // Where it leaves or ends in another water, its water is drawn up to that water's edge: along each of its edges,
    // the last place out of the other water.
    const auto inside = [&](int in, glm::vec2 point) {
        int x = 0;
        int z = 0;
        if (!cell_of(point, x, z)) {
            return false;
        }
        return in < lake_count ? piece[at(x, z)] == in : river_of[at(x, z)] == in - lake_count;
    };
    rivers.clear();
    for (const LaidRiver& river : laid) {
        River made;
        for (const LaidStation& station : river.stations) {
            made.stations.push_back({station.position, station.width, station.level});
        }
        const float length = river.stations.back().along;
        made.start_left = made.start_right = 0.0f;
        made.end_left = made.end_right = length;
        for (int side = 0; side < 2; ++side) {
            const float sign = side == 0 ? 1.0f : -1.0f;
            const auto edge_point = [&](size_t i) { return river.stations[i].position + river.stations[i].left * (sign * 0.5f * river.stations[i].width); };
            if (river.mouth_in >= 0) {
                size_t i = river.stations.size() - 1;
                while (i > 0 && inside(river.mouth_in, edge_point(i))) {
                    --i;
                }
                (side == 0 ? made.end_left : made.end_right) = std::min(length, river.stations[std::min(i + 1, river.stations.size() - 1)].along);
            }
            if (river.source_in >= 0) {
                size_t i = 0;
                while (i + 1 < river.stations.size() && inside(river.source_in, edge_point(i))) {
                    ++i;
                }
                (side == 0 ? made.start_left : made.start_right) = river.stations[i > 0 ? i - 1 : 0].along;
            }
        }
        made.raised = river.raised;
        rivers.push_back(made);
    }
}

} // namespace

bool ImportHeightMap(const std::string& path, const HeightFileSettings& settings, HeightMap& map, std::string& error) {
    map = HeightMap{};
    if (!(settings.spacing > 0.0f)) {
        error = "the spacing of heights must be above zero";
        return false;
    }
    const std::string ending = Lower(fs::path(path).extension().string());
    int width = 0;
    int depth = 0;
    std::vector<float> values;
    if (ending == ".tif" || ending == ".tiff") {
        TiffSamples samples;
        if (!LoadTiffSamples(path.c_str(), samples, error)) {
            return false;
        }
        width = samples.width;
        depth = samples.depth;
        values = std::move(samples.values);
    } else if (ending == ".png") {
        float full = 0.0f;
        if (!LoadPictureChannel(path, width, depth, values, full, error)) {
            return false;
        }
    } else {
        std::vector<std::uint8_t> bytes;
        if (!ReadFileBytes(path, bytes)) {
            error = "cannot open " + path;
            return false;
        }
        const bool is_float = settings.raw_format == "f32";
        if (!is_float && settings.raw_format != "u16") {
            error = "a raw file's format is u16 or f32, not \"" + settings.raw_format + "\"";
            return false;
        }
        const size_t value_size = is_float ? 4u : 2u;
        const size_t count = bytes.size() / value_size;
        width = settings.raw_width;
        depth = settings.raw_depth;
        if (width <= 0 || depth <= 0) {
            width = depth = static_cast<int>(std::lround(std::sqrt(static_cast<double>(count))));
        }
        if (bytes.size() % value_size != 0 || static_cast<size_t>(width) * static_cast<size_t>(depth) != count) {
            error = path + ": " + std::to_string(bytes.size()) + " bytes are not " +
                    (settings.raw_width > 0 ? std::to_string(width) + " x " + std::to_string(depth) : std::string("a square")) + " points of " +
                    settings.raw_format + " (land.raw gives the size)";
            return false;
        }
        values.resize(count);
        for (size_t i = 0; i < count; ++i) {
            if (is_float) {
                std::memcpy(&values[i], &bytes[i * 4u], 4u);
            } else {
                values[i] = static_cast<float>(static_cast<std::uint16_t>(bytes[i * 2u] | (bytes[i * 2u + 1u] << 8)));
            }
        }
    }
    if (width < 2 || depth < 2 || width > kMaxPoints || depth > kMaxPoints) {
        error = path + ": " + std::to_string(width) + " x " + std::to_string(depth) + " points; a land takes 2 to " + std::to_string(kMaxPoints) +
                " along each side (a larger one: a wider spacing)";
        return false;
    }
    map.width = width;
    map.depth = depth;
    map.spacing = settings.spacing;
    map.heights.resize(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        map.heights[i] = values[i] * settings.scale + settings.offset;
    }
    return true;
}

bool ImportMaskPicture(const std::string& path, int width, int depth, std::vector<float>& values, std::string& error) {
    int picture_width = 0;
    int picture_depth = 0;
    std::vector<float> pixels;
    float full = 1.0f;
    if (!LoadPictureChannel(path, picture_width, picture_depth, pixels, full, error)) {
        return false;
    }
    values.resize(static_cast<size_t>(width) * static_cast<size_t>(depth));
    for (int z = 0; z < depth; ++z) {
        const float fz = depth > 1 ? static_cast<float>(z) / static_cast<float>(depth - 1) * static_cast<float>(picture_depth - 1) : 0.0f;
        const int z0 = std::min(static_cast<int>(fz), std::max(picture_depth - 2, 0));
        const int z1 = std::min(z0 + 1, picture_depth - 1);
        const float tz = fz - static_cast<float>(z0);
        for (int x = 0; x < width; ++x) {
            const float fx = width > 1 ? static_cast<float>(x) / static_cast<float>(width - 1) * static_cast<float>(picture_width - 1) : 0.0f;
            const int x0 = std::min(static_cast<int>(fx), std::max(picture_width - 2, 0));
            const int x1 = std::min(x0 + 1, picture_width - 1);
            const float tx = fx - static_cast<float>(x0);
            const auto pixel = [&](int px, int pz) { return pixels[static_cast<size_t>(pz) * static_cast<size_t>(picture_width) + static_cast<size_t>(px)]; };
            const float value = glm::mix(glm::mix(pixel(x0, z0), pixel(x1, z0), tx), glm::mix(pixel(x0, z1), pixel(x1, z1), tx), tz);
            values[static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x)] = value / full;
        }
    }
    return true;
}

void AddWater(TerrainMaps& maps, const std::vector<std::uint8_t>& water, const std::vector<float>& levels, const WaterSettings& settings) {
    WaterInput input;
    input.water = water;
    input.levels = levels;
    input.settings = settings;
    AddWater(maps, input);
}

void AddWater(TerrainMaps& maps, const WaterInput& input) {
    HeightMap& height = maps.height;
    const int width = height.width;
    const int depth = height.depth;
    const std::vector<std::uint8_t>& water = input.water;
    const std::vector<float>& levels = input.levels;
    const auto at = [width](int x, int z) { return static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x); };
    // Joined pieces of water, numbered in the order they are met (row by row): the same input gives the same lakes.
    struct Piece {
        float level = 0.0f;
        WaterSettings settings;
        int shape = -1;  // its first shape, whose outline its bank is measured from
        bool given = false;  // its level was given (it may stand over the ground: a dam holds it)
        int x0 = 0;
        int z0 = 0;
        int x1 = 0;
        int z1 = 0;
    };
    std::vector<int> piece(water.size(), -1);
    std::vector<Piece> pieces;
    std::vector<size_t> stack;
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            if (water[at(x, z)] == 0 || piece[at(x, z)] >= 0) {
                continue;
            }
            const int number = static_cast<int>(pieces.size());
            Piece made;
            made.x0 = made.x1 = x;
            made.z0 = made.z1 = z;
            float given = std::numeric_limits<float>::infinity();
            float shore = std::numeric_limits<float>::infinity();
            float lowest = std::numeric_limits<float>::infinity();
            int shape = -1;
            piece[at(x, z)] = number;
            stack.assign(1, at(x, z));
            while (!stack.empty()) {
                const size_t i = stack.back();
                stack.pop_back();
                const int px = static_cast<int>(i % static_cast<size_t>(width));
                const int pz = static_cast<int>(i / static_cast<size_t>(width));
                made.x0 = std::min(made.x0, px);
                made.x1 = std::max(made.x1, px);
                made.z0 = std::min(made.z0, pz);
                made.z1 = std::max(made.z1, pz);
                lowest = std::min(lowest, height.heights[i]);
                if (!levels.empty() && !std::isnan(levels[i])) {
                    given = std::min(given, levels[i]);
                }
                if (!input.shapes.empty() && input.shapes[i] >= 0 && (shape < 0 || input.shapes[i] < shape)) {
                    shape = input.shapes[i];
                }
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = px + dx;
                        const int nz = pz + dz;
                        if ((dx == 0 && dz == 0) || nx < 0 || nz < 0 || nx >= width || nz >= depth) {
                            continue;
                        }
                        const size_t n = at(nx, nz);
                        if (water[n] == 0) {
                            shore = std::min(shore, height.heights[n]);  // the ground around it
                        } else if (dx == 0 || dz == 0) {
                            if (piece[n] < 0) {
                                piece[n] = number;
                                stack.push_back(n);
                            }
                        }
                    }
                }
            }
            made.settings = shape >= 0 && static_cast<size_t>(shape) < input.shape_settings.size() ? input.shape_settings[static_cast<size_t>(shape)] : input.settings;
            made.shape = shape;
            made.level = std::isfinite(given) ? given : std::isfinite(shore) ? shore : lowest;
            made.given = std::isfinite(given);
            if (!std::isfinite(given) && made.settings.bank > 0.0f) {
                made.level -= made.settings.bank;  // its banks stand above its water
            }
            pieces.push_back(made);
        }
    }
    if (pieces.empty() && input.rivers.empty()) {
        return;
    }
    // Rivers take their levels from their banks as they were before anything was dug.
    const HeightMap source = input.rivers.empty() ? HeightMap() : height;
    if (!pieces.empty()) {
    // The ground under the water dug down, deepening from the edge.
    const std::vector<float> to_shore = ChamferDistance(width, depth, [&]() {
        std::vector<std::uint8_t> land(water.size());
        for (size_t i = 0; i < water.size(); ++i) {
            land[i] = water[i] == 0 ? 1 : 0;
        }
        return land;
    }(), 1.0e9f);
    // A natural bed: by the distance to the shore in meters, smoothed over about 2 m (the chamfer distance has
    // steps), and the farthest of it in its piece (its middle).
    std::vector<float> share(water.size(), 0.0f);
    std::vector<float> reach_of(pieces.size(), 0.0f);  // meters from the shore to the middle
    for (size_t p = 0; p < pieces.size(); ++p) {
        const Piece& one = pieces[p];
        if (one.settings.bed != WaterBed::Natural) {
            continue;
        }
        const int reach = std::clamp(static_cast<int>(std::lround(2.0f / height.spacing)), 1, 8);
        const int pad = 3 * reach;
        const int local_width = one.x1 - one.x0 + 1 + 2 * pad;
        const int local_depth = one.z1 - one.z0 + 1 + 2 * pad;
        std::vector<float> field(static_cast<size_t>(local_width) * static_cast<size_t>(local_depth), 0.0f);
        const auto local = [&](int x, int z) { return static_cast<size_t>(z - one.z0 + pad) * static_cast<size_t>(local_width) + static_cast<size_t>(x - one.x0 + pad); };
        for (int z = one.z0; z <= one.z1; ++z) {
            for (int x = one.x0; x <= one.x1; ++x) {
                if (piece[at(x, z)] == static_cast<int>(p)) {
                    field[local(x, z)] = to_shore[at(x, z)] * height.spacing;
                }
            }
        }
        Blur(field, local_width, local_depth, reach);
        float highest = 0.0f;
        for (int z = one.z0; z <= one.z1; ++z) {
            for (int x = one.x0; x <= one.x1; ++x) {
                if (piece[at(x, z)] == static_cast<int>(p)) {
                    share[at(x, z)] = field[local(x, z)];
                    highest = std::max(highest, field[local(x, z)]);
                }
            }
        }
        reach_of[p] = highest;
    }
    // How deep a lake's bed is dug at meters from its shore (for a natural bed, the blurred meters).
    const auto dig_at = [&](size_t p, float away) {
        const Piece& one = pieces[p];
        const WaterSettings& own = one.settings;
        if (own.bed == WaterBed::Natural) {
            // A shelf `shore` meters wide down to a fifth of the depth, then down to the depth in the middle;
            // never deeper than a fifth of the way from the shore to the middle, so a small pond is shallow.
            const float reach = reach_of[p];
            const float deepest = std::min(own.depth, reach * 0.2f);
            const float shelf = std::min(own.shore, reach * 0.5f);
            const float profile = shelf > 0.0f ? 0.2f * Smooth(away / shelf) + 0.8f * Smooth((away - shelf) / std::max(reach - shelf, 1e-3f))
                                               : Smooth(away / std::max(reach, 1e-3f));
            return std::max(deepest * profile, 0.02f);
        }
        if (own.bed == WaterBed::Channel) {
            // Its bank's slope goes on under the water, flat at `depth`.
            return std::max(std::min(own.depth, away / std::max(own.bank_slope, 1e-3f)), 0.02f);
        }
        const float t = std::clamp(away / std::max(own.shore, 1e-3f), 0.0f, 1.0f);
        return std::max(own.depth * t * t * (3.0f - 2.0f * t), 0.02f);
    };
    std::vector<std::uint8_t> under(water.size(), 0);
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            const size_t i = at(x, z);
            if (piece[i] < 0) {
                continue;
            }
            const Piece& one = pieces[static_cast<size_t>(piece[i])];
            const float dig = dig_at(static_cast<size_t>(piece[i]), one.settings.bed == WaterBed::Natural ? share[i] : to_shore[i] * height.spacing);
            if (height.heights[i] < one.level - dig) {
                under[i] = 1;  // the ground lies under its bed already: a dam's lake, not dug
            }
            height.heights[i] = std::min(height.heights[i], one.level - dig);
        }
    }
    // Banks: the ground beside a lake comes down to its water by its bank's slope, as far up the hillside as it takes to
    // meet the ground (no wall where a lake is dug into a slope), the crease where it meets the ground rounded. Where the
    // ground around it is lower than its water, a dam: a crest `bank` (at least 0.2 m) above the water, 2 m wide, its
    // outer side going down by the same slope. A lake drawn as a shape is measured from its outline itself, on both
    // sides (above its water the bank rises from the outline, under it the slope goes on in a band at the edge), so the
    // water's edge lies on the outline and not on the steps of the height grid; a lake from a mask from its points.
    {
        const auto outline_distance = [&](const Piece& one, size_t i) {
            const std::vector<glm::vec2>& outline = input.shape_points[static_cast<size_t>(one.shape)];
            const glm::vec2 point(static_cast<float>(i % static_cast<size_t>(width)) * height.spacing, static_cast<float>(i / static_cast<size_t>(width)) * height.spacing);
            float nearest = std::numeric_limits<float>::infinity();
            for (size_t a = 0, b = outline.size() - 1; a < outline.size(); b = a++) {
                const glm::vec2 d = outline[a] - outline[b];
                const float t = std::clamp(glm::dot(point - outline[b], d) / std::max(glm::dot(d, d), 1e-12f), 0.0f, 1.0f);
                nearest = std::min(nearest, glm::length(point - (outline[b] + d * t)));
            }
            return nearest;
        };
        const auto has_outline = [&](const Piece& one) {
            return one.shape >= 0 && static_cast<size_t>(one.shape) < input.shape_points.size() && input.shape_points[static_cast<size_t>(one.shape)].size() >= 3;
        };
        const auto slope_of = [](const Piece& one) { return std::max(one.settings.bank_slope, 0.05f); };
        const auto dam_slope = [&](const Piece& one) { return std::min(slope_of(one), 3.0f); };  // a dam's faces
        // Each lake on its own, in a window around it as far as a bank reaches: its distance from its water, meters
        // from its outline near it (exact) and from its points farther (the chamfer distance), blended between 8 and 12
        // m. Lakes near each other each cut their banks, the lower cut stays: no step where their banks meet.
        const int reach = static_cast<int>(std::ceil(kBankReach / height.spacing)) + 2;
        struct Window {
            int x0 = 0;
            int z0 = 0;
            int width = 0;
            int depth = 0;
            std::vector<float> points;  // chamfer distance from the lake's water, in points
        };
        const auto window_of = [&](size_t p) {
            const Piece& one = pieces[p];
            Window window;
            window.x0 = std::max(one.x0 - reach, 0);
            window.z0 = std::max(one.z0 - reach, 0);
            window.width = std::min(one.x1 + reach, width - 1) - window.x0 + 1;
            window.depth = std::min(one.z1 + reach, depth - 1) - window.z0 + 1;
            std::vector<std::uint8_t> source(static_cast<size_t>(window.width) * static_cast<size_t>(window.depth), 0);
            for (int z = 0; z < window.depth; ++z) {
                for (int x = 0; x < window.width; ++x) {
                    source[static_cast<size_t>(z) * static_cast<size_t>(window.width) + static_cast<size_t>(x)] = piece[at(window.x0 + x, window.z0 + z)] == static_cast<int>(p) ? 1 : 0;
                }
            }
            window.points = ChamferDistance(window.width, window.depth, source, 1.0e9f);
            return window;
        };
        const auto away_of = [&](const Piece& one, float points, size_t i) {
            const float meters = points * height.spacing;
            if (!has_outline(one) || meters > 12.0f) {
                return meters;
            }
            const float exact = outline_distance(one, i);
            return meters < 8.0f ? exact : glm::mix(exact, meters, Smooth((meters - 8.0f) / 4.0f));
        };
        // The banks: from the points beside each lake's water, up the ground as long as it stands above the bank.
        for (size_t p = 0; p < pieces.size(); ++p) {
            const Piece& one = pieces[p];
            const float slope = slope_of(one);
            const Window window = window_of(p);
            const auto global = [&](size_t l) {
                return at(window.x0 + static_cast<int>(l % static_cast<size_t>(window.width)), window.z0 + static_cast<int>(l / static_cast<size_t>(window.width)));
            };
            std::vector<std::uint8_t> cut(window.points.size(), 0);
            std::vector<size_t> grow;
            for (size_t l = 0; l < window.points.size(); ++l) {
                if (window.points[l] <= 1.5f && piece[global(l)] < 0) {
                    cut[l] = 1;
                    grow.push_back(l);
                }
            }
            while (!grow.empty()) {
                const size_t l = grow.back();
                grow.pop_back();
                const size_t i = global(l);
                const float meters = away_of(one, window.points[l], i);
                const float line = one.level + BankRise(meters, slope, one.settings.bank);
                if (height.heights[i] > line - 0.5f && meters <= kBankReach) {
                    const int lx = static_cast<int>(l % static_cast<size_t>(window.width));
                    const int lz = static_cast<int>(l / static_cast<size_t>(window.width));
                    for (int dz = -1; dz <= 1; ++dz) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = lx + dx;
                            const int nz = lz + dz;
                            if (nx < 0 || nz < 0 || nx >= window.width || nz >= window.depth) {
                                continue;
                            }
                            const size_t n = static_cast<size_t>(nz) * static_cast<size_t>(window.width) + static_cast<size_t>(nx);
                            if (cut[n] == 0 && piece[global(n)] < 0) {
                                cut[n] = 1;
                                grow.push_back(n);
                            }
                        }
                    }
                }
                // Rounded where it meets the ground, never at the water's edge (that would move the water).
                height.heights[i] = SoftMin(height.heights[i], line, std::min(0.5f, 0.5f * meters / slope));
            }
        }
        // The dams where the ground is lower than a lake's crest, after all the banks are cut.
        for (size_t p = 0; p < pieces.size(); ++p) {
            const Piece& one = pieces[p];
            const float slope = slope_of(one);
            const float crest = one.level + std::max(one.settings.bank, 0.2f);
            const float crest_from = (crest - one.level) * slope;  // where the bank's slope reaches the crest
            const Window window = window_of(p);
            for (size_t l = 0; l < window.points.size(); ++l) {
                const size_t i = at(window.x0 + static_cast<int>(l % static_cast<size_t>(window.width)), window.z0 + static_cast<int>(l / static_cast<size_t>(window.width)));
                if (piece[i] >= 0 || window.points[l] * height.spacing > crest_from + 2.0f + (crest - height.heights[i]) * dam_slope(one) + 2.0f * height.spacing) {
                    continue;
                }
                const float meters = away_of(one, window.points[l], i);
                const float dam = meters <= crest_from + 2.0f ? std::min(one.level + meters / slope, crest) : crest - (meters - crest_from - 2.0f) / dam_slope(one);
                height.heights[i] = std::max(height.heights[i], dam);
            }
        }
        for (size_t i = 0; i < piece.size(); ++i) {
            if (piece[i] < 0) {
                continue;
            }
            const Piece& one = pieces[static_cast<size_t>(piece[i])];
            {
                // Under the water the bank's slope goes on in a band of a few points at the edge, no deeper than the bed
                // is where the band ends: enough for the water's edge to lie on the outline, and the bed still only
                // deepens from the shore (no trench along it, no pit).
                const float band = 4.0f * height.spacing;
                if (has_outline(one) && to_shore[i] * height.spacing <= band + 2.0f * height.spacing) {
                    const float inside = outline_distance(one, i);
                    const float deepest = dig_at(static_cast<size_t>(piece[i]), band);
                    height.heights[i] = std::min(height.heights[i], one.level - std::min(inside / slope_of(one), deepest));
                }
                // A lake with its level given, over ground lower than its bed: the dam's face goes on under the water
                // (1 in 3 at the gentlest) until it meets the ground, no wall under the water.
                if (one.given && under[i] != 0 && has_outline(one) &&
                    to_shore[i] * height.spacing <= (one.level - height.heights[i]) * dam_slope(one) + 2.0f * height.spacing) {
                    height.heights[i] = std::max(height.heights[i], one.level - outline_distance(one, i) / dam_slope(one));
                }
            }
        }
    }
    }
    // Rivers after the lakes: they end in them, and take their levels.
    std::vector<int> river_of;
    std::vector<float> river_level;
    std::vector<int> near_river;
    std::vector<float> near_level;
    maps.rivers.clear();
    if (!input.rivers.empty()) {
        std::vector<float> piece_levels;
        for (const Piece& one : pieces) {
            piece_levels.push_back(one.level);
        }
        LayRivers(height, source, piece, piece_levels, input.rivers, river_of, river_level, near_river, near_level, maps.rivers);
    }
    // The water lies on the ground as the strokes leave it: what is lower than a lake's level and joined to it
    // is its water (four neighbors), what rises above it is dry. Without strokes and with levels from the
    // shores that is the pieces themselves. Into a river's water and banks only where the river stands as high as the lake
    // (a river the lake lifts: the lake backs up its valley, as above a dam), never where it runs lower (a river leaving
    // a lake through its dam cuts its banks under the lake's level; the lake does not run out over them).
    HeightMap stroked;
    const HeightMap* ground = &height;
    if (std::any_of(input.strokes.begin(), input.strokes.end(), [](const std::shared_ptr<const LandStroke>& stroke) { return stroke->IsHeight(); })) {
        stroked = height;
        PutLandStrokes(input.strokes, stroked);
        ground = &stroked;
    }
    std::vector<int> owner(water.size(), -1);
    for (size_t p = 0; p < pieces.size(); ++p) {
        const float level = pieces[p].level;
        const Piece& one = pieces[p];
        stack.clear();
        for (int z = one.z0; z <= one.z1; ++z) {
            for (int x = one.x0; x <= one.x1; ++x) {
                const size_t i = at(x, z);
                if (piece[i] == static_cast<int>(p) && ground->heights[i] < level) {
                    owner[i] = static_cast<int>(p);
                    stack.push_back(i);
                }
            }
        }
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            const int px = static_cast<int>(i % static_cast<size_t>(width));
            const int pz = static_cast<int>(i / static_cast<size_t>(width));
            const int around[4][2] = {{px - 1, pz}, {px + 1, pz}, {px, pz - 1}, {px, pz + 1}};
            for (const auto& [nx, nz] : around) {
                if (nx < 0 || nz < 0 || nx >= width || nz >= depth) {
                    continue;
                }
                const size_t n = at(nx, nz);
                if (owner[n] < 0 && piece[n] < 0 && (near_river.empty() || near_river[n] < 0 || near_level[n] >= level - 0.01f) && ground->heights[n] < level) {
                    owner[n] = static_cast<int>(p);
                    stack.push_back(n);
                }
            }
        }
    }
    // A river's water the same way, each point at the river's level beside it (the nearest place of its axis: a river
    // falls, and water reached from upstream must not carry its level down a slope), and never past the reach of its
    // own banks: its water does not run off over the land beyond (a river does not end in a flood).
    const int lake_count = static_cast<int>(pieces.size());
    std::vector<float> cell_level;
    if (!river_of.empty()) {
        cell_level = river_level;
        stack.clear();
        for (size_t i = 0; i < river_of.size(); ++i) {
            if (river_of[i] >= 0 && owner[i] < 0 && ground->heights[i] < river_level[i]) {
                owner[i] = lake_count + river_of[i];
                stack.push_back(i);
            }
        }
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            const int px = static_cast<int>(i % static_cast<size_t>(width));
            const int pz = static_cast<int>(i / static_cast<size_t>(width));
            const int around[4][2] = {{px - 1, pz}, {px + 1, pz}, {px, pz - 1}, {px, pz + 1}};
            for (const auto& [nx, nz] : around) {
                if (nx < 0 || nz < 0 || nx >= width || nz >= depth) {
                    continue;
                }
                const size_t n = at(nx, nz);
                if (near_river[n] != owner[i] - lake_count) {
                    continue;
                }
                const float there = near_level[n];
                if (owner[n] < 0 && piece[n] < 0 && river_of[n] < 0 && ground->heights[n] < there) {
                    owner[n] = owner[i];
                    cell_level[n] = there;
                    stack.push_back(n);
                }
            }
        }
    }
    struct Sum {
        double x = 0.0;
        double z = 0.0;
        double count = 0.0;
        float bottom = std::numeric_limits<float>::infinity();
    };
    std::vector<Sum> sums(pieces.size());
    for (int z = 0; z < depth; ++z) {
        for (int x = 0; x < width; ++x) {
            const size_t i = at(x, z);
            if (owner[i] < 0) {
                continue;
            }
            if (owner[i] >= lake_count) {
                maps.rivers[static_cast<size_t>(owner[i] - lake_count)].area += height.spacing * height.spacing;
                continue;
            }
            Sum& sum = sums[static_cast<size_t>(owner[i])];
            sum.x += static_cast<double>(x) * static_cast<double>(height.spacing);
            sum.z += static_cast<double>(z) * static_cast<double>(height.spacing);
            sum.count += 1.0;
            sum.bottom = std::min(sum.bottom, ground->heights[i]);
        }
    }
    maps.lakes.clear();
    for (size_t p = 0; p < sums.size(); ++p) {
        if (sums[p].count == 0.0) {
            continue;  // raised above its level everywhere
        }
        Lake lake;
        lake.center = glm::vec2(static_cast<float>(sums[p].x / sums[p].count), static_cast<float>(sums[p].z / sums[p].count));
        lake.level = pieces[p].level;
        lake.area = static_cast<float>(sums[p].count) * height.spacing * height.spacing;
        lake.max_depth = pieces[p].level - sums[p].bottom;
        maps.lakes.push_back(lake);
    }
    // On the map grid: water where the nearest height point is water, then one point past the shore.
    const int map_width = maps.map_width;
    const int map_depth = maps.map_depth;
    const size_t map_count = static_cast<size_t>(map_width) * static_cast<size_t>(map_depth);
    std::vector<float> level(map_count, TerrainMaps::kNoWater);
    std::vector<std::uint8_t> wet(map_count, 0);
    TerrainNamedMap river_map;
    river_map.name = "river";
    if (!river_of.empty()) {
        river_map.values.assign(map_count, 0.0f);
    }
    for (int z = 0; z < map_depth; ++z) {
        for (int x = 0; x < map_width; ++x) {
            const int hx = std::clamp(static_cast<int>(std::lround(static_cast<float>(x) * maps.map_spacing / height.spacing)), 0, width - 1);
            const int hz = std::clamp(static_cast<int>(std::lround(static_cast<float>(z) * maps.map_spacing / height.spacing)), 0, depth - 1);
            const int number = owner[at(hx, hz)];
            if (number >= 0) {
                const size_t m = static_cast<size_t>(z) * static_cast<size_t>(map_width) + static_cast<size_t>(x);
                level[m] = number < lake_count ? pieces[static_cast<size_t>(number)].level : cell_level[at(hx, hz)];
                wet[m] = 1;
                if (number >= lake_count) {
                    river_map.values[m] = 1.0f;
                }
            }
        }
    }
    maps.water_level = level;
    for (int z = 0; z < map_depth; ++z) {
        for (int x = 0; x < map_width; ++x) {
            const size_t m = static_cast<size_t>(z) * static_cast<size_t>(map_width) + static_cast<size_t>(x);
            if (wet[m] != 0) {
                continue;
            }
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    const int nz = z + dz;
                    if (nx >= 0 && nz >= 0 && nx < map_width && nz < map_depth) {
                        const size_t n = static_cast<size_t>(nz) * static_cast<size_t>(map_width) + static_cast<size_t>(nx);
                        if (wet[n] != 0 && (maps.water_level[m] == TerrainMaps::kNoWater || level[n] < maps.water_level[m])) {
                            maps.water_level[m] = level[n];
                        }
                    }
                }
            }
        }
    }
    maps.water_distance = ChamferDistance(map_width, map_depth, wet, TerrainMaps::kFarFromWater);
    for (float& meters : maps.water_distance) {
        meters = std::min(meters < TerrainMaps::kFarFromWater ? meters * maps.map_spacing : meters, TerrainMaps::kFarFromWater);
    }
    if (!river_of.empty()) {
        maps.named_maps.push_back(std::move(river_map));  // rules may ask for it: "map river 0.5 1 0.1"
    }
}

bool LoadLevelLandHeights(const Level& level, TerrainMaps& maps, std::string& error) {
    maps = TerrainMaps{};
    const LevelLandHeights& land = level.land;
    if (!(land.spacing > 0.0f) || !(land.map_spacing > 0.0f) || !IsWhole(static_cast<double>(land.map_spacing / land.spacing))) {
        error = "land.map_spacing must be a whole multiple of land.spacing";
        return false;
    }
    HeightMap& height = maps.height;
    if (!land.heights.empty()) {
        HeightFileSettings file;
        file.spacing = land.spacing;
        file.scale = land.scale;
        file.offset = land.offset;
        file.raw_width = land.raw_width;
        file.raw_depth = land.raw_depth;
        file.raw_format = land.raw_format;
        if (!ImportHeightMap(level.GetPath(land.heights), file, height, error)) {
            return false;
        }
    } else {
        const double points_x = static_cast<double>(land.size_x / land.spacing);
        const double points_z = static_cast<double>(land.size_z / land.spacing);
        if (!IsWhole(points_x) || !IsWhole(points_z) || points_x + 1.0 > kMaxPoints || points_z + 1.0 > kMaxPoints) {
            error = "land.size must be a whole number of land.spacing, at most " + std::to_string(kMaxPoints - 1) + " of them";
            return false;
        }
        height.width = static_cast<int>(std::lround(points_x)) + 1;
        height.depth = static_cast<int>(std::lround(points_z)) + 1;
        height.spacing = land.spacing;
        height.heights.assign(static_cast<size_t>(height.width) * static_cast<size_t>(height.depth), land.height);
    }
    // The map grid over the whole land, also when there are no maps: rules read slope and height on it.
    const double map_x = static_cast<double>(height.GetSizeX() / land.map_spacing);
    const double map_z = static_cast<double>(height.GetSizeZ() / land.map_spacing);
    if (!IsWhole(map_x) || !IsWhole(map_z)) {
        error = "the land (" + std::to_string(height.GetSizeX()) + " x " + std::to_string(height.GetSizeZ()) +
                " m) is not a whole number of land.map_spacing";
        return false;
    }
    maps.map_spacing = land.map_spacing;
    maps.map_width = static_cast<int>(std::lround(map_x)) + 1;
    maps.map_depth = static_cast<int>(std::lround(map_z)) + 1;
    for (const LevelLandMask& mask : land.maps) {
        TerrainNamedMap map;
        map.name = mask.name;
        if (maps.FindMap(mask.name) != nullptr || !ImportMaskPicture(level.GetPath(mask.file), maps.map_width, maps.map_depth, map.values, error)) {
            if (error.empty()) {
                error = "land.map " + mask.name + " is there twice, or names a map of the generator";
            }
            return false;
        }
        maps.named_maps.push_back(std::move(map));
    }
    if (!land.water_mask.empty() || !land.water.empty()) {
        const size_t count = height.heights.size();
        WaterInput input;
        input.water.assign(count, 0);
        input.settings.depth = land.water_depth;
        input.settings.shore = land.water_shore;
        input.settings.bed = land.water_bed == "natural" ? WaterBed::Natural : land.water_bed == "channel" ? WaterBed::Channel : WaterBed::Dish;
        input.settings.bank = land.water_bank;
        input.settings.bank_slope = land.water_bank_slope;
        if (!land.water_mask.empty()) {
            std::vector<float> mask;
            if (!ImportMaskPicture(level.GetPath(land.water_mask), height.width, height.depth, mask, error)) {
                return false;
            }
            for (size_t i = 0; i < count; ++i) {
                input.water[i] = mask[i] > 0.5f ? 1 : 0;
            }
        }
        std::vector<WaterShape> shapes;
        if (!land.water.empty()) {
            std::string text;
            if (!level.ReadText(land.water, text)) {
                error = "cannot open " + level.GetPath(land.water);
                return false;
            }
            if (!ParseWaterShapes(text, shapes, error)) {
                error = level.GetPath(land.water) + ": " + error;
                return false;
            }
            input.levels.assign(count, std::numeric_limits<float>::quiet_NaN());
            input.shapes.assign(count, -1);
            for (size_t s = 0; s < shapes.size(); ++s) {
                const WaterShape& shape = shapes[s];
                WaterSettings own = input.settings;
                own.depth = shape.has_depth ? shape.depth : own.depth;
                own.shore = shape.has_shore ? shape.shore : own.shore;
                own.bed = shape.bed != WaterBed::Default ? shape.bed : own.bed;
                own.bank = shape.has_bank ? shape.bank : own.bank;
                own.bank_slope = shape.has_bank_slope ? shape.bank_slope : own.bank_slope;
                input.shape_settings.push_back(own);
                // A lake's outline as it is laid: its points, or the curve through them about every meter.
                const std::vector<glm::vec2> outline = shape.kind == WaterKind::Lake ? GetLakeOutline(shape, std::max(height.spacing, 1.0f)) : std::vector<glm::vec2>();
                input.shape_points.push_back(outline);
                if (shape.kind == WaterKind::River) {
                    RiverInput river;
                    river.points = shape.points;
                    river.widths = shape.widths;
                    river.levels = shape.levels;
                    river.settings = own;
                    input.rivers.push_back(river);
                    continue;
                }
                glm::vec2 low = outline[0];
                glm::vec2 high = outline[0];
                for (const glm::vec2& point : outline) {
                    low = glm::min(low, point);
                    high = glm::max(high, point);
                }
                const int x0 = std::max(static_cast<int>(std::floor(low.x / height.spacing)), 0);
                const int z0 = std::max(static_cast<int>(std::floor(low.y / height.spacing)), 0);
                const int x1 = std::min(static_cast<int>(std::ceil(high.x / height.spacing)), height.width - 1);
                const int z1 = std::min(static_cast<int>(std::ceil(high.y / height.spacing)), height.depth - 1);
                for (int z = z0; z <= z1; ++z) {
                    const float pz = static_cast<float>(z) * height.spacing;
                    for (int x = x0; x <= x1; ++x) {
                        const float px = static_cast<float>(x) * height.spacing;
                        bool inside = false;
                        for (size_t a = 0, b = outline.size() - 1; a < outline.size(); b = a++) {
                            const glm::vec2& p = outline[a];
                            const glm::vec2& q = outline[b];
                            if ((p.y > pz) != (q.y > pz) && px < (q.x - p.x) * (pz - p.y) / (q.y - p.y) + p.x) {
                                inside = !inside;
                            }
                        }
                        if (inside) {
                            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(height.width) + static_cast<size_t>(x);
                            input.water[i] = 1;
                            if (input.shapes[i] < 0) {
                                input.shapes[i] = static_cast<int>(s);
                            }
                            if (shape.has_level) {
                                input.levels[i] = std::isnan(input.levels[i]) ? shape.level : std::min(input.levels[i], shape.level);
                            }
                        }
                    }
                }
            }
        }
        // The water lies on the land as its brushes left it: those that can reach it (FindWaterStrokes).
        std::string strokes;
        LandStrokes all;
        if (!level.strokes.empty() && level.ReadText(level.strokes, strokes) && !ParseLandStrokes(strokes, all, error)) {
            error = level.GetPath(level.strokes) + ": " + error;
            return false;
        }
        input.strokes = FindWaterStrokes(shapes, !land.water_mask.empty(), all);
        AddWater(maps, input);
    }
    return true;
}

} // namespace poligon
