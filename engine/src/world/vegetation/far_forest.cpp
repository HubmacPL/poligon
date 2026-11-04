// The far forest: strips of painted trees on patches beyond the plants' window
// (poligon/world/far_forest.h).
#include "poligon/world/far_forest.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include "poligon/core/fatal_error.h"
#include "poligon/render/shader_package.h"
#include "poligon_shaders/far_forest_material_package.h"

namespace poligon {

namespace {

// One patch's strips, as vertices relative to the patch's corner (four per strip piece:
// top left, top right, bottom right, bottom left).
struct PatchStrips {
    std::vector<MeshVertex> vertices;
};

} // namespace

struct FarForest::Impl {
    Renderer* renderer = nullptr;
    const LandInfo* info = nullptr;
    FarForestSettings settings;
    std::unique_ptr<StreamingGrid> grid;  // the land's patches, in the world (as a game's streamer has them)
    Material material;
    std::map<PatchCoord, PatchStrips> kept;
    bool updated = false;
    PatchCoord center;
    std::vector<PatchCoord> plants;  // sorted
    MeshHandle mesh;
    glm::dvec3 mesh_origin{0.0};
    FarForestStats stats;

    float Density(double x, double z) const {
        if (settings.density.IsEmpty()) {
            return 1.0f;
        }
        return glm::clamp(settings.density.GetHeight(static_cast<float>(x), static_cast<float>(z)), 0.0f, 1.0f);
    }

    // The strips of a patch whose corner lies at `corner` in map coordinates: lines at every
    // `strip_spacing` meters along x and along z from its corner edges, each cut into pieces
    // between neighboring points.
    PatchStrips MakeStrips(const glm::dvec2& corner) const {
        PatchStrips strips;
        const double spacing = settings.strip_spacing;
        const int count = static_cast<int>(std::lround(info->grid.patch_size / spacing));
        const float height = settings.strip_height;
        const float below = 1.0f + settings.sink / height;  // the picture's bottom edge stays at the ground
        for (int direction = 0; direction < 2; ++direction) {
            for (int line = 0; line < count; ++line) {
                for (int piece = 0; piece < count; ++piece) {
                    // Along x (direction 0) or along z (1), from point a to point b.
                    const double across = line * spacing;
                    const double along_a = piece * spacing;
                    const double along_b = along_a + spacing;
                    const glm::dvec2 a = corner + (direction == 0 ? glm::dvec2(along_a, across) : glm::dvec2(across, along_a));
                    const glm::dvec2 b = corner + (direction == 0 ? glm::dvec2(along_b, across) : glm::dvec2(across, along_b));
                    if (a.x > info->size_x || a.y > info->size_z || b.x > info->size_x || b.y > info->size_z) {
                        continue;
                    }
                    const float density_a = Density(a.x, a.y);
                    const float density_b = Density(b.x, b.y);
                    if (density_a <= 0.0f && density_b <= 0.0f) {
                        continue;
                    }
                    const float ground_a = info->background.GetHeight(static_cast<float>(a.x), static_cast<float>(a.y));
                    const float ground_b = info->background.GetHeight(static_cast<float>(b.x), static_cast<float>(b.y));
                    // The picture runs on along the line, so neighboring pieces join.
                    const float u_a = static_cast<float>(along_a / settings.texture_length);
                    const float u_b = static_cast<float>(along_b / settings.texture_length);
                    const glm::vec3 local_a(static_cast<float>(a.x - corner.x), 0.0f, static_cast<float>(a.y - corner.y));
                    const glm::vec3 local_b(static_cast<float>(b.x - corner.x), 0.0f, static_cast<float>(b.y - corner.y));
                    const glm::vec3 up(0.0f, 1.0f, 0.0f);
                    strips.vertices.push_back({local_a + up * (ground_a + height), up, {u_a, 0.0f}, {density_a, 0.0f}});
                    strips.vertices.push_back({local_b + up * (ground_b + height), up, {u_b, 0.0f}, {density_b, 0.0f}});
                    strips.vertices.push_back({local_b + up * (ground_b - settings.sink), up, {u_b, below}, {density_b, 0.0f}});
                    strips.vertices.push_back({local_a + up * (ground_a - settings.sink), up, {u_a, below}, {density_a, 0.0f}});
                }
            }
        }
        return strips;
    }

    void Rebuild() {
        Renderer& r = *renderer;
        if (mesh.id != 0) {
            r.DestroyMesh(mesh);
            mesh = MeshHandle{};
        }
        stats.patches = 0;
        stats.strips = 0;
        ++stats.rebuilds;
        const glm::dvec2 center_corner = grid->GetCorner(center);
        const glm::dvec2 map_offset(info->world_origin.x, info->world_origin.z);
        std::vector<MeshVertex> vertices;
        for (int z = center.z - settings.radius; z <= center.z + settings.radius; ++z) {
            for (int x = center.x - settings.radius; x <= center.x + settings.radius; ++x) {
                const PatchCoord patch{x, z};
                if (!grid->Contains(patch) || std::binary_search(plants.begin(), plants.end(), patch)) {
                    continue;
                }
                auto found = kept.find(patch);
                if (found == kept.end()) {
                    found = kept.emplace(patch, MakeStrips(grid->GetCorner(patch) - map_offset)).first;
                }
                const PatchStrips& strips = found->second;
                if (strips.vertices.empty()) {
                    continue;
                }
                const glm::vec3 shift(glm::vec2(grid->GetCorner(patch) - center_corner), 0.0f);
                const glm::vec3 offset(shift.x, 0.0f, shift.y);
                for (MeshVertex vertex : strips.vertices) {
                    vertex.position += offset;
                    vertices.push_back(vertex);
                }
                ++stats.patches;
            }
        }
        // Patches far from the window are let go.
        for (auto it = kept.begin(); it != kept.end();) {
            const int ring = StreamingGrid::GetRing(center, it->first);
            it = ring > settings.radius + 2 ? kept.erase(it) : std::next(it);
        }
        stats.strips = static_cast<int>(vertices.size() / 4);
        if (vertices.empty()) {
            return;
        }
        std::vector<std::uint32_t> indices;
        indices.reserve(vertices.size() / 4 * 6);
        for (std::uint32_t first = 0; first < vertices.size(); first += 4) {
            indices.insert(indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
        }
        mesh = r.CreateMesh(vertices.data(), static_cast<int>(vertices.size()), indices.data(), static_cast<int>(indices.size()));
        mesh_origin = glm::dvec3(center_corner.x, info->world_origin.y, center_corner.y);
    }
};

FarForest::FarForest(Renderer& renderer, const LandInfo& info, const FarForestSettings& settings) : impl_(std::make_unique<Impl>()) {
    Impl& impl = *impl_;
    impl.renderer = &renderer;
    impl.info = &info;
    impl.settings = settings;
    const double pieces = info.grid.patch_size / static_cast<double>(settings.strip_spacing);
    if (settings.strip_spacing <= 0.0f || std::abs(pieces - std::round(pieces)) > 1e-6 || settings.strip_height <= 0.0f ||
        settings.texture_length <= 0.0f || settings.radius < 1 || settings.strip_texture.id == 0 || info.background.IsEmpty()) {
        FatalError("FarForest: needs a strip texture, a strip spacing the patch size is a multiple of, a strip height, a texture "
                   "length, a radius of at least 1 and land with its background heights");
    }
    StreamingGridSettings grid = info.grid;
    grid.origin += glm::dvec2(info.world_origin.x, info.world_origin.z);
    impl.grid = std::make_unique<StreamingGrid>(grid);

    ShaderPackage package;
    std::string error;
    if (!ParseShaderPackage(kFarForestMaterialPackage, sizeof(kFarForestMaterialPackage), package, error)) {
        FatalError(("FarForest: the embedded material shader does not read: " + error).c_str());
    }
    const MaterialShaderHandle shader = renderer.CreateMaterialShader(package, error);
    if (shader.id == 0) {
        FatalError(("FarForest: " + error).c_str());
    }
    impl.material.SetShader(shader);
    impl.material.double_sided = true;
    impl.material.alpha_cutoff = settings.alpha_cutoff;
    impl.material.SetTexture("strip", settings.strip_texture);
    impl.material.SetParameter("color", glm::vec4(settings.color.r, settings.color.g, settings.color.b, settings.color.a));
    impl.material.SetParameter("fade_width", settings.fade_width);
}

FarForest::~FarForest() {
    if (impl_->mesh.id != 0) {
        impl_->renderer->DestroyMesh(impl_->mesh);
    }
}

void FarForest::Update(const glm::dvec3& camera_position, const std::vector<PatchCoord>& patches_with_plants) {
    Impl& impl = *impl_;
    std::vector<PatchCoord> plants = patches_with_plants;
    std::sort(plants.begin(), plants.end());
    const PatchCoord center = impl.grid->GetPatchAt(camera_position);
    if (impl.updated && center == impl.center && plants == impl.plants) {
        return;
    }
    impl.updated = true;
    impl.center = center;
    impl.plants = std::move(plants);
    // The rectangle around the patches with plants, for the fade.
    if (impl.plants.empty()) {
        impl.material.SetParameter("has_plants", 0.0f);
    } else {
        glm::dvec2 low(1e300);
        glm::dvec2 high(-1e300);
        for (const PatchCoord& patch : impl.plants) {
            const glm::dvec2 corner = impl.grid->GetCorner(patch);
            low = glm::min(low, corner);
            high = glm::max(high, corner + glm::dvec2(impl.info->grid.patch_size));
        }
        impl.material.SetParameter("plants", glm::vec4(glm::vec2(low), glm::vec2(high)));
        impl.material.SetParameter("has_plants", 1.0f);
    }
    impl.Rebuild();
}

void FarForest::Draw(Renderer& renderer) {
    Impl& impl = *impl_;
    if (impl.mesh.id == 0) {
        return;
    }
    const glm::mat4 identity(1.0f);
    InstanceOptions options;
    options.shadow_cascades = 0;
    renderer.DrawMeshInstances(impl.mesh, impl.material, impl.mesh_origin, &identity, 1, options);
}

Material& FarForest::GetMaterial() {
    return impl_->material;
}

FarForestStats FarForest::GetStats() const {
    return impl_->stats;
}

} // namespace poligon
