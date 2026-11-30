#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "poligon/core/math.h"

namespace poligon {

// Navigation meshes: where a walker can go on a level, and the way from one place to another around what
// stands in between (the libraries Recast and Detour, zlib; this header is all of them that shows). The mesh is
// built from triangles by a tool (the editor's nav.build), kept in a file, and only read by a game.
//
//     poligon::NavMesh mesh;
//     poligon::BuildNavMesh(settings, low, high, get_triangles, mesh, error);
//     std::vector<glm::dvec3> corners;
//     if (mesh.FindPath(from, to, corners)) ...   // the corners after `from`, the last one at `to`
//
// The same triangles give the same mesh, and the same mesh the same ways: navigation is repeatable.

// Who walks: what it fits through and steps over.
struct NavMeshSettings {
    float agent_radius = 0.4f;
    float agent_height = 1.8f;
    float agent_climb = 0.4f;          // the highest step
    float agent_slope_degrees = 45.0f;  // the steepest ground
    // The grid the world is measured with: meters across, and up.
    float cell_size = 0.25f;
    float cell_height = 0.15f;
};

class NavMesh {
public:
    NavMesh();
    ~NavMesh();
    NavMesh(NavMesh&& other) noexcept;
    NavMesh& operator=(NavMesh&& other) noexcept;
    NavMesh(const NavMesh&) = delete;
    NavMesh& operator=(const NavMesh&) = delete;

    bool IsEmpty() const;
    // The way from one place to another, both within `reach` meters of the mesh: its corners, the start left
    // out. False when there is none, or a part of the way is missing (the corners then lead as near as they can).
    bool FindPath(const glm::dvec3& from, const glm::dvec3& to, std::vector<glm::dvec3>& corners, float reach = 2.0f) const;
    // The nearest place on the mesh within `reach` meters; false when there is none.
    bool FindNearest(const glm::dvec3& place, float reach, glm::dvec3& nearest) const;
    // Its triangles, three places each, for drawing it.
    std::vector<glm::dvec3> GetTriangles() const;
    int GetPolygonCount() const;

    std::vector<std::uint8_t> Save() const;
    bool Load(const std::uint8_t* data, size_t size, std::string& error);

private:
    friend bool BuildNavMesh(const NavMeshSettings& settings, const glm::dvec3& low, const glm::dvec3& high,
                             const std::function<void(const glm::dvec3& low, const glm::dvec3& high, std::vector<glm::dvec3>& triangles)>& get_triangles,
                             NavMesh& mesh, std::string& error);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Builds the mesh over the box from `low` to `high`, tile by tile: `get_triangles` gives the triangles that
// touch a box (three places each, in any order; counterclockwise seen from above is ground). An error for
// settings that make no mesh, or a world of more than about 4 km at the settings' cell size.
bool BuildNavMesh(const NavMeshSettings& settings, const glm::dvec3& low, const glm::dvec3& high,
                  const std::function<void(const glm::dvec3& low, const glm::dvec3& high, std::vector<glm::dvec3>& triangles)>& get_triangles, NavMesh& mesh,
                  std::string& error);

bool SaveNavMesh(const std::string& path, const NavMesh& mesh);
bool LoadNavMesh(const std::string& path, NavMesh& mesh, std::string& error);

} // namespace poligon
