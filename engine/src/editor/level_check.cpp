// Checks a level for what looks wrong.
#include "level_check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <sstream>

#include "poligon/assets/assets.h"
#include "poligon/world/level_land.h"

namespace poligon {

namespace {

// Deeper than this, in meters, is worth telling: bodies at rest lie in each other by millimeters.
constexpr double kDepth = 0.02;

// A body as a turned box, whatever its shape (an approximation for spheres, capsules and cylinders, which
// are given the box around them only in the directions that matter).
struct Body {
    flecs::entity entity;
    std::string path;
    bool dynamic = false;
    bool is_sphere = false;
    glm::dvec3 middle{0.0};
    glm::dmat3 axes{1.0};
    glm::dvec3 half{0.0};
    float radius = 0.0f;
};

double Lowest(const Body& body) {
    if (body.is_sphere) {
        return body.middle.y - static_cast<double>(body.radius);
    }
    double reach = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        reach += std::abs(body.axes[axis].y) * body.half[axis];
    }
    return body.middle.y - reach;
}

// How deep two turned boxes are in each other (the least way to part them along the axes of both and
// those between); 0 when they are apart. Spheres go by their radius.
double Penetration(const Body& a, const Body& b) {
    const glm::dvec3 between = b.middle - a.middle;
    if (a.is_sphere && b.is_sphere) {
        return std::max(0.0, static_cast<double>(a.radius + b.radius) - glm::length(between));
    }
    if (a.is_sphere || b.is_sphere) {
        const Body& sphere = a.is_sphere ? a : b;
        const Body& box = a.is_sphere ? b : a;
        const glm::dvec3 local = glm::transpose(box.axes) * (sphere.middle - box.middle);
        const glm::dvec3 nearest = glm::clamp(local, -box.half, box.half);
        const double distance = glm::length(local - nearest);
        if (distance > 0.0) {
            return std::max(0.0, static_cast<double>(sphere.radius) - distance);
        }
        const glm::dvec3 inside = box.half - glm::abs(local);
        return static_cast<double>(sphere.radius) + std::min({inside.x, inside.y, inside.z});
    }
    double least = std::numeric_limits<double>::max();
    const auto test = [&](glm::dvec3 axis) {
        const double length = glm::length(axis);
        if (length < 1.0e-6) {
            return true;
        }
        axis /= length;
        double reach = 0.0;
        for (int i = 0; i < 3; ++i) {
            reach += std::abs(glm::dot(a.axes[i], axis)) * a.half[i] + std::abs(glm::dot(b.axes[i], axis)) * b.half[i];
        }
        const double overlap = reach - std::abs(glm::dot(between, axis));
        least = std::min(least, overlap);
        return overlap > 0.0;
    };
    for (int i = 0; i < 3; ++i) {
        if (!test(a.axes[i]) || !test(b.axes[i])) {
            return 0.0;
        }
        for (int j = 0; j < 3; ++j) {
            if (!test(glm::cross(a.axes[i], b.axes[j]))) {
                return 0.0;
            }
        }
    }
    return least;
}

// The level's blank words of a value that cannot be a number to work with.
bool IsFinite(const std::string& values) {
    std::istringstream stream(values);
    for (std::string word; stream >> word;) {
        char* end = nullptr;
        const double number = std::strtod(word.c_str(), &end);
        if (*end == '\0' && !std::isfinite(number)) {
            return false;
        }
    }
    return true;
}

std::string Meters(double value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f m", value);
    return text;
}

} // namespace

std::vector<LevelProblem> CheckLevel(EditorDocument& document, const LevelCheckContext& context) {
    std::vector<LevelProblem> problems;
    const auto add = [&](bool is_error, const char* kind, const std::string& where, const std::string& text) {
        problems.push_back({is_error, kind, where, text});
    };
    Scene& scene = document.GetScene();
    const Level& level = document.GetLevel();
    const auto missing = [](const std::set<std::string>* names, const std::string& name) { return names != nullptr && names->count(name) == 0; };

    for (const LostEntityRef& lost : scene.FindLostEntityRefs()) {
        add(true, "missing_entity", document.GetEntityPath(lost.holder),
            lost.member + (lost.text.empty() ? " points at an entity that was deleted" : " points at " + lost.text + ", which is not there"));
    }

    int cameras = 0;
    int active_cameras = 0;
    std::vector<Body> bodies;
    std::map<std::string, std::string> places;  // what stands exactly where
    const std::vector<flecs::entity> entities = scene.ListEntities(true);
    for (const flecs::entity entity : entities) {
        const std::string path = document.GetEntityPath(entity);
        const WorldTransform place = document.GetWorldTransform(entity);
        const flecs::entity parent = entity.parent();
        const bool is_child = parent && parent.has<SceneEntity>();

        for (const MissingComponent& missing_one : scene.FindMissingComponents(entity)) {
            add(true, "setup", path, missing_one.component + " needs a " + missing_one.needed + " on the same entity: it does nothing without");
        }

        // Assets.
        if (const ModelRenderer* model = entity.try_get<ModelRenderer>()) {
            const std::string name = scene.GetAssetName(model->model);
            if (name.empty()) {
                add(false, "missing_asset", path, "ModelRenderer has no model");
            } else if (missing(context.models, name)) {
                add(true, "missing_asset", path, "there is no model " + name);
            }
        }
        if (const SoundSource* sound = entity.try_get<SoundSource>()) {
            const std::string name = scene.GetAssetName(sound->sound);
            if (name.empty()) {
                add(false, "missing_asset", path, "SoundSource has no sound");
            } else if (missing(context.sounds, name)) {
                add(true, "missing_asset", path, "there is no sound " + name);
            }
        }
        if (const MaterialOverride* over = entity.try_get<MaterialOverride>()) {
            if (!entity.has<ModelRenderer>() && !entity.has<ShapeRenderer>()) {
                add(false, "setup", path, "MaterialOverride without a ModelRenderer or a ShapeRenderer: there is nothing to put it over");
            }
            for (const AssetRef one : {over->material, over->material_2, over->material_3, over->material_4}) {
                const std::string name = scene.GetAssetName(one);
                const auto wrong = scene.GetMaterialErrors().find(name);
                if (name.empty()) {
                    continue;
                }
                if (missing(context.materials, name)) {
                    add(true, "missing_asset", path, "there is no material " + name);
                } else if (wrong != scene.GetMaterialErrors().end()) {
                    add(true, "missing_asset", path, "material " + name + ": " + wrong->second);
                }
            }
        }
        if (const PathFollower* follower = entity.try_get<PathFollower>()) {
            const flecs::entity way = scene.FindEntityByPath(scene.GetAssetName(follower->path));
            if (!way || scene.GetPathPoints(way).size() < 2) {
                add(true, "setup", path, "PathFollower.path names no entity with a Path of two points or more");
            }
        }
        if (entity.has<NavAgent>() && scene.GetNavMesh() == nullptr) {
            add(false, "setup", path, "NavAgent in a level without a navigation mesh (nav.build)");
        }
        const std::string prefab = scene.GetPrefab(entity);
        if (!prefab.empty() && missing(context.prefabs, prefab)) {
            add(true, "missing_asset", path, "there is no prefab " + prefab);
        }

        // Values: not numbers, out of their ranges, scales that make nothing.
        bool finite = true;
        for (const flecs::entity_t component : scene.GetComponents()) {
            if (!entity.has(component)) {
                continue;
            }
            for (const std::string& line : scene.GetComponentLines(entity, component, false)) {
                const size_t space = line.find(' ');
                const std::string member = line.substr(0, space);
                const std::string value = space == std::string::npos ? std::string() : line.substr(space + 1);
                if (!IsFinite(value)) {
                    add(true, "bad_value", path, member + " is " + value);
                    finite = false;
                    continue;
                }
                const MemberDescription* description = scene.FindDescription(member);
                if (description != nullptr && description->minimum < description->maximum) {
                    std::istringstream stream(value);
                    for (std::string word; stream >> word;) {
                        char* end = nullptr;
                        const double number = std::strtod(word.c_str(), &end);
                        if (*end == '\0' && (number < description->minimum || number > description->maximum)) {
                            std::ostringstream range;
                            range << description->minimum << " to " << description->maximum;
                            add(false, "bad_value", path, member + " is " + value + ", out of " + range.str());
                            break;
                        }
                    }
                }
            }
        }
        if (!finite) {
            continue;  // nothing about its place can be said
        }
        const Transform& local = entity.get<Transform>();
        if (local.scale.x == 0.0f || local.scale.y == 0.0f || local.scale.z == 0.0f) {
            add(true, "bad_value", path, "its scale is 0 in a direction");
            continue;
        }
        if (std::abs(glm::length(local.rotation) - 1.0f) > 0.01f) {
            add(true, "bad_value", path, "its rotation is not a unit quaternion");
        }
        if (const Light* light = entity.try_get<Light>()) {
            if (light->kind == LightKind::Spot && light->inner_angle_degrees > light->outer_angle_degrees) {
                add(true, "bad_value", path, "the spot light's inner angle is larger than the outer");
            }
        }
        if (const CameraComponent* camera = entity.try_get<CameraComponent>()) {
            ++cameras;
            active_cameras += camera->active ? 1 : 0;
            if (camera->near_plane >= camera->far_plane) {
                add(true, "bad_value", path, "the camera's near plane is beyond its far plane");
            }
        }

        // What the scene does not do with it.
        const RigidBody* body = entity.try_get<RigidBody>();
        const Collider* collider = entity.try_get<Collider>();
        if (body != nullptr && collider == nullptr) {
            add(true, "setup", path, "RigidBody without a Collider: it gets no body");
        }
        if (collider != nullptr && body == nullptr) {
            add(false, "setup", path, "Collider without a RigidBody: nothing touches it");
        }
        if (is_child && (body != nullptr || entity.has<CharacterController>())) {
            add(true, "setup", path, "a body or character under another entity is not made: put it at the top");
        }
        if (body != nullptr && entity.has<CharacterController>()) {
            add(true, "setup", path, "RigidBody and CharacterController on one entity");
        }
        if (collider != nullptr && collider->shape == ColliderShape::Mesh && !entity.has<ModelRenderer>()) {
            add(true, "setup", path, "a Mesh collider without a model has no shape");
        }
        if (entity.has<Animator>() && !entity.has<ModelRenderer>()) {
            add(false, "setup", path, "Animator without a ModelRenderer does nothing");
        }
        if (entity.has<AttachToJoint>() && !is_child) {
            add(true, "setup", path, "AttachToJoint at the top of the level: there is no parent's model");
        }

        // Where it is.
        glm::dvec3 low;
        glm::dvec3 high;
        const bool drawn = document.GetWorldBounds(entity, low, high);
        if (context.land != nullptr) {
            const double ground = context.land->GetHeight(place.position.x, place.position.z);
            if (!is_child && high.y < ground - kDepth) {
                add(true, "underground", path, (drawn ? "all of it is under the ground, " : "it is under the ground, ") + Meters(ground - high.y) + " deep");
            } else if (entity.has<CharacterController>() && place.position.y < ground - kDepth) {
                add(true, "underground", path, "the character's feet are under the ground, " + Meters(ground - place.position.y) + " deep");
            }
        }
        if (drawn && !is_child) {
            char key[160];
            std::snprintf(key, sizeof(key), "%.4f %.4f %.4f", place.position.x, place.position.y, place.position.z);
            glm::vec3 box_low;
            glm::vec3 box_high;
            document.GetDrawnBounds(entity, box_low, box_high);
            const std::string what = std::string(key) + " " + std::to_string(box_high.x * place.scale.x) + " " + std::to_string(box_high.y * place.scale.y);
            const auto there = places.emplace(what, path);
            if (!there.second) {
                add(false, "overlap", path, "it is exactly where " + there.first->second + " is, and as large");
            }
        }
        if (body != nullptr && collider != nullptr && !is_child) {
            Body shape;
            shape.entity = entity;
            shape.path = path;
            shape.dynamic = body->kind == RigidBodyKind::Dynamic;
            shape.middle = place.position;
            shape.axes = glm::dmat3(glm::mat3_cast(place.rotation));
            const glm::vec3 scale = glm::abs(place.scale);
            const float across = std::max(scale.x, scale.z);
            switch (collider->shape) {
            case ColliderShape::Box:
                shape.half = glm::dvec3(collider->half_size * scale);
                break;
            case ColliderShape::Sphere:
                shape.is_sphere = true;
                shape.radius = collider->radius * std::max(across, scale.y);
                break;
            case ColliderShape::Capsule: {
                // A box that lies within it: what touches the box touches the capsule for certain.
                const float inner = collider->radius * across * 0.7f;
                shape.half = glm::dvec3(inner, collider->half_height * scale.y + inner, inner);
                break;
            }
            case ColliderShape::Cylinder: {
                const float inner = collider->radius * across * 0.7f;
                shape.half = glm::dvec3(inner, collider->half_height * scale.y, inner);
                break;
            }
            case ColliderShape::Mesh: {
                glm::vec3 box_low;
                glm::vec3 box_high;
                if (!document.GetDrawnBounds(entity, box_low, box_high) || !shape.dynamic) {
                    continue;  // a static mesh may be hollow: nothing is said of what is in its box
                }
                shape.half = glm::dvec3(0.5f * (box_high - box_low) * scale) * 0.7;
                shape.middle += glm::dvec3(place.rotation * (place.scale * (0.5f * (box_low + box_high))));
                break;
            }
            }
            bodies.push_back(shape);
        }
    }

    // Bodies that begin inside one another or inside the ground are thrown apart at the first tick.
    for (size_t i = 0; i < bodies.size(); ++i) {
        if (context.land != nullptr && bodies[i].dynamic) {
            const double ground = context.land->GetHeight(bodies[i].middle.x, bodies[i].middle.z);
            const double low = Lowest(bodies[i]);
            if (low < ground - kDepth && bodies[i].middle.y > ground) {
                add(false, "overlap", bodies[i].path, "the body begins " + Meters(ground - low) + " in the ground");
            }
        }
        for (size_t j = i + 1; j < bodies.size(); ++j) {
            if (!bodies[i].dynamic && !bodies[j].dynamic) {
                continue;
            }
            const double depth = Penetration(bodies[i], bodies[j]);
            if (depth > kDepth) {
                add(false, "overlap", bodies[i].path, "the body begins " + Meters(depth) + " inside " + bodies[j].path);
            }
        }
    }

    // Things put by hand.
    for (size_t i = 0; i < level.objects.size(); ++i) {
        const LevelObject& object = level.objects[i];
        const std::string where = "object " + std::to_string(i);
        if (missing(context.models, object.asset)) {
            add(true, "missing_asset", where, "there is no model " + object.asset);
        }
        if (!std::isfinite(object.position.x) || !std::isfinite(object.position.y) || !std::isfinite(object.turn_degrees) || !(object.scale > 0.0f)) {
            add(true, "bad_value", where, "its place, turn or scale is not one");
        }
    }

    // The level itself.
    std::string error;
    if (!level.render_settings.empty() && !document.GetPath().empty()) {
        std::error_code ec;
        const std::filesystem::path path = std::filesystem::path(document.GetPath()).parent_path() / level.render_settings;
        if (!std::filesystem::exists(path, ec)) {
            add(true, "missing_asset", "level", "there is no render settings file " + path.string());
        }
    }
    if (!level.world.empty()) {
        if (!CheckLevelLand(level, error)) {
            add(true, "bad_value", "level", "no land can be made of the settings: " + error);
        }
        for (const GroundLayer& layer : document.GetGroundLayers()) {
            if (missing(context.ground_textures, layer.texture)) {
                add(true, "missing_asset", "level", "there are no ground textures " + layer.texture + "_color and _normal");
            }
        }
        for (const PlantRule& rule : document.GetPlantRules()) {
            if (rule.kind.rfind("procedural/", 0) != 0 && missing(context.models, rule.kind)) {
                add(true, "missing_asset", "level", "there is no model " + rule.kind + " (a plant rule)");
            }
        }
    }
    if (cameras > 0 && active_cameras == 0) {
        add(false, "setup", "level", "no camera is active");
    } else if (active_cameras > 1) {
        add(false, "setup", "level", std::to_string(active_cameras) + " cameras are active: the first is used");
    } else if (cameras == 0 && level.world.empty()) {
        add(false, "setup", "level", "there is no camera");
    }
    // Errors first; otherwise in the level's order.
    std::stable_sort(problems.begin(), problems.end(), [](const LevelProblem& a, const LevelProblem& b) { return a.is_error && !b.is_error; });
    return problems;
}

} // namespace poligon
