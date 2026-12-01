// Small pictures for the file browser.
#include "thumbnails.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "poligon/assets/assets.h"
#include "poligon/core/image.h"
#include "poligon/ecs/ecs.h"

namespace poligon {

namespace {

constexpr int kSize = 96;

// The image made to fit kSize by averaging blocks of its pixels.
Image Shrink(const Image& image) {
    const int step = std::max(1, (std::max(image.width, image.height) + kSize - 1) / kSize);
    Image small;
    small.width = std::max(1, image.width / step);
    small.height = std::max(1, image.height / step);
    small.pixels.resize(static_cast<size_t>(small.width * small.height) * 4);
    for (int y = 0; y < small.height; ++y) {
        for (int x = 0; x < small.width; ++x) {
            for (int channel = 0; channel < 4; ++channel) {
                int sum = 0;
                int count = 0;
                for (int dy = 0; dy < step && y * step + dy < image.height; ++dy) {
                    for (int dx = 0; dx < step && x * step + dx < image.width; ++dx) {
                        sum += image.pixels[static_cast<size_t>((y * step + dy) * image.width + x * step + dx) * 4 + static_cast<size_t>(channel)];
                        ++count;
                    }
                }
                // Opaque: an alpha that is a mask would hide what the picture shows.
                small.pixels[static_cast<size_t>(y * small.width + x) * 4 + static_cast<size_t>(channel)] =
                    channel == 3 ? std::uint8_t{255} : static_cast<std::uint8_t>(sum / std::max(1, count));
            }
        }
    }
    return small;
}

} // namespace

Thumbnails::Thumbnails(Renderer& renderer, AssetLibrary* assets, PrefabSource prefabs, MaterialSource materials,
                       std::function<void(Scene&)> register_components)
    : renderer_(renderer), assets_(assets), prefabs_(std::move(prefabs)), materials_(std::move(materials)), register_components_(std::move(register_components)) {}

TextureHandle Thumbnails::Get(const std::string& kind, const std::string& name) {
    const std::string key = kind + " " + name;
    const auto found = made_.find(key);
    if (found != made_.end()) {
        return found->second;
    }
    const std::pair<std::string, std::string> asked(kind, name);
    if (std::find(asked_.begin(), asked_.end(), asked) == asked_.end()) {
        asked_.push_back(asked);
    }
    return TextureHandle{};
}

void Thumbnails::Update() {
    if (asked_.empty()) {
        return;
    }
    const auto [kind, name] = asked_.front();
    asked_.pop_front();
    TextureHandle texture;
    if (!Make(kind, name, texture)) {
        texture = TextureHandle{};
    }
    TextureHandle& kept = made_[kind + " " + name];
    if (kept.id != 0) {
        renderer_.DestroyTexture(kept);  // the one it takes the place of
    }
    kept = texture;
}

void Thumbnails::Renew(const std::string& kind, const std::string& name) {
    const std::pair<std::string, std::string> asked(kind, name);
    if (made_.count(kind + " " + name) != 0 && std::find(asked_.begin(), asked_.end(), asked) == asked_.end()) {
        asked_.push_back(asked);
    }
}

void Thumbnails::Clear() {
    for (const auto& [key, texture] : made_) {
        if (texture.id != 0) {
            renderer_.DestroyTexture(texture);
        }
    }
    made_.clear();
    asked_.clear();
}

bool Thumbnails::Make(const std::string& kind, const std::string& name, TextureHandle& texture) {
    Image picture;
    if (kind == "image") {
        std::string error;
        Image image;
        if (!LoadImageFromFile(name.c_str(), image, error) || image.width <= 0) {
            return false;
        }
        picture = Shrink(image);
    } else if (!Draw(kind, name, kind == "material_large" ? 256 : kSize, picture)) {
        return false;
    }
    texture = renderer_.CreateTexture(picture, TextureOptions{});
    return true;
}

bool Thumbnails::Draw(const std::string& kind, const std::string& name, int size, Image& picture) {
    flecs::world world;
    RegisterEngineTypes(world);
    SceneServices services;
    services.renderer = &renderer_;
    services.assets = assets_;
    Scene scene(world, services);
    scene.SetPrefabSource(prefabs_);
    scene.SetMaterialSource(materials_);
    if (register_components_) {
        register_components_(scene);
    }
    std::string error;
    if (kind == "prefab") {
        if (!scene.Spawn(name, Transform(), error)) {
            return false;
        }
    } else if (kind == "material" || kind == "material_large") {
        scene.CreateEntity().set<ShapeRenderer>({BasicShape::Sphere, Color{1.0f, 1.0f, 1.0f, 1.0f}, true}).set<MaterialOverride>({scene.GetAssetRef(name), {}, {}, {}, {}, {}, {}, {}});
    } else {
        scene.CreateEntity().set<ModelRenderer>({scene.GetAssetRef(name)});
    }
    world.progress(1.0e-6f);  // the scene's own systems only: where everything is

    // The box around all that is drawn.
    glm::vec3 low(std::numeric_limits<float>::max());
    glm::vec3 high(-std::numeric_limits<float>::max());
    const auto add = [&](const WorldTransform& place, const glm::vec3& box_low, const glm::vec3& box_high) {
        for (int corner = 0; corner < 8; ++corner) {
            const glm::vec3 local((corner & 1) ? box_high.x : box_low.x, (corner & 2) ? box_high.y : box_low.y, (corner & 4) ? box_high.z : box_low.z);
            const glm::vec3 at = glm::vec3(place.position) + place.rotation * (place.scale * local);
            low = glm::min(low, at);
            high = glm::max(high, at);
        }
    };
    world.each([&](flecs::entity entity, const WorldTransform& place) {
        if (entity.has<ModelRenderer>()) {
            if (const LoadedModel* model = scene.GetModel(entity)) {
                add(place, model->model.bounds_min, model->model.bounds_max);
            }
        } else if (entity.has<ShapeRenderer>()) {
            add(place, glm::vec3(-0.5f), glm::vec3(0.5f));
        }
    });
    if (low.x > high.x) {
        return false;  // nothing to see
    }
    const glm::vec3 middle = 0.5f * (low + high);
    const float radius = std::max(0.01f, 0.5f * glm::length(high - low));
    Camera camera;
    camera.vertical_fov_degrees = 30.0f;
    const float distance = radius / std::sin(glm::radians(15.0f));
    camera.position = glm::dvec3(middle + glm::normalize(glm::vec3(0.7f, 0.5f, 1.0f)) * distance);
    camera.target = glm::dvec3(middle);
    camera.near_plane = std::max(0.001f, (distance - radius) * 0.5f);
    camera.far_plane = distance + 2.0f * radius;
    if (target_.id == 0) {
        target_ = renderer_.CreateRenderTarget(size, size);
    }
    renderer_.ResizeRenderTarget(target_, size, size);
    scene.LoadMaterials();
    if (kind == "material" || kind == "material_large") {
        const auto wrong = scene.GetMaterialErrors().find(name);
        material_errors_[name] = wrong != scene.GetMaterialErrors().end() ? wrong->second : std::string();
    }
    DirectionalLight light;
    light.direction = {-0.4f, -0.8f, -0.6f};
    Environment environment;
    environment.shadows = false;
    const PostSettings kept = renderer_.GetPostSettings();
    PostSettings post;
    post.auto_exposure = false;
    post.temporal_aa = false;
    renderer_.SetPostSettings(post);
    renderer_.BeginFrame(camera, light, environment, target_);
    scene.Draw(renderer_);
    renderer_.EndFrame();
    renderer_.SetPostSettings(kept);
    renderer_.CaptureRenderTarget(target_, picture);
    return true;
}

} // namespace poligon
