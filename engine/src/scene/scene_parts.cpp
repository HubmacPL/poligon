// The scene's triggers, paths, agents on the navigation mesh, and particles.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "poligon/assets/assets.h"
#include "poligon/world/navigation.h"
#include "poligon/world/particles.h"
#include "scene_internal.h"

namespace poligon {

// --- Paths ---

namespace {

glm::dvec3 CatmullRom(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c, const glm::dvec3& d, double t) {
    const double t2 = t * t;
    const double t3 = t2 * t;
    return 0.5 * (2.0 * b + (c - a) * t + (2.0 * a - 5.0 * b + 4.0 * c - d) * t2 + (3.0 * b - a - 3.0 * c + d) * t3);
}

} // namespace

std::vector<glm::dvec3> Scene::GetPathPoints(flecs::entity path) const {
    std::vector<glm::dvec3> corners;
    const Path* settings = path ? path.try_get<Path>() : nullptr;
    if (settings == nullptr) {
        return corners;
    }
    // Where its children are, in their order; worked out from the Transforms, so that it is right before
    // the first tick too.
    const std::function<WorldTransform(flecs::entity)> place_of = [&](flecs::entity entity) {
        const Transform own = entity.has<Transform>() ? entity.get<Transform>() : Transform();
        WorldTransform out;
        const flecs::entity parent = entity.parent();
        if (!parent || !parent.has<Transform>()) {
            out.position = own.position;
            out.rotation = own.rotation;
            out.scale = own.scale;
            return out;
        }
        const WorldTransform base = place_of(parent);
        out.position = base.position + glm::dvec3(base.rotation * (base.scale * glm::vec3(own.position)));
        out.rotation = glm::normalize(base.rotation * own.rotation);
        out.scale = base.scale * own.scale;
        return out;
    };
    for (const flecs::entity child : GetChildren(path, true)) {
        corners.push_back(place_of(child).position);
    }
    if (corners.size() < 2) {
        return corners;
    }
    std::vector<glm::dvec3> points;
    const int count = static_cast<int>(corners.size());
    const int pieces = settings->closed ? count : count - 1;
    const auto corner = [&](int index) {
        return settings->closed ? corners[static_cast<size_t>((index % count + count) % count)] : corners[static_cast<size_t>(std::clamp(index, 0, count - 1))];
    };
    for (int i = 0; i < pieces; ++i) {
        points.push_back(corner(i));
        for (int k = 1; settings->smooth && k < 8; ++k) {
            points.push_back(CatmullRom(corner(i - 1), corner(i), corner(i + 1), corner(i + 2), k / 8.0));
        }
    }
    points.push_back(corner(pieces));
    return points;
}

void Scene::Impl::FollowPaths(Scene& scene, float delta) {
    followers_query.each([&](flecs::entity entity, PathFollower& follower, Transform& transform) {
        if (!follower.moving || follower.path.id == 0) {
            return;
        }
        const std::vector<glm::dvec3> points = scene.GetPathPoints(scene.FindEntityByPath(scene.GetAssetName(follower.path)));
        if (points.size() < 2) {
            return;
        }
        double length = 0.0;
        for (size_t i = 0; i + 1 < points.size(); ++i) {
            length += glm::length(points[i + 1] - points[i]);
        }
        if (length <= 0.0) {
            return;
        }
        double along = static_cast<double>(follower.distance) + static_cast<double>(follower.speed) * static_cast<double>(delta);
        if (follower.loop) {
            along = std::fmod(along, length);
            along = along < 0.0 ? along + length : along;
        } else if (along >= length || along < 0.0) {
            along = std::clamp(along, 0.0, length);
            follower.moving = false;
        }
        follower.distance = static_cast<float>(along);
        double left = along;
        size_t piece = 0;
        while (piece + 2 < points.size() && left > glm::length(points[piece + 1] - points[piece])) {
            left -= glm::length(points[piece + 1] - points[piece]);
            ++piece;
        }
        const glm::dvec3 ahead = points[piece + 1] - points[piece];
        const double piece_length = glm::length(ahead);
        glm::dvec3 place = piece_length > 0.0 ? points[piece] + ahead * std::min(left / piece_length, 1.0) : points[piece];
        // Into the space of the entity's parent.
        const flecs::entity parent = entity.parent();
        glm::quat facing = transform.rotation;
        if (follower.turn && piece_length > 0.0) {
            const glm::dvec3 flat(ahead.x, 0.0, ahead.z);
            if (glm::length(flat) > 1.0e-6) {
                facing = glm::angleAxis(static_cast<float>(std::atan2(-flat.x, -flat.z)), glm::vec3(0.0f, 1.0f, 0.0f));
            }
        }
        if (parent && parent.has<WorldTransform>()) {
            const WorldTransform& base = parent.get<WorldTransform>();
            const glm::quat inverse = glm::inverse(base.rotation);
            place = glm::dvec3(inverse * glm::vec3(place - base.position)) / glm::dvec3(base.scale);
            facing = follower.turn ? glm::normalize(inverse * facing) : facing;
        }
        if (entity.has<PhysicsLink>() && entity.has<RigidBody>()) {
            scene.SetBodyPosition(entity, place, facing);
        } else {
            transform.position = place;
            transform.rotation = facing;
        }
    });
}

// --- Agents ---

void Scene::SetNavMesh(std::shared_ptr<const NavMesh> mesh) {
    impl_->nav_mesh = std::move(mesh);
}

std::shared_ptr<const NavMesh> Scene::GetSharedNavMesh() const {
    return impl_->nav_mesh;
}

const NavMesh* Scene::GetNavMesh() const {
    return impl_->nav_mesh.get();
}

void Scene::Impl::MoveAgents(float delta) {
    agents_query.each([&](flecs::entity entity, NavAgent& agent, Transform& transform) {
        CharacterController* character = entity.try_get_mut<CharacterController>();
        if (!agent.active || nav_mesh == nullptr) {
            return;
        }
        std::vector<glm::dvec3> corners;
        agent.reachable = nav_mesh->FindPath(transform.position, agent.target, corners);
        glm::dvec3 next = transform.position;
        // The first corner not reached yet.
        for (const glm::dvec3& corner : corners) {
            const glm::dvec3 away = corner - transform.position;
            if (std::hypot(away.x, away.z) > 0.15) {
                next = corner;
                break;
            }
        }
        const glm::dvec3 rest = agent.target - transform.position;
        const bool there = std::hypot(rest.x, rest.z) <= static_cast<double>(agent.stop_distance) ||
                           (!corners.empty() && std::hypot(corners.back().x - transform.position.x, corners.back().z - transform.position.z) <= static_cast<double>(agent.stop_distance));
        agent.arrived = there;
        glm::dvec3 ahead(next.x - transform.position.x, 0.0, next.z - transform.position.z);
        const double distance = glm::length(ahead);
        if (there || distance < 1.0e-6) {
            if (character != nullptr) {
                character->walk_velocity = glm::vec3(0.0f);
            }
            return;
        }
        ahead /= distance;
        if (agent.turn) {
            transform.rotation = glm::angleAxis(static_cast<float>(std::atan2(-ahead.x, -ahead.z)), glm::vec3(0.0f, 1.0f, 0.0f));
        }
        if (character != nullptr) {
            character->walk_velocity = glm::vec3(ahead) * agent.speed;
            return;
        }
        const double step = std::min(distance, static_cast<double>(agent.speed) * static_cast<double>(delta));
        const double height = distance > 0.0 ? (next.y - transform.position.y) * step / distance : 0.0;
        transform.position += ahead * step + glm::dvec3(0.0, height, 0.0);
    });
}

// --- Triggers ---

void Scene::SetTriggerHandler(std::function<void(flecs::entity trigger, flecs::entity other, bool entered)> handler) {
    impl_->trigger_handler = std::move(handler);
}

void Scene::Impl::UpdateTriggers() {
    struct Event {
        flecs::entity trigger;
        flecs::entity other;
        bool entered;
    };
    std::vector<Event> events;
    triggers_query.each([&](flecs::entity entity, Trigger& trigger, const WorldTransform& place) {
        std::set<flecs::entity_t> now;
        const glm::quat inverse = glm::inverse(place.rotation);
        const auto look = [&](flecs::entity other, const glm::dvec3& at) {
            if (other == entity) {
                return;
            }
            const glm::vec3 local = inverse * glm::vec3(at - place.position);
            const glm::vec3 half = glm::abs(trigger.half_size * place.scale);
            const bool inside = trigger.shape == TriggerShape::Sphere
                                    ? glm::length(local) <= trigger.radius * std::max({std::fabs(place.scale.x), std::fabs(place.scale.y), std::fabs(place.scale.z)})
                                    : std::fabs(local.x) <= half.x && std::fabs(local.y) <= half.y && std::fabs(local.z) <= half.z;
            if (inside) {
                now.insert(other.id());
            }
        };
        if (trigger.characters) {
            trigger_characters_query.each([&](flecs::entity other, const CharacterController& character, const WorldTransform& at) {
                look(other, at.position + glm::dvec3(0.0, 0.5 * static_cast<double>(character.height), 0.0));  // its middle
            });
        }
        if (trigger.bodies) {
            trigger_bodies_query.each([&](flecs::entity other, const RigidBody& body, const WorldTransform& at) {
                if (body.kind == RigidBodyKind::Dynamic) {
                    look(other, at.position);
                }
            });
        }
        std::set<flecs::entity_t>& before = inside_triggers[entity.id()];
        trigger.entered = 0;
        trigger.left = 0;
        for (const flecs::entity_t id : now) {
            if (before.count(id) == 0) {
                ++trigger.entered;
                events.push_back({entity, world.entity(id), true});
            }
        }
        for (const flecs::entity_t id : before) {
            if (now.count(id) == 0) {
                ++trigger.left;
                events.push_back({entity, world.entity(id), false});
            }
        }
        trigger.inside = static_cast<int>(now.size());
        before = std::move(now);
    });
    if (trigger_handler) {
        // In the order entities were made, not by their numbers.
        std::stable_sort(events.begin(), events.end(), [this](const Event& a, const Event& b) {
            return GetOrder(a.trigger) != GetOrder(b.trigger) ? GetOrder(a.trigger) < GetOrder(b.trigger) : GetOrder(a.other) < GetOrder(b.other);
        });
        for (const Event& event : events) {
            trigger_handler(event.trigger, event.other, event.entered);
        }
    }
}

// --- Particles ---

void Scene::UpdateParticles(float delta) {
    Impl& impl = *impl_;
    if (impl.services.renderer == nullptr) {
        return;
    }
    impl.particles_query.each([&](flecs::entity entity, const ParticleSource& source, const WorldTransform& place) {
        std::unique_ptr<ParticleEmitter>& emitter = impl.emitters[entity.id()];
        ParticleEmitterSettings settings;
        settings.rate = source.rate;
        settings.max_particles = std::clamp(source.max_particles, 0, 100000);
        settings.lifetime = source.lifetime;
        settings.lifetime_variation = source.lifetime_variation;
        settings.box_size = source.box_size * place.scale;
        settings.velocity = place.rotation * source.velocity;
        settings.velocity_variation = source.velocity_variation;
        settings.acceleration = source.acceleration;
        settings.drag = source.drag;
        settings.start_size = source.start_size;
        settings.end_size = source.end_size;
        settings.start_color = source.start_color;
        settings.end_color = source.end_color;
        settings.rotation_speed_variation = source.rotation_speed;
        if (emitter == nullptr) {
            emitter = std::make_unique<ParticleEmitter>(settings, static_cast<std::uint64_t>(source.seed) + 1);
        }
        emitter->SetSettings(settings);
        emitter->SetEmitting(source.emitting);
        emitter->SetPosition(place.position);
        emitter->Update(delta);
    });
}

void Scene::Impl::DrawParticles(Scene& scene, Renderer& renderer) {
    particles_query.each([&](flecs::entity entity, const ParticleSource& source, const WorldTransform&) {
        const auto emitter = emitters.find(entity.id());
        if (emitter == emitters.end() || emitter->second->GetParticleCount() == 0) {
            return;
        }
        TextureHandle texture = particle_dot;
        const std::string name = scene.GetAssetName(source.texture);
        if (!name.empty() && services.assets != nullptr) {
            std::string error;
            const auto known = particle_textures.find(source.texture.id);
            if (known != particle_textures.end()) {
                texture = known->second;
            } else {
                texture = services.assets->LoadTexture(renderer, name, error);
                if (texture.id == 0) {
                    std::fprintf(stderr, "scene: particles: %s\n", error.c_str());
                    texture = particle_dot;
                }
                particle_textures[source.texture.id] = texture;
            }
        }
        ParticleOptions options;
        options.blend = source.additive ? ParticleBlend::Additive : ParticleBlend::Alpha;
        options.lighting = source.lit ? ParticleLighting::Simple : ParticleLighting::None;
        options.stretch = source.stretch;
        renderer.DrawParticles(texture, emitter->second->GetOrigin(), emitter->second->GetParticles().data(), emitter->second->GetParticleCount(), options);
    });
}

void Scene::Impl::DescribeParts() {
    const double none = 0.0;
    const double large = 1.0e6;
    const struct {
        const char* path;
        const char* text;
        double minimum;
        double maximum;
    } list[] = {
        {"Path", "A way through the world: the entity's children are its points, in their order.", none, none},
        {"Path.closed", "From the last point back to the first.", none, none},
        {"Path.smooth", "Curved through the points instead of straight between them.", none, none},
        {"PathFollower", "Moves the entity along a Path.", none, none},
        {"PathFollower.path", "The entity with the Path, by its path in the level (patrol, or camp/patrol).", none, none},
        {"PathFollower.speed", "Meters per second; below zero backwards.", -1000.0, 1000.0},
        {"PathFollower.loop", "Goes on from the start at the end; otherwise it stops there.", none, none},
        {"PathFollower.turn", "Faces the way it goes.", none, none},
        {"PathFollower.moving", "Moves; set to 0 by the scene at the end of a path that does not loop.", none, none},
        {"PathFollower.distance", "Meters along the path (where it begins, then where it is).", none, none},
        {"NavAgent", "Walks to a place around what is in the way, by the level's navigation mesh: as a character (CharacterController) or by itself.", none, none},
        {"NavAgent.target", "Where it goes, in the world.", none, none},
        {"NavAgent.speed", "Meters per second.", 0.0, 100.0},
        {"NavAgent.stop_distance", "How near counts as there, meters.", 0.01, 100.0},
        {"NavAgent.active", "Goes at all.", none, none},
        {"NavAgent.turn", "Faces the way it goes.", none, none},
        {"NavAgent.arrived", "It is there (set by the scene).", none, none},
        {"NavAgent.reachable", "There is a way to the target (set by the scene); otherwise it goes as near as it can.", none, none},
        {"Trigger", "A space that notices characters and dynamic bodies coming in and going out.", none, none},
        {"Trigger.shape", "Box, or Sphere.", none, none},
        {"Trigger.half_size", "Half the box's size, meters, times the Transform's scale.", none, none},
        {"Trigger.radius", "Of the sphere, meters.", 0.001, large},
        {"Trigger.characters", "Notices characters (by their middle).", none, none},
        {"Trigger.bodies", "Notices dynamic bodies (by their middle).", none, none},
        {"Trigger.inside", "How many are inside (set by the scene every tick).", none, none},
        {"Trigger.entered", "How many came in this tick (set by the scene).", none, none},
        {"Trigger.left", "How many went out this tick (set by the scene).", none, none},
        {"ParticleSource", "Particles made in a box around the entity: smoke, sparks, dust, rain.", none, none},
        {"ParticleSource.texture", "A texture of the asset list; - for a soft round dot.", none, none},
        {"ParticleSource.rate", "Particles per second.", 0.0, 100000.0},
        {"ParticleSource.max_particles", "At most this many at once.", 0.0, 100000.0},
        {"ParticleSource.lifetime", "Seconds a particle lives.", 0.01, 1000.0},
        {"ParticleSource.lifetime_variation", "How much that varies, as a share.", 0.0, 1.0},
        {"ParticleSource.box_size", "Where they begin: a box of this size, meters.", none, none},
        {"ParticleSource.velocity", "Meters per second at the start, in the entity's own axes.", none, none},
        {"ParticleSource.velocity_variation", "How much each of them varies.", none, none},
        {"ParticleSource.acceleration", "Added to the velocity every second: 0 -9.8 0 falls.", none, none},
        {"ParticleSource.drag", "The share of the velocity lost per second.", 0.0, 100.0},
        {"ParticleSource.start_size", "Meters.", 0.0, 1000.0},
        {"ParticleSource.end_size", "Meters.", 0.0, 1000.0},
        {"ParticleSource.start_color", "Red, green, blue, opacity.", none, none},
        {"ParticleSource.end_color", "The color it ends with; opacity 0 fades out.", none, none},
        {"ParticleSource.rotation_speed", "Turns by up to this many radians per second.", none, none},
        {"ParticleSource.stretch", "Stretched along its velocity by this many seconds of it: streaks of rain.", 0.0, 10.0},
        {"ParticleSource.additive", "Adds light (sparks) instead of covering (smoke).", none, none},
        {"ParticleSource.lit", "Lit by the sun and the sky; otherwise as bright as its color.", none, none},
        {"ParticleSource.emitting", "Makes new ones; those there are live on.", none, none},
        {"ParticleSource.seed", "Another number makes others.", none, none},
    };
    for (const auto& entry : list) {
        descriptions[entry.path] = MemberDescription{entry.text, entry.minimum, entry.maximum};
    }
}

void Scene::Impl::RegisterParts() {
    world.component<Path>("Path").member<bool>("closed").member<bool>("smooth");
    world.component<PathFollower>("PathFollower")
        .member<AssetRef>("path")
        .member<float>("speed")
        .member<bool>("loop")
        .member<bool>("turn")
        .member<bool>("moving")
        .member<float>("distance");
    world.component<NavAgent>("NavAgent")
        .member<glm::dvec3>("target")
        .member<float>("speed")
        .member<float>("stop_distance")
        .member<bool>("active")
        .member<bool>("turn")
        .member<bool>("arrived")
        .member<bool>("reachable");
    world.component<TriggerShape>("TriggerShape");
    world.component<Trigger>("Trigger")
        .member<TriggerShape>("shape")
        .member<glm::vec3>("half_size")
        .member<float>("radius")
        .member<bool>("characters")
        .member<bool>("bodies")
        .member<int>("inside")
        .member<int>("entered")
        .member<int>("left");
    world.component<ParticleSource>("ParticleSource")
        .member<AssetRef>("texture")
        .member<float>("rate")
        .member<int>("max_particles")
        .member<float>("lifetime")
        .member<float>("lifetime_variation")
        .member<glm::vec3>("box_size")
        .member<glm::vec3>("velocity")
        .member<glm::vec3>("velocity_variation")
        .member<glm::vec3>("acceleration")
        .member<float>("drag")
        .member<float>("start_size")
        .member<float>("end_size")
        .member<Color>("start_color")
        .member<Color>("end_color")
        .member<float>("rotation_speed")
        .member<float>("stretch")
        .member<bool>("additive")
        .member<bool>("lit")
        .member<bool>("emitting")
        .member<int>("seed");
    for (const flecs::entity_t component : {world.component<Path>().id(), world.component<PathFollower>().id(), world.component<NavAgent>().id(), world.component<Trigger>().id(),
                                            world.component<ParticleSource>().id()}) {
        components.push_back(component);
    }
    DescribeParts();
    followers_query = world.query<PathFollower, Transform>();
    agents_query = world.query<NavAgent, Transform>();
    triggers_query = world.query<Trigger, const WorldTransform>();
    trigger_characters_query = world.query<const CharacterController, const WorldTransform>();
    trigger_bodies_query = world.query<const RigidBody, const WorldTransform>();
    particles_query = world.query<const ParticleSource, const WorldTransform>();
    if (services.renderer != nullptr) {
        particle_dot = services.renderer->CreateTexture(MakeParticleDotImage(32), TextureOptions{});
    }
}

void Scene::Impl::CreatePartSystems(Scene& scene) {
    // Before the physics step, so that characters walk and places are followed in this tick.
    systems.push_back(world.system("poligon_scene_paths").kind(flecs::PostUpdate).run([this, &scene](flecs::iter& it) {
        const float delta = it.delta_time();
        while (it.next()) {
        }
        FollowPaths(scene, delta);
        MoveAgents(delta);
    }));
}

void Scene::Impl::CreateLastPartSystems(Scene& scene) {
    systems.push_back(world.system("poligon_scene_triggers").kind(flecs::PostUpdate).run([this](flecs::iter& it) {
        while (it.next()) {
        }
        UpdateTriggers();
    }));
    systems.push_back(world.system("poligon_scene_particles").kind(flecs::PostUpdate).run([&scene](flecs::iter& it) {
        const float delta = it.delta_time();
        while (it.next()) {
        }
        scene.UpdateParticles(delta);
    }));
    observers.push_back(world.observer<const ParticleSource>().event(flecs::OnRemove).each([this](flecs::entity entity, const ParticleSource&) { emitters.erase(entity.id()); }));
    observers.push_back(world.observer<const Trigger>().event(flecs::OnRemove).each([this](flecs::entity entity, const Trigger&) { inside_triggers.erase(entity.id()); }));
}

} // namespace poligon
