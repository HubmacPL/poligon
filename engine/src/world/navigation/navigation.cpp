// Navigation meshes on Recast (building) and Detour (asking). Their types stay in this file.
#include "poligon/world/navigation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>

namespace poligon {

namespace {

constexpr char kMagic[8] = {'P', 'O', 'L', 'I', 'N', 'A', 'V', '1'};
constexpr int kTileCells = 192;
constexpr int kMaxCorners = 256;
constexpr int kMaxPolygons = 1024;
constexpr unsigned short kWalk = 1;

struct Tile {
    int x = 0;
    int z = 0;
    std::vector<std::uint8_t> data;
};

template <typename T, void (*Free)(T*)>
struct Freed {
    T* pointer = nullptr;
    ~Freed() { Free(pointer); }
};

// One tile, or no data when nothing in it can be walked on.
bool BuildTile(const NavMeshSettings& settings, const glm::dvec3& origin, const glm::vec3& low, const glm::vec3& high, int tile_x, int tile_z,
               const std::vector<glm::dvec3>& triangles, std::vector<std::uint8_t>& data, std::string& error) {
    data.clear();
    const int triangle_count = static_cast<int>(triangles.size() / 3);
    if (triangle_count == 0) {
        return true;
    }
    rcConfig config{};
    config.cs = settings.cell_size;
    config.ch = settings.cell_height;
    config.walkableSlopeAngle = settings.agent_slope_degrees;
    config.walkableHeight = static_cast<int>(std::ceil(settings.agent_height / config.ch));
    config.walkableClimb = static_cast<int>(std::floor(settings.agent_climb / config.ch));
    config.walkableRadius = static_cast<int>(std::ceil(settings.agent_radius / config.cs));
    config.maxEdgeLen = static_cast<int>(12.0f / config.cs);
    config.maxSimplificationError = 1.3f;
    config.minRegionArea = 8 * 8;
    config.mergeRegionArea = 20 * 20;
    config.maxVertsPerPoly = DT_VERTS_PER_POLYGON;
    config.tileSize = kTileCells;
    config.borderSize = config.walkableRadius + 3;
    config.width = config.tileSize + config.borderSize * 2;
    config.height = config.tileSize + config.borderSize * 2;
    config.detailSampleDist = 6.0f * config.cs;
    config.detailSampleMaxError = config.ch;
    const float border = static_cast<float>(config.borderSize) * config.cs;
    config.bmin[0] = low.x - border;
    config.bmin[1] = low.y;
    config.bmin[2] = low.z - border;
    config.bmax[0] = high.x + border;
    config.bmax[1] = high.y;
    config.bmax[2] = high.z + border;

    std::vector<float> vertices(static_cast<size_t>(triangle_count) * 9);
    std::vector<int> indices(static_cast<size_t>(triangle_count) * 3);
    for (size_t i = 0; i < indices.size(); ++i) {
        const glm::vec3 place(triangles[i] - origin);
        vertices[i * 3] = place.x;
        vertices[i * 3 + 1] = place.y;
        vertices[i * 3 + 2] = place.z;
        indices[i] = static_cast<int>(i);
    }
    rcContext context(false);
    Freed<rcHeightfield, rcFreeHeightField> solid{rcAllocHeightfield()};
    if (solid.pointer == nullptr || !rcCreateHeightfield(&context, *solid.pointer, config.width, config.height, config.bmin, config.bmax, config.cs, config.ch)) {
        error = "no memory for a tile of the navigation mesh";
        return false;
    }
    std::vector<unsigned char> areas(static_cast<size_t>(triangle_count), RC_NULL_AREA);
    rcMarkWalkableTriangles(&context, config.walkableSlopeAngle, vertices.data(), triangle_count * 3, indices.data(), triangle_count, areas.data());
    if (!rcRasterizeTriangles(&context, vertices.data(), triangle_count * 3, indices.data(), areas.data(), triangle_count, *solid.pointer, config.walkableClimb)) {
        error = "no memory for a tile of the navigation mesh";
        return false;
    }
    rcFilterLowHangingWalkableObstacles(&context, config.walkableClimb, *solid.pointer);
    rcFilterLedgeSpans(&context, config.walkableHeight, config.walkableClimb, *solid.pointer);
    rcFilterWalkableLowHeightSpans(&context, config.walkableHeight, *solid.pointer);
    Freed<rcCompactHeightfield, rcFreeCompactHeightfield> compact{rcAllocCompactHeightfield()};
    Freed<rcContourSet, rcFreeContourSet> contours{rcAllocContourSet()};
    Freed<rcPolyMesh, rcFreePolyMesh> mesh{rcAllocPolyMesh()};
    Freed<rcPolyMeshDetail, rcFreePolyMeshDetail> detail{rcAllocPolyMeshDetail()};
    if (!rcBuildCompactHeightfield(&context, config.walkableHeight, config.walkableClimb, *solid.pointer, *compact.pointer) ||
        !rcErodeWalkableArea(&context, config.walkableRadius, *compact.pointer) || !rcBuildDistanceField(&context, *compact.pointer) ||
        !rcBuildRegions(&context, *compact.pointer, config.borderSize, config.minRegionArea, config.mergeRegionArea) ||
        !rcBuildContours(&context, *compact.pointer, config.maxSimplificationError, config.maxEdgeLen, *contours.pointer) ||
        !rcBuildPolyMesh(&context, *contours.pointer, config.maxVertsPerPoly, *mesh.pointer) ||
        !rcBuildPolyMeshDetail(&context, *mesh.pointer, *compact.pointer, config.detailSampleDist, config.detailSampleMaxError, *detail.pointer)) {
        error = "a tile of the navigation mesh could not be built";
        return false;
    }
    if (mesh.pointer->npolys == 0) {
        return true;
    }
    for (int i = 0; i < mesh.pointer->npolys; ++i) {
        mesh.pointer->flags[i] = mesh.pointer->areas[i] == RC_WALKABLE_AREA ? kWalk : 0;
    }
    dtNavMeshCreateParams params{};
    params.verts = mesh.pointer->verts;
    params.vertCount = mesh.pointer->nverts;
    params.polys = mesh.pointer->polys;
    params.polyAreas = mesh.pointer->areas;
    params.polyFlags = mesh.pointer->flags;
    params.polyCount = mesh.pointer->npolys;
    params.nvp = mesh.pointer->nvp;
    params.detailMeshes = detail.pointer->meshes;
    params.detailVerts = detail.pointer->verts;
    params.detailVertsCount = detail.pointer->nverts;
    params.detailTris = detail.pointer->tris;
    params.detailTriCount = detail.pointer->ntris;
    params.walkableHeight = settings.agent_height;
    params.walkableRadius = settings.agent_radius;
    params.walkableClimb = settings.agent_climb;
    params.tileX = tile_x;
    params.tileY = tile_z;
    std::memcpy(params.bmin, mesh.pointer->bmin, sizeof(params.bmin));
    std::memcpy(params.bmax, mesh.pointer->bmax, sizeof(params.bmax));
    params.cs = config.cs;
    params.ch = config.ch;
    params.buildBvTree = true;
    unsigned char* made = nullptr;
    int size = 0;
    if (!dtCreateNavMeshData(&params, &made, &size)) {
        error = "a tile of the navigation mesh has too many polygons";
        return false;
    }
    data.assign(made, made + size);
    dtFree(made);
    return true;
}

} // namespace

struct NavMesh::Impl {
    glm::dvec3 origin{0.0};
    dtNavMeshParams params{};
    std::vector<Tile> tiles;  // as built: Detour changes its own copies
    dtNavMesh* mesh = nullptr;
    dtNavMeshQuery* query = nullptr;

    ~Impl() { Free(); }

    void Free() {
        dtFreeNavMeshQuery(query);
        dtFreeNavMesh(mesh);
        query = nullptr;
        mesh = nullptr;
    }

    bool MakeMesh(std::string& error) {
        Free();
        mesh = dtAllocNavMesh();
        query = dtAllocNavMeshQuery();
        if (mesh == nullptr || query == nullptr || dtStatusFailed(mesh->init(&params))) {
            error = "the navigation mesh does not fit";
            Free();
            return false;
        }
        for (const Tile& tile : tiles) {
            unsigned char* copy = static_cast<unsigned char*>(dtAlloc(tile.data.size(), DT_ALLOC_PERM));
            if (copy == nullptr) {
                error = "no memory for the navigation mesh";
                Free();
                return false;
            }
            std::memcpy(copy, tile.data.data(), tile.data.size());
            if (dtStatusFailed(mesh->addTile(copy, static_cast<int>(tile.data.size()), DT_TILE_FREE_DATA, 0, nullptr))) {
                dtFree(copy);
                error = "a tile of the navigation mesh does not read";
                Free();
                return false;
            }
        }
        if (dtStatusFailed(query->init(mesh, 2048))) {
            error = "no memory for the navigation mesh";
            Free();
            return false;
        }
        return true;
    }
};

NavMesh::NavMesh() : impl_(std::make_unique<Impl>()) {}
NavMesh::~NavMesh() = default;
NavMesh::NavMesh(NavMesh&& other) noexcept = default;
NavMesh& NavMesh::operator=(NavMesh&& other) noexcept = default;

bool NavMesh::IsEmpty() const {
    return impl_->mesh == nullptr || impl_->tiles.empty();
}

bool NavMesh::FindNearest(const glm::dvec3& place, float reach, glm::dvec3& nearest) const {
    if (IsEmpty()) {
        return false;
    }
    const glm::vec3 local(place - impl_->origin);
    const float half[3] = {reach, reach, reach};
    dtQueryFilter filter;
    dtPolyRef polygon = 0;
    float point[3] = {};
    if (dtStatusFailed(impl_->query->findNearestPoly(&local.x, half, &filter, &polygon, point)) || polygon == 0) {
        return false;
    }
    nearest = impl_->origin + glm::dvec3(static_cast<double>(point[0]), static_cast<double>(point[1]), static_cast<double>(point[2]));
    return true;
}

bool NavMesh::FindPath(const glm::dvec3& from, const glm::dvec3& to, std::vector<glm::dvec3>& corners, float reach) const {
    corners.clear();
    if (IsEmpty()) {
        return false;
    }
    const glm::vec3 start(from - impl_->origin);
    const glm::vec3 end(to - impl_->origin);
    const float half[3] = {reach, reach, reach};
    dtQueryFilter filter;
    dtPolyRef start_polygon = 0;
    dtPolyRef end_polygon = 0;
    float start_point[3] = {};
    float end_point[3] = {};
    if (dtStatusFailed(impl_->query->findNearestPoly(&start.x, half, &filter, &start_polygon, start_point)) || start_polygon == 0 ||
        dtStatusFailed(impl_->query->findNearestPoly(&end.x, half, &filter, &end_polygon, end_point)) || end_polygon == 0) {
        return false;
    }
    dtPolyRef polygons[kMaxPolygons];
    int polygon_count = 0;
    const dtStatus status = impl_->query->findPath(start_polygon, end_polygon, start_point, end_point, &filter, polygons, &polygon_count, kMaxPolygons);
    if (dtStatusFailed(status) || polygon_count == 0) {
        return false;
    }
    float last[3] = {end_point[0], end_point[1], end_point[2]};
    const bool whole = polygons[polygon_count - 1] == end_polygon;
    if (!whole) {
        bool over = false;
        impl_->query->closestPointOnPoly(polygons[polygon_count - 1], end_point, last, &over);
    }
    std::vector<float> straight(kMaxCorners * 3);
    int corner_count = 0;
    impl_->query->findStraightPath(start_point, last, polygons, polygon_count, straight.data(), nullptr, nullptr, &corner_count, kMaxCorners);
    for (int i = 1; i < corner_count; ++i) {
        const float* corner = &straight[static_cast<size_t>(i) * 3];
        corners.push_back(impl_->origin + glm::dvec3(static_cast<double>(corner[0]), static_cast<double>(corner[1]), static_cast<double>(corner[2])));
    }
    return whole;
}

std::vector<glm::dvec3> NavMesh::GetTriangles() const {
    std::vector<glm::dvec3> triangles;
    if (IsEmpty()) {
        return triangles;
    }
    const dtNavMesh* mesh = impl_->mesh;
    for (int i = 0; i < mesh->getMaxTiles(); ++i) {
        const dtMeshTile* tile = mesh->getTile(i);
        if (tile == nullptr || tile->header == nullptr) {
            continue;
        }
        for (int k = 0; k < tile->header->polyCount; ++k) {
            const dtPoly& polygon = tile->polys[k];
            if (polygon.getType() == DT_POLYTYPE_OFFMESH_CONNECTION) {
                continue;
            }
            const dtPolyDetail& detail = tile->detailMeshes[k];
            for (int t = 0; t < detail.triCount; ++t) {
                const unsigned char* corners = &tile->detailTris[(detail.triBase + static_cast<unsigned int>(t)) * 4];
                for (int c = 0; c < 3; ++c) {
                    const float* point = corners[c] < polygon.vertCount
                                             ? &tile->verts[polygon.verts[corners[c]] * 3]
                                             : &tile->detailVerts[(detail.vertBase + static_cast<unsigned int>(corners[c]) - polygon.vertCount) * 3];
                    triangles.push_back(impl_->origin + glm::dvec3(static_cast<double>(point[0]), static_cast<double>(point[1]), static_cast<double>(point[2])));
                }
            }
        }
    }
    return triangles;
}

int NavMesh::GetPolygonCount() const {
    int count = 0;
    if (!IsEmpty()) {
        const dtNavMesh* mesh = impl_->mesh;
        for (int i = 0; i < mesh->getMaxTiles(); ++i) {
            const dtMeshTile* tile = mesh->getTile(i);
            count += tile != nullptr && tile->header != nullptr ? tile->header->polyCount : 0;
        }
    }
    return count;
}

std::vector<std::uint8_t> NavMesh::Save() const {
    std::vector<std::uint8_t> bytes;
    const auto put = [&bytes](const void* data, size_t size) {
        const std::uint8_t* from = static_cast<const std::uint8_t*>(data);
        bytes.insert(bytes.end(), from, from + size);
    };
    put(kMagic, sizeof(kMagic));
    put(&impl_->origin, sizeof(impl_->origin));
    put(&impl_->params, sizeof(impl_->params));
    const std::uint32_t count = static_cast<std::uint32_t>(impl_->tiles.size());
    put(&count, sizeof(count));
    for (const Tile& tile : impl_->tiles) {
        const std::uint32_t size = static_cast<std::uint32_t>(tile.data.size());
        put(&size, sizeof(size));
        put(tile.data.data(), tile.data.size());
    }
    return bytes;
}

bool NavMesh::Load(const std::uint8_t* data, size_t size, std::string& error) {
    size_t at = 0;
    const auto take = [&](void* into, size_t count) {
        if (at + count > size) {
            return false;
        }
        std::memcpy(into, data + at, count);
        at += count;
        return true;
    };
    char magic[8] = {};
    std::uint32_t count = 0;
    impl_->tiles.clear();
    if (!take(magic, sizeof(magic)) || std::memcmp(magic, kMagic, sizeof(magic)) != 0 || !take(&impl_->origin, sizeof(impl_->origin)) ||
        !take(&impl_->params, sizeof(impl_->params)) || !take(&count, sizeof(count))) {
        error = "it is no navigation mesh";
        return false;
    }
    if (count == 0) {
        impl_->Free();
        return true;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t bytes = 0;
        if (!take(&bytes, sizeof(bytes)) || at + bytes > size) {
            error = "the navigation mesh is cut short";
            impl_->tiles.clear();
            return false;
        }
        Tile tile;
        tile.data.assign(data + at, data + at + bytes);
        at += bytes;
        impl_->tiles.push_back(std::move(tile));
    }
    return impl_->MakeMesh(error);
}

bool BuildNavMesh(const NavMeshSettings& settings, const glm::dvec3& low, const glm::dvec3& high,
                  const std::function<void(const glm::dvec3& low, const glm::dvec3& high, std::vector<glm::dvec3>& triangles)>& get_triangles, NavMesh& mesh,
                  std::string& error) {
    if (!(settings.cell_size >= 0.05f) || !(settings.cell_height >= 0.02f) || !(settings.agent_height > 0.1f) || !(settings.agent_radius >= 0.0f) ||
        !(settings.agent_climb >= 0.0f) || !(settings.agent_slope_degrees > 0.0f && settings.agent_slope_degrees < 90.0f)) {
        error = "settings no navigation mesh can be made of";
        return false;
    }
    if (!(high.x > low.x) || !(high.z > low.z) || !(high.y >= low.y)) {
        error = "there is nothing to walk on";
        return false;
    }
    const double tile_size = static_cast<double>(settings.cell_size) * kTileCells;
    const int tiles_x = static_cast<int>(std::ceil((high.x - low.x) / tile_size));
    const int tiles_z = static_cast<int>(std::ceil((high.z - low.z) / tile_size));
    if (static_cast<std::int64_t>(tiles_x) * tiles_z > 8192) {
        error = "the level is too large for a navigation mesh with such small cells (" + std::to_string(tiles_x) + " x " + std::to_string(tiles_z) + " tiles, at most 8192)";
        return false;
    }
    NavMesh made;
    NavMesh::Impl& impl = *made.impl_;
    impl.origin = low;
    impl.params.tileWidth = static_cast<float>(tile_size);
    impl.params.tileHeight = static_cast<float>(tile_size);
    impl.params.maxTiles = std::max(1, tiles_x * tiles_z);
    impl.params.maxPolys = 1 << 9;
    // Tile and polygon numbers share 22 bits.
    int tile_bits = 0;
    while ((1 << tile_bits) < impl.params.maxTiles) {
        ++tile_bits;
    }
    impl.params.maxPolys = 1 << (22 - std::min(tile_bits, 14));
    const float top = static_cast<float>(high.y - low.y) + settings.agent_height + 1.0f;
    const double border = static_cast<double>(settings.agent_radius) + 5.0 * static_cast<double>(settings.cell_size);
    for (int z = 0; z < tiles_z; ++z) {
        for (int x = 0; x < tiles_x; ++x) {
            const glm::vec3 tile_low(static_cast<float>(x * tile_size), -1.0f, static_cast<float>(z * tile_size));
            const glm::vec3 tile_high(static_cast<float>((x + 1) * tile_size), top, static_cast<float>((z + 1) * tile_size));
            std::vector<glm::dvec3> triangles;
            get_triangles(low + glm::dvec3(tile_low) - glm::dvec3(border), low + glm::dvec3(tile_high) + glm::dvec3(border), triangles);
            Tile tile;
            tile.x = x;
            tile.z = z;
            if (!BuildTile(settings, impl.origin, tile_low, tile_high, x, z, triangles, tile.data, error)) {
                return false;
            }
            if (!tile.data.empty()) {
                impl.tiles.push_back(std::move(tile));
            }
        }
    }
    if (impl.tiles.empty()) {
        error = "nothing in the level can be walked on";
        return false;
    }
    if (!impl.MakeMesh(error)) {
        return false;
    }
    mesh = std::move(made);
    return true;
}

bool SaveNavMesh(const std::string& path, const NavMesh& mesh) {
    const std::vector<std::uint8_t> bytes = mesh.Save();
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.flush();
    return static_cast<bool>(file);
}

bool LoadNavMesh(const std::string& path, NavMesh& mesh, std::string& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    std::vector<std::uint8_t> bytes(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file || !mesh.Load(bytes.data(), bytes.size(), error)) {
        error = path + ": " + (error.empty() ? "cannot read it" : error);
        return false;
    }
    return true;
}

} // namespace poligon
