#include "poligon/world/water.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <map>

#include "poligon/core/fatal_error.h"
#include "poligon/world/land.h"

namespace poligon {

namespace {

// One lake's squares of water in a range of the map grid, as a mesh relative to a corner.
struct LakeMesh {
    int lake = 0;
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
};

// The points of the map grid around water as the meshes see them: a lake's (its level, not a river's), dry, or other
// water (a river's, and the points just past its shore), under a river's ribbon or out of its reach.
class WaterPoints {
public:
    enum class Kind { Dry, Lake, Ribbon, Spill };

    WaterPoints(const TerrainMaps& maps, const std::vector<River>& rivers) : maps_(maps), rivers_(rivers) {
        river_ = maps.FindMap("river");
        last_x_ = maps.map_first_x + maps.map_width - 1;
        last_z_ = maps.map_first_z + maps.map_depth - 1;
        for (const River& one : rivers) {
            glm::vec2 low(1.0e30f);
            glm::vec2 high(-1.0e30f);
            for (const RiverStation& station : one.stations) {
                low = glm::min(low, station.position - glm::vec2(0.5f * station.width + 1.0f));
                high = glm::max(high, station.position + glm::vec2(0.5f * station.width + 1.0f));
            }
            boxes_.push_back({low, high});
        }
    }

    bool Inside(int x, int z) const { return x >= maps_.map_first_x && z >= maps_.map_first_z && x <= last_x_ && z <= last_z_; }

    // The water's level at a point, kNoWater where there is none.
    float Level(int x, int z) const {
        return Inside(x, z) ? maps_.water_level[Index(x, z)] : TerrainMaps::kNoWater;
    }

    // A point of a lake at `level`: its water or just past its shore, not a river's.
    bool Holds(int x, int z, float level) const {
        if (!Inside(x, z)) {
            return false;
        }
        const size_t m = Index(x, z);
        const float there = maps_.water_level[m];
        return there != TerrainMaps::kNoWater && std::fabs(there - level) < 0.001f && (river_ == nullptr || (*river_)[m] < 0.5f);
    }

    Kind KindOf(int x, int z) const {
        const float level = Level(x, z);
        if (level == TerrainMaps::kNoWater) {
            return Kind::Dry;
        }
        for (const Lake& lake : maps_.lakes) {
            if (Holds(x, z, lake.level)) {
                return Kind::Lake;
            }
        }
        return Outside(x, z) > 0.0f ? Kind::Spill : Kind::Ribbon;
    }

    // Meters a point lies out of the nearest river's ribbon (its half width and 1 m from its axis, where it is drawn
    // along it); below zero under one.
    float Outside(int x, int z) const {
        const glm::vec2 point(static_cast<float>(x) * maps_.map_spacing, static_cast<float>(z) * maps_.map_spacing);
        float outside = 1.0e30f;
        for (size_t r = 0; r < rivers_.size(); ++r) {
            const River& one = rivers_[r];
            if (point.x < boxes_[r].first.x || point.y < boxes_[r].first.y || point.x > boxes_[r].second.x || point.y > boxes_[r].second.y) {
                continue;
            }
            const float from = std::min(one.start_left, one.start_right);
            const float to = std::max(one.end_left, one.end_right);
            float along = 0.0f;
            for (size_t i = 0; i + 1 < one.stations.size(); ++i) {
                const glm::vec2 a = one.stations[i].position;
                const glm::vec2 d = one.stations[i + 1].position - a;
                const float length = glm::length(d);
                const float next = along + length;
                if (length > 1e-6f && next > from && along < to) {
                    const float t = std::clamp(glm::dot(point - a, d) / (length * length), 0.0f, 1.0f);
                    const float reach = 0.5f * glm::mix(one.stations[i].width, one.stations[i + 1].width, t) + 1.0f;
                    outside = std::min(outside, glm::length(point - (a + d * t)) - reach);
                }
                along = next;
            }
        }
        return outside;
    }

private:
    size_t Index(int x, int z) const {
        return static_cast<size_t>(z - maps_.map_first_z) * static_cast<size_t>(maps_.map_width) + static_cast<size_t>(x - maps_.map_first_x);
    }

    const TerrainMaps& maps_;
    const std::vector<River>& rivers_;
    const std::vector<float>* river_ = nullptr;
    int last_x_ = 0;
    int last_z_ = 0;
    std::vector<std::pair<glm::vec2, glm::vec2>> boxes_;
};

// The part of map cell (x, z) whose corners `mine` says are its own, as a fan: those corners and, on each side to a
// corner not its own, the point `cut` gives (0 at the own corner, 1 at the other). Positions in map points, levels per
// vertex (an own corner's, a cut point that of the own corner it comes from). Gives the vertices' count (at most 8).
template <typename Mine, typename Cut, typename LevelOf>
int CellPart(int x, int z, Mine mine, Cut cut, LevelOf level_of, glm::vec3 (&polygon)[8]) {
    const int offsets[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};  // around the cell
    int count = 0;
    for (int c = 0; c < 4; ++c) {
        const int n = (c + 1) % 4;
        const int cx = x + offsets[c][0];
        const int cz = z + offsets[c][1];
        const int nx = x + offsets[n][0];
        const int nz = z + offsets[n][1];
        const bool here_mine = mine(cx, cz);
        const bool next_mine = mine(nx, nz);
        if (here_mine) {
            polygon[count++] = glm::vec3(static_cast<float>(cx), level_of(cx, cz), static_cast<float>(cz));
        }
        if (here_mine != next_mine) {
            const int ox = here_mine ? cx : nx;  // the own corner
            const int oz = here_mine ? cz : nz;
            const int fx = here_mine ? nx : cx;  // the other
            const int fz = here_mine ? nz : cz;
            const float t = std::clamp(cut(ox, oz, fx, fz), 0.0f, 1.0f);
            polygon[count++] = glm::vec3(glm::mix(static_cast<float>(ox), static_cast<float>(fx), t), level_of(ox, oz),
                                         glm::mix(static_cast<float>(oz), static_cast<float>(fz), t));
        }
    }
    return count;
}

// Adds a fan from CellPart to `mesh`, relative to map point (corner_x, corner_z), the levels taken as they are or not.
void AddCellPart(LakeMesh& mesh, const glm::vec3 (&polygon)[8], int count, float spacing, int corner_x, int corner_z, bool with_level) {
    if (count < 3) {
        return;
    }
    const std::uint32_t first = static_cast<std::uint32_t>(mesh.vertices.size());
    for (int k = 0; k < count; ++k) {
        MeshVertex vertex;
        vertex.position = {(polygon[k].x - static_cast<float>(corner_x)) * spacing, with_level ? polygon[k].y : 0.0f,
                           (polygon[k].z - static_cast<float>(corner_z)) * spacing};
        vertex.normal = {0.0f, 1.0f, 0.0f};  // a river's mesh: not widened far away (water.material.hlsl)
        vertex.uv = {vertex.position.x, vertex.position.z};
        vertex.uv1 = with_level ? glm::vec2(0.0f) : vertex.uv;
        mesh.vertices.push_back(vertex);
    }
    // Counter-clockwise seen from above (+Y): around the cell in this order is clockwise, so backwards.
    for (int k = 1; k + 1 < count; ++k) {
        for (const int corner : {0, k + 1, k}) {
            mesh.indices.push_back(first + static_cast<std::uint32_t>(corner));
        }
    }
}

// Where a cell's side from an own corner meets a river's ribbon: where Outside crosses `under` (meters under the
// ribbon's edge; 0 at it), the whole side when the other does not reach that far under, or halfway when the own corner
// lies under a ribbon too (where a river ends in a lake).
float RibbonCut(const WaterPoints& points, int ox, int oz, int fx, int fz, float under) {
    const float own = points.Outside(ox, oz) + under;
    const float other = points.Outside(fx, fz) + under;
    if (own <= 0.0f) {
        return 0.5f;
    }
    return other > 0.0f ? 1.0f : own / (own - other);
}

// The water of the lakes in the squares (`square_points` map points on a side) with indices [first_column, end_column)
// x [first_row, end_row) of the whole map's squares, one mesh per lake. Vertices are relative to map point (corner_x,
// corner_z). `maps` may be a window that covers the squares. A lake's water is drawn over each cell of the map whose
// four points hold its level (its water and the points just past its shore, where the ground stands over it): it
// reaches one point past the shore, under the bank, and never farther, so it does not hang over lower ground beyond
// (2026-12-04; it was drawn by whole squares). The cells of a row are joined into strips. Where a cell's points are
// the lake's and other water's, its lake part is cut (marching squares): at a river's ribbon's edge, or halfway to
// the other water's own cells (BuildRiverSpill), so no gap shows where they meet (2026-12-04; such a cell was left
// out, and its whole 2 m left dry ground between the two). Where the other water stands higher, the lake's part goes
// on under it to the cell's far side, and so does a river's lower water under a lake: the higher, drawn over it,
// hides it, and no crack shows through the step between their levels when seen from the side.
std::vector<LakeMesh> BuildLakeMeshes(const TerrainMaps& maps, const std::vector<River>& rivers, int first_column, int first_row, int end_column,
                                      int end_row, int square_points, int corner_x, int corner_z) {
    std::vector<LakeMesh> meshes;
    const WaterPoints points(maps, rivers);
    const int last_x = maps.map_first_x + maps.map_width - 1;
    const int last_z = maps.map_first_z + maps.map_depth - 1;
    // A river's water is drawn by its ribbon (BuildRiverMesh), not by the lakes' cells.
    const bool cut = maps.FindMap("river") != nullptr && !rivers.empty();
    const auto holds = [&](int x, int z, float level) { return points.Holds(x, z, level); };
    const int x_begin = first_column * square_points;
    const int x_end = std::min(end_column * square_points, last_x);  // cells [x, x + 1)
    const int z_begin = first_row * square_points;
    const int z_end = std::min(end_row * square_points, last_z);
    for (size_t lake_index = 0; lake_index < maps.lakes.size(); ++lake_index) {
        const Lake& lake = maps.lakes[lake_index];
        // Lakes at one level (two drawn on flat land) share the cells of that level: the first draws them.
        bool drawn = false;
        for (size_t before = 0; before < lake_index && !drawn; ++before) {
            drawn = std::fabs(maps.lakes[before].level - lake.level) < 0.001f;
        }
        if (drawn) {
            continue;
        }
        LakeMesh mesh;
        mesh.lake = static_cast<int>(lake_index);
        const auto strip = [&](int x0, int x1, int z) {
            const float left = static_cast<float>(x0 - corner_x) * maps.map_spacing;
            const float right = static_cast<float>(x1 - corner_x) * maps.map_spacing;
            const float near_z = static_cast<float>(z - corner_z) * maps.map_spacing;
            const float far_z = near_z + maps.map_spacing;
            const std::uint32_t first = static_cast<std::uint32_t>(mesh.vertices.size());
            for (int corner = 0; corner < 4; ++corner) {
                MeshVertex vertex;
                vertex.position = {corner & 1 ? right : left, 0.0f, corner & 2 ? far_z : near_z};
                vertex.normal = {0.0f, 1.0f, 0.0f};
                vertex.uv = {vertex.position.x, vertex.position.z};
                vertex.uv1 = vertex.uv;
                mesh.vertices.push_back(vertex);
            }
            // Counter-clockwise seen from above (+Y).
            for (const std::uint32_t corner : {0u, 2u, 1u, 1u, 2u, 3u}) {
                mesh.indices.push_back(first + corner);
            }
        };
        // A cell whose points are the lake's and other water's (no dry ground): the lake's part.
        const auto part = [&](int x, int z) {
            int lakes = 0;
            for (const auto& [dx, dz] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}}) {
                if (points.Level(x + dx, z + dz) == TerrainMaps::kNoWater) {
                    return;  // dry ground beside it: as before
                }
                lakes += holds(x + dx, z + dz, lake.level) ? 1 : 0;
            }
            if (lakes == 0 || lakes == 4) {
                return;
            }
            glm::vec3 polygon[8];
            const int count = CellPart(
                x, z, [&](int px, int pz) { return holds(px, pz, lake.level); },
                [&](int ox, int oz, int fx, int fz) {
                    if (points.KindOf(fx, fz) == WaterPoints::Kind::Ribbon) {
                        return RibbonCut(points, ox, oz, fx, fz, 0.0f);
                    }
                    return points.Level(fx, fz) > lake.level + 0.001f ? 1.0f : 0.5f;  // the lower water goes on under the higher
                },
                [](int, int) { return 0.0f; }, polygon);
            AddCellPart(mesh, polygon, count, maps.map_spacing, corner_x, corner_z, false);
        };
        for (int z = z_begin; z < z_end; ++z) {
            int run = -1;
            for (int x = x_begin; x <= x_end; ++x) {
                const bool wet = x < x_end && holds(x, z, lake.level) && holds(x + 1, z, lake.level) && holds(x, z + 1, lake.level) &&
                                 holds(x + 1, z + 1, lake.level);
                if (wet && run < 0) {
                    run = x;
                } else if (!wet && run >= 0) {
                    strip(run, x, z);
                    run = -1;
                }
                if (!wet && x < x_end && cut) {
                    part(x, z);
                }
            }
        }
        if (!mesh.vertices.empty()) {
            meshes.push_back(std::move(mesh));
        }
    }
    return meshes;
}

// A river's water out of the reach of its ribbon, added to `mesh` (the rivers', levels as they are) in the same squares
// as BuildLakeMeshes: where the land beside a river lies lower than it within its banks (strokes dug it, or the river
// stands over the ground, as where it leaves a lake held by a dam), its water lies there at its level, cell by cell,
// and halfway to a lake's cells (2026-12-04; it was not drawn, and the ground showed through). It reaches half a meter
// under the ribbon, 3 cm lower: the ribbon, drawn before it and writing its depth, hides it there, and no crack shows
// where the ribbon's straight edges and the cut by distance from its axis part.
void BuildRiverSpill(const TerrainMaps& maps, const std::vector<River>& rivers, int first_column, int first_row, int end_column, int end_row,
                     int square_points, int corner_x, int corner_z, LakeMesh& mesh) {
    if (rivers.empty() || maps.FindMap("river") == nullptr || maps.water_level.empty()) {
        return;
    }
    constexpr float kUnder = 0.5f;
    const WaterPoints points(maps, rivers);
    const int last_x = maps.map_first_x + maps.map_width - 1;
    const int last_z = maps.map_first_z + maps.map_depth - 1;
    const int x_begin = first_column * square_points;
    const int x_end = std::min(end_column * square_points, last_x);
    const int z_begin = first_row * square_points;
    const int z_end = std::min(end_row * square_points, last_z);
    const int width = x_end - x_begin + 1;
    // Each point's kind once (Outside is the costly part).
    std::vector<WaterPoints::Kind> kinds(static_cast<size_t>(width) * static_cast<size_t>(z_end - z_begin + 1));
    for (int z = z_begin; z <= z_end; ++z) {
        for (int x = x_begin; x <= x_end; ++x) {
            kinds[static_cast<size_t>(z - z_begin) * static_cast<size_t>(width) + static_cast<size_t>(x - x_begin)] = points.KindOf(x, z);
        }
    }
    const auto kind = [&](int x, int z) { return kinds[static_cast<size_t>(z - z_begin) * static_cast<size_t>(width) + static_cast<size_t>(x - x_begin)]; };
    for (int z = z_begin; z < z_end; ++z) {
        for (int x = x_begin; x < x_end; ++x) {
            int spills = 0;
            bool dry = false;
            for (const auto& [dx, dz] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}}) {
                const WaterPoints::Kind here = kind(x + dx, z + dz);
                spills += here == WaterPoints::Kind::Spill ? 1 : 0;
                dry = dry || here == WaterPoints::Kind::Dry;
            }
            if (spills == 0 || dry) {
                continue;
            }
            glm::vec3 polygon[8];
            const int count = CellPart(
                x, z, [&](int px, int pz) { return kind(px, pz) == WaterPoints::Kind::Spill; },
                [&](int ox, int oz, int fx, int fz) {
                    if (kind(fx, fz) == WaterPoints::Kind::Ribbon) {
                        return RibbonCut(points, ox, oz, fx, fz, kUnder);
                    }
                    return points.Level(fx, fz) > points.Level(ox, oz) + 0.001f ? 1.0f : 0.5f;  // the lower water goes on under the higher
                },
                [&](int px, int pz) { return points.Level(px, pz) - 0.03f; }, polygon);
            AddCellPart(mesh, polygon, count, maps.map_spacing, corner_x, corner_z, true);
        }
    }
}

// A point of a river's ribbon while it is cut: map meters, the level, -1 (right edge) to 1 (left edge) across, the
// way to its left bank and its half width.
struct RibbonPoint {
    glm::vec2 position{0.0f};
    float level = 0.0f;
    float across = 0.0f;
    glm::vec2 left{0.0f};
    float half = 0.0f;
};

RibbonPoint MixRibbon(const RibbonPoint& a, const RibbonPoint& b, float t) {
    return {glm::mix(a.position, b.position, t), glm::mix(a.level, b.level, t), glm::mix(a.across, b.across, t), glm::mix(a.left, b.left, t),
            glm::mix(a.half, b.half, t)};
}

// The part of a polygon on the inner side of one edge of a rectangle (Sutherland and Hodgman).
std::vector<RibbonPoint> ClipRibbon(const std::vector<RibbonPoint>& polygon, int axis, float bound, bool keep_below) {
    std::vector<RibbonPoint> kept;
    for (size_t i = 0; i < polygon.size(); ++i) {
        const RibbonPoint& a = polygon[i];
        const RibbonPoint& b = polygon[(i + 1) % polygon.size()];
        const float va = a.position[axis] - bound;
        const float vb = b.position[axis] - bound;
        const bool a_in = keep_below ? va <= 0.0f : va >= 0.0f;
        const bool b_in = keep_below ? vb <= 0.0f : vb >= 0.0f;
        if (a_in) {
            kept.push_back(a);
        }
        if (a_in != b_in) {
            kept.push_back(MixRibbon(a, b, va / (va - vb)));
        }
    }
    return kept;
}

// The water of the rivers in the rectangle [low, high] of the map (where it leaves or ends in another water, up to that
// water's edge), as triangles relative to map point `corner`. The ribbon reaches 1 m past each edge, under the bank;
// each vertex keeps the way to its bank, -1 to 1 across, in its normal (y 0) and its half width in uv1.x, by which the
// engine's water widens a far river to about a pixel and a half (water.material.hlsl).
LakeMesh BuildRiverMesh(const std::vector<River>& rivers, glm::vec2 low, glm::vec2 high, glm::vec2 corner) {
    LakeMesh mesh;
    mesh.lake = -1;
    // Rivers that end lower last: a river joining another lies higher where they meet.
    std::vector<size_t> order(rivers.size());
    for (size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&rivers](size_t a, size_t b) {
        return rivers[a].stations.back().level > rivers[b].stations.back().level;
    });
    for (const size_t index : order) {
        const River& river = rivers[index];
        const std::vector<RiverStation>& stations = river.stations;
        if (stations.size() < 2) {
            continue;
        }
        std::vector<float> along(stations.size(), 0.0f);
        std::vector<glm::vec2> left(stations.size());
        glm::vec2 box_low(1.0e30f);
        glm::vec2 box_high(-1.0e30f);
        for (size_t i = 0; i < stations.size(); ++i) {
            along[i] = i > 0 ? along[i - 1] + glm::length(stations[i].position - stations[i - 1].position) : 0.0f;
            const glm::vec2 from = stations[i > 0 ? i - 1 : i].position;
            const glm::vec2 to = stations[i + 1 < stations.size() ? i + 1 : i].position;
            const glm::vec2 axis = glm::length(to - from) > 1e-6f ? glm::normalize(to - from) : glm::vec2(1.0f, 0.0f);
            left[i] = glm::vec2(-axis.y, axis.x);
            box_low = glm::min(box_low, stations[i].position - glm::vec2(0.5f * stations[i].width + 2.0f));
            box_high = glm::max(box_high, stations[i].position + glm::vec2(0.5f * stations[i].width + 2.0f));
        }
        if (box_high.x < low.x || box_high.y < low.y || box_low.x > high.x || box_low.y > high.y) {
            continue;
        }
        // How far each edge may lie from the axis: on the inside of a bend tighter than half the river's width no
        // farther than nine tenths of the bend's radius, so the ribbon does not fold over itself there.
        std::vector<glm::vec2> reach(stations.size());  // x: the left edge, y: the right edge
        for (size_t i = 0; i < stations.size(); ++i) {
            const float full = 0.5f * stations[i].width + 1.0f;
            reach[i] = glm::vec2(full);
            if (i == 0 || i + 1 == stations.size()) {
                continue;
            }
            const glm::vec2 before = stations[i].position - stations[i - 1].position;
            const glm::vec2 after = stations[i + 1].position - stations[i].position;
            if (glm::length(before) < 1e-6f || glm::length(after) < 1e-6f) {
                continue;
            }
            const float turn = std::acos(std::clamp(glm::dot(glm::normalize(before), glm::normalize(after)), -1.0f, 1.0f));
            const float radius = 0.5f * (glm::length(before) + glm::length(after)) / std::max(turn, 1e-4f);
            const float inner = std::min(full, std::max(0.9f * radius, 0.25f));
            if (glm::dot(after, glm::vec2(-before.y, before.x)) > 0.0f) {
                reach[i].x = inner;  // it turns to its left
            } else {
                reach[i].y = inner;
            }
        }
        // The edges' points at the stations; an edge never goes back against the way the river runs (on the inside of
        // a bend its points are held where they were until the axis has moved on past them).
        std::vector<glm::vec2> left_edge(stations.size());
        std::vector<glm::vec2> right_edge(stations.size());
        for (size_t i = 0; i < stations.size(); ++i) {
            left_edge[i] = stations[i].position + left[i] * reach[i].x;
            right_edge[i] = stations[i].position - left[i] * reach[i].y;
            if (i > 0) {
                const glm::vec2 way = stations[i].position - stations[i - 1].position;
                for (std::vector<glm::vec2>* side : {&left_edge, &right_edge}) {
                    if (glm::dot((*side)[i] - (*side)[i - 1], way) < 0.0f) {
                        (*side)[i] = (*side)[i - 1];
                    }
                }
            }
        }
        for (size_t i = 0; i + 1 < stations.size(); ++i) {
            const float a0 = along[i];
            const float a1 = along[i + 1];
            if (a1 <= a0) {
                continue;
            }
            // An edge's point at meters along the axis.
            const auto edge = [&](float at, float side) {
                const float t = std::clamp((at - a0) / (a1 - a0), 0.0f, 1.0f);
                RibbonPoint point;
                point.half = 0.5f * glm::mix(stations[i].width, stations[i + 1].width, t);
                point.left = glm::mix(left[i], left[i + 1], t);
                point.position = side > 0.0f ? glm::mix(left_edge[i], left_edge[i + 1], t) : glm::mix(right_edge[i], right_edge[i + 1], t);
                point.level = glm::mix(stations[i].level, stations[i + 1].level, t);
                point.across = side;
                return point;
            };
            float l0 = std::clamp(river.start_left, a0, a1);
            float l1 = std::clamp(river.end_left, a0, a1);
            float r0 = std::clamp(river.start_right, a0, a1);
            float r1 = std::clamp(river.end_right, a0, a1);
            l1 = std::max(l1, l0);
            r1 = std::max(r1, r0);
            if (l1 <= l0 && r1 <= r0) {
                continue;
            }
            std::vector<RibbonPoint> polygon = {edge(l0, 1.0f), edge(l1, 1.0f), edge(r1, -1.0f), edge(r0, -1.0f)};
            polygon = ClipRibbon(polygon, 0, low.x, false);
            polygon = ClipRibbon(polygon, 0, high.x, true);
            polygon = ClipRibbon(polygon, 1, low.y, false);
            polygon = ClipRibbon(polygon, 1, high.y, true);
            if (polygon.size() < 3) {
                continue;
            }
            const std::uint32_t first = static_cast<std::uint32_t>(mesh.vertices.size());
            for (const RibbonPoint& point : polygon) {
                MeshVertex vertex;
                vertex.position = {point.position.x - corner.x, point.level, point.position.y - corner.y};
                vertex.normal = {point.left.x * point.across, 0.0f, point.left.y * point.across};
                vertex.uv = {vertex.position.x, vertex.position.z};
                vertex.uv1 = {point.half, 0.0f};
                mesh.vertices.push_back(vertex);
            }
            // A fan, counter-clockwise seen from above (+Y), whichever way the river runs.
            const glm::vec2 e1 = polygon[1].position - polygon[0].position;
            const glm::vec2 e2 = polygon[2].position - polygon[0].position;
            const bool clockwise = e1.x * e2.y - e1.y * e2.x > 0.0f;  // x right, z down the map: positive is clockwise from above
            for (size_t k = 1; k + 1 < polygon.size(); ++k) {
                const std::uint32_t b = first + static_cast<std::uint32_t>(k);
                const std::uint32_t c = first + static_cast<std::uint32_t>(k + 1);
                for (const std::uint32_t vertex : clockwise ? std::initializer_list<std::uint32_t>{first, c, b} : std::initializer_list<std::uint32_t>{first, b, c}) {
                    mesh.indices.push_back(vertex);
                }
            }
        }
    }
    return mesh;
}

WaterSurface UploadLakeMesh(Renderer& renderer, const LakeMesh& mesh, double level, const glm::dvec3& corner) {
    WaterSurface surface;
    surface.mesh = renderer.CreateMesh(mesh.vertices.data(), static_cast<int>(mesh.vertices.size()), mesh.indices.data(),
                                       static_cast<int>(mesh.indices.size()));
    surface.level = level;
    surface.origin = glm::dvec3(corner.x, level, corner.z);
    return surface;
}

} // namespace

std::vector<WaterSurface> CreateLakeSurfaces(Renderer& renderer, const TerrainMaps& maps, const glm::dvec3& terrain_origin,
                                             int square_points) {
    if (square_points < 1) {
        FatalError("CreateLakeSurfaces: square_points must be at least 1");
    }
    std::vector<WaterSurface> surfaces;
    if (maps.water_level.empty()) {
        return surfaces;
    }
    const int columns = (maps.map_width - 1 + square_points - 1) / square_points;
    const int rows = (maps.map_depth - 1 + square_points - 1) / square_points;
    for (const LakeMesh& mesh : BuildLakeMeshes(maps, maps.rivers, 0, 0, columns, rows, square_points, 0, 0)) {
        const double level = static_cast<double>(maps.lakes[static_cast<size_t>(mesh.lake)].level) + terrain_origin.y;
        surfaces.push_back(UploadLakeMesh(renderer, mesh, level, terrain_origin));
    }
    return surfaces;
}

namespace {

struct WaterPatchData : PatchData {
    LakeMesh rivers;  // drawn first
    std::vector<LakeMesh> meshes;
};

} // namespace

struct WaterPatchSource::Impl {
    Renderer* renderer = nullptr;
    LandSource* land = nullptr;
    int square_points = 8;
    std::map<PatchCoord, std::vector<WaterSurface>> held;
};

WaterPatchSource::WaterPatchSource(Renderer& renderer, LandSource& land, int square_points) : impl_(std::make_unique<Impl>()) {
    const LandInfo& info = land.GetInfo();
    const double patch_map_points = info.grid.patch_size / static_cast<double>(info.map_spacing);
    if (square_points < 1 || std::fmod(patch_map_points, static_cast<double>(square_points)) != 0.0) {
        FatalError("WaterPatchSource: a patch must hold a whole number of squares");
    }
    impl_->renderer = &renderer;
    impl_->land = &land;
    impl_->square_points = square_points;
}

WaterPatchSource::~WaterPatchSource() {
    for (auto& [patch, surfaces] : impl_->held) {
        for (const WaterSurface& surface : surfaces) {
            impl_->renderer->DestroyMesh(surface.mesh);
        }
    }
}

std::unique_ptr<PatchData> WaterPatchSource::Load(PatchCoord patch) {
    const LandInfo& info = impl_->land->GetInfo();
    const std::shared_ptr<const LandPatch> land = impl_->land->GetPatch(patch);
    auto data = std::make_unique<WaterPatchData>();
    if (land->maps.water_level.empty()) {
        return data;
    }
    const int squares = static_cast<int>(std::lround(info.grid.patch_size / static_cast<double>(info.map_spacing))) / impl_->square_points;
    const int land_columns = (static_cast<int>(std::lround(info.size_x / info.map_spacing)) + impl_->square_points - 1) / impl_->square_points;
    const int land_rows = (static_cast<int>(std::lround(info.size_z / info.map_spacing)) + impl_->square_points - 1) / impl_->square_points;
    const int first_column = patch.x * squares;
    const int first_row = patch.z * squares;
    if (!info.rivers.empty()) {
        const glm::vec2 corner(static_cast<float>(static_cast<double>(patch.x) * info.grid.patch_size), static_cast<float>(static_cast<double>(patch.z) * info.grid.patch_size));
        data->rivers = BuildRiverMesh(info.rivers, corner, corner + glm::vec2(static_cast<float>(info.grid.patch_size)), corner);
    }
    const int end_column = std::min(first_column + squares, land_columns);
    const int end_row = std::min(first_row + squares, land_rows);
    data->meshes = BuildLakeMeshes(land->maps, info.rivers, first_column, first_row, end_column, end_row, impl_->square_points,
                                   first_column * impl_->square_points, first_row * impl_->square_points);
    // The rivers' mesh is relative to the patch's corner in meters, as the squares' corner point is.
    BuildRiverSpill(land->maps, info.rivers, first_column, first_row, end_column, end_row, impl_->square_points,
                    first_column * impl_->square_points, first_row * impl_->square_points, data->rivers);
    return data;
}

void WaterPatchSource::Attach(PatchCoord patch, std::unique_ptr<PatchData> data) {
    const LandInfo& info = impl_->land->GetInfo();
    const glm::dvec3 corner = info.world_origin + glm::dvec3(static_cast<double>(patch.x) * info.grid.patch_size, 0.0,
                                                             static_cast<double>(patch.z) * info.grid.patch_size);
    std::vector<WaterSurface>& surfaces = impl_->held[patch];
    const LakeMesh& rivers = static_cast<WaterPatchData&>(*data).rivers;
    if (!rivers.indices.empty()) {
        WaterSurface surface = UploadLakeMesh(*impl_->renderer, rivers, info.world_origin.y, corner);
        surfaces.push_back(surface);
    }
    for (const LakeMesh& mesh : static_cast<WaterPatchData&>(*data).meshes) {
        const double level = static_cast<double>(info.lakes[static_cast<size_t>(mesh.lake)].level) + info.world_origin.y;
        surfaces.push_back(UploadLakeMesh(*impl_->renderer, mesh, level, corner));
    }
}

void WaterPatchSource::Detach(PatchCoord patch) {
    const auto found = impl_->held.find(patch);
    if (found == impl_->held.end()) {
        return;
    }
    for (const WaterSurface& surface : found->second) {
        impl_->renderer->DestroyMesh(surface.mesh);
    }
    impl_->held.erase(found);
}

void WaterPatchSource::Draw(Renderer& renderer, const WaterMaterial& material) const {
    for (const auto& [patch, surfaces] : impl_->held) {
        for (const WaterSurface& surface : surfaces) {
            renderer.DrawWater(surface.mesh, surface.origin, glm::mat4(1.0f), material);
        }
    }
}

int WaterPatchSource::GetSurfaceCount() const {
    int count = 0;
    for (const auto& [patch, surfaces] : impl_->held) {
        count += static_cast<int>(surfaces.size());
    }
    return count;
}

namespace {

// One named setting of the water's look: where its numbers are.
struct WaterSetting {
    const char* name;
    int count;
    float* values;
};

std::vector<WaterSetting> ListWaterSettings(WaterMaterial& material) {
    return {{"absorption", 3, &material.absorption.x},    {"scattering", 1, &material.scattering},
            {"color", 4, &material.color.r},              {"roughness", 1, &material.roughness},
            {"wave_size", 1, &material.wave_size},        {"wave_strength", 1, &material.wave_strength},
            {"refraction", 1, &material.refraction},      {"shore_fade", 1, &material.shore_fade},
            {"reflection", 1, &material.reflection},      {"far_color", 4, &material.far_color.r},
            {"far_distance", 1, &material.far_distance}};
}

} // namespace

bool SetWaterMaterialSetting(WaterMaterial& material, const std::string& name, const std::vector<std::string>& values) {
    if (name == "far_waves_as_roughness") {
        if (values.size() != 1 || (values[0] != "0" && values[0] != "1")) {
            return false;
        }
        material.far_waves_as_roughness = values[0] == "1";
        return true;
    }
    for (const WaterSetting& setting : ListWaterSettings(material)) {
        if (name != setting.name) {
            continue;
        }
        if (values.size() != static_cast<size_t>(setting.count)) {
            return false;
        }
        float numbers[4] = {};
        for (size_t i = 0; i < values.size(); ++i) {
            char* end = nullptr;
            numbers[i] = std::strtof(values[i].c_str(), &end);
            if (values[i].empty() || *end != '\0' || !std::isfinite(numbers[i])) {
                return false;
            }
        }
        for (size_t i = 0; i < values.size(); ++i) {
            setting.values[i] = numbers[i];
        }
        return true;
    }
    return false;
}

std::vector<std::pair<std::string, std::string>> GetWaterMaterialSettings(const WaterMaterial& material) {
    WaterMaterial copy = material;
    std::vector<std::pair<std::string, std::string>> settings;
    for (const WaterSetting& setting : ListWaterSettings(copy)) {
        std::string text;
        for (int i = 0; i < setting.count; ++i) {
            char number[40];
            std::snprintf(number, sizeof(number), "%s%.9g", i > 0 ? " " : "", static_cast<double>(setting.values[i]));
            text += number;
        }
        settings.emplace_back(setting.name, text);
    }
    settings.emplace_back("far_waves_as_roughness", copy.far_waves_as_roughness ? "1" : "0");
    return settings;
}

} // namespace poligon
