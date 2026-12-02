#include "poligon/scene/scene.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "poligon/animation/animation.h"
#include "poligon/assets/assets.h"
#include "poligon/audio/audio.h"
#include "poligon/physics/physics.h"
#include "poligon/render/renderer.h"
#include "scene_internal.h"

namespace poligon {

namespace {

WorldTransform Compose(const WorldTransform& parent, const glm::dvec3& position, const glm::quat& rotation, const glm::vec3& scale) {
    WorldTransform out;
    out.position = parent.position + glm::dvec3(parent.rotation * (parent.scale * glm::vec3(position)));
    out.rotation = glm::normalize(parent.rotation * rotation);
    out.scale = parent.scale * scale;
    return out;
}

// A joint's place in its model's space (a joint model matrix) as position, rotation and scale.
WorldTransform FromMatrix(const glm::mat4& matrix) {
    WorldTransform out;
    out.position = glm::dvec3(glm::vec3(matrix[3]));
    out.scale = glm::vec3(glm::length(glm::vec3(matrix[0])), glm::length(glm::vec3(matrix[1])), glm::length(glm::vec3(matrix[2])));
    glm::mat3 rotation(glm::vec3(matrix[0]) / out.scale.x, glm::vec3(matrix[1]) / out.scale.y, glm::vec3(matrix[2]) / out.scale.z);
    out.rotation = glm::normalize(glm::quat_cast(rotation));
    return out;
}

const std::vector<glm::mat4> kNoMatrices;

} // namespace

// --- Prefab source ---

PrefabSource MakePrefabFolderSource(const std::string& folder) {
    return [folder](const std::string& name, std::string& text) {
        std::ifstream file(folder + "/" + name + ".prefab", std::ios::binary);
        if (!file) {
            return false;
        }
        std::ostringstream stream;
        stream << file.rdbuf();
        text = stream.str();
        return true;
    };
}

// --- Scene ---

Scene::Scene(flecs::world& world, const SceneServices& services) : world_(world), impl_(std::make_unique<Impl>(world)) {
    Impl& impl = *impl_;
    impl.services = services;
    if (ecs_lookup(world.c_ptr(), "dvec3") == 0) {
        RegisterEngineTypes(world);
    }

    world.component<AssetRef>("AssetRef").member<std::uint64_t>("id");
    world.component<EntityRef>("EntityRef").member<std::uint64_t>("id");
    world.component<WorldTransform>("WorldTransform")
        .member<glm::dvec3>("position")
        .member<glm::quat>("rotation")
        .member<glm::vec3>("scale");
    world.component<Transform>("Transform")
        .member<glm::dvec3>("position")
        .member<glm::quat>("rotation")
        .member<glm::vec3>("scale")
        .add(flecs::With, world.component<WorldTransform>());
    world.component<ModelRenderer>("ModelRenderer").member<AssetRef>("model").member<bool>("visible");
    world.component<BasicShape>("BasicShape");
    world.component<ShapeRenderer>("ShapeRenderer").member<BasicShape>("shape").member<Color>("color").member<bool>("visible");
    world.component<MaterialOverride>("MaterialOverride")
        .member<AssetRef>("material")
        .member<AssetRef>("part")
        .member<AssetRef>("material_2")
        .member<AssetRef>("part_2")
        .member<AssetRef>("material_3")
        .member<AssetRef>("part_3")
        .member<AssetRef>("material_4")
        .member<AssetRef>("part_4");
    world.component<Animator>("Animator")
        .member<int>("clip")
        .member<float>("time")
        .member<float>("speed")
        .member<bool>("loop")
        .member<int>("fading_clip")
        .member<float>("fading_time")
        .member<float>("fading_speed")
        .member<bool>("fading_loop")
        .member<float>("fade_seconds")
        .member<float>("fade_elapsed");
    world.component<AttachToJoint>("AttachToJoint").member<int>("joint");
    world.component<RigidBodyKind>("RigidBodyKind");
    world.component<RigidBody>("RigidBody")
        .member<RigidBodyKind>("kind")
        .member<float>("mass")
        .member<float>("friction")
        .member<float>("bounciness")
        .member<glm::vec3>("velocity");
    world.component<ColliderShape>("ColliderShape");
    world.component<Collider>("Collider")
        .member<ColliderShape>("shape")
        .member<glm::vec3>("half_size")
        .member<float>("radius")
        .member<float>("half_height");
    world.component<CharacterController>("CharacterController")
        .member<float>("height")
        .member<float>("radius")
        .member<float>("max_slope_degrees")
        .member<float>("step_height")
        .member<float>("jump_speed")
        .member<glm::vec3>("walk_velocity")
        .member<bool>("jump")
        .member<bool>("on_ground")
        .member<glm::vec3>("velocity");
    world.component<LightKind>("LightKind");
    world.component<SoundGroup>("SoundGroup");
    world.component<Light>("Light")
        .member<LightKind>("kind")
        .member<Color>("color")
        .member<float>("intensity")
        .member<float>("range")
        .member<float>("inner_angle_degrees")
        .member<float>("outer_angle_degrees")
        .member<bool>("shadows");
    world.component<SoundSource>("SoundSource")
        .member<AssetRef>("sound")
        .member<float>("volume")
        .member<bool>("loop")
        .member<bool>("play_on_start")
        .member<bool>("positional")
        .member<float>("reference_distance")
        .member<float>("max_distance")
        .member<bool>("delay_by_distance")
        .member<bool>("started")
        .member("group", &SoundSource::group)
        .member("pitch", &SoundSource::pitch)
        .member("streamed", &SoundSource::streamed);
    world.component<CameraComponent>("CameraComponent")
        .member<float>("vertical_fov_degrees")
        .member<float>("near_plane")
        .member<float>("far_plane")
        .member<bool>("active");
    world.component<SceneEntity>("SceneEntity");
    world.component<FromPrefab>("FromPrefab");
    world.component<PrefabInstance>("PrefabInstance").member<AssetRef>("prefab");
    world.component<PhysicsLink>("PhysicsLink").member<std::uint32_t>("body").member<std::uint32_t>("character");

    for (const flecs::entity_t component :
         {world.component<Transform>().id(), world.component<ModelRenderer>().id(), world.component<ShapeRenderer>().id(),
          world.component<MaterialOverride>().id(), world.component<Animator>().id(),
          world.component<AttachToJoint>().id(), world.component<RigidBody>().id(), world.component<Collider>().id(),
          world.component<CharacterController>().id(), world.component<Light>().id(), world.component<SoundSource>().id(),
          world.component<CameraComponent>().id()}) {
        impl.components.push_back(component);
    }

    impl.DescribeOwnComponents();
    impl.RegisterParts();
    if (services.renderer != nullptr) {
        impl.cube_mesh = services.renderer->CreateCubeMesh();
        impl.plane_mesh = services.renderer->CreatePlaneMesh();
        impl.sphere_mesh = services.renderer->CreateSphereMesh();
    }
    impl.CreateSystems(*this);
}

Scene::~Scene() {
    impl_->Shutdown();
}

flecs::world& Scene::GetWorld() const {
    return world_;
}

const SceneServices& Scene::GetServices() const {
    return impl_->services;
}

void Scene::RegisterComponentId(flecs::entity_t component) {
    if (std::find(impl_->components.begin(), impl_->components.end(), component) == impl_->components.end()) {
        impl_->components.push_back(component);
    }
}

const std::vector<flecs::entity_t>& Scene::GetComponents() const {
    return impl_->components;
}

flecs::entity Scene::CreateEntity(const std::string& name) {
    return impl_->MakeEntity(name, flecs::entity());
}

void Scene::DestroyEntity(flecs::entity entity) {
    if (entity.is_alive()) {
        entity.destruct();
    }
}

flecs::entity Scene::FindEntity(const std::string& name) const {
    flecs::entity found;
    impl_->scene_entities.each([&](flecs::entity entity, const SceneEntity&) {
        if (!found && entity.name() == name.c_str()) {
            found = entity;
        }
    });
    return found;
}

std::string Scene::GetPrefab(flecs::entity entity) const {
    const PrefabInstance* instance = entity.try_get<PrefabInstance>();
    return instance != nullptr ? GetAssetName(instance->prefab) : std::string();
}

void Scene::CreateParts() {
    for (flecs::system& system : impl_->systems) {
        const std::string name = system.name().c_str();
        if (name == "poligon_scene_world_transforms_before" || name == "poligon_scene_create_parts") {
            system.run();
        }
    }
}

void Scene::Refresh(flecs::entity entity) {
    entity.remove<PhysicsLink>();
    impl_->players.erase(entity.id());
}

AssetRef Scene::GetAssetRef(const std::string& name) {
    if (name.empty()) {
        return AssetRef{};
    }
    const AssetRef asset{HashName(name)};
    impl_->asset_names[asset.id] = name;
    return asset;
}

std::string Scene::GetAssetName(AssetRef asset) const {
    const auto found = impl_->asset_names.find(asset.id);
    return found != impl_->asset_names.end() ? found->second : std::string();
}

const LoadedModel* Scene::GetModel(flecs::entity entity) {
    const ModelRenderer* renderer = entity.try_get<ModelRenderer>();
    return renderer != nullptr ? GetModel(renderer->model) : nullptr;
}

const LoadedModel* Scene::GetModel(AssetRef model) {
    return impl_->GetModel(model, GetAssetName(model));
}

bool Scene::LoadModels(std::string& error) {
    Impl& impl = *impl_;
    if (impl.services.renderer == nullptr || impl.services.assets == nullptr) {
        return true;
    }
    std::vector<std::string> names;
    impl.models_query.each([&](const ModelRenderer& model) {
        const std::string name = GetAssetName(model.model);
        if (!name.empty() && impl.models.count(model.model.id) == 0 &&
            std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(name);
        }
    });
    if (names.empty()) {
        LoadMaterials();
        return true;
    }
    impl.services.assets->RequestModels(names);
    const bool loaded = impl.services.assets->FinishLoading(*impl.services.renderer);
    for (const std::string& name : names) {
        impl.models[HashName(name)] = impl.services.assets->FindModel(name);
    }
    LoadMaterials();
    if (!loaded && !impl.services.assets->GetLoadErrors().empty()) {
        error = impl.services.assets->GetLoadErrors().front();
        return false;
    }
    return true;
}

// --- Materials ---

namespace {

std::array<std::pair<AssetRef, AssetRef>, 4> Slots(const MaterialOverride& over) {
    return {{{over.material, over.part}, {over.material_2, over.part_2}, {over.material_3, over.part_3}, {over.material_4, over.part_4}}};
}

// A model's material as MaterialOverride names it.
std::string PartName(const std::string& material) {
    std::string name = material;
    std::replace(name.begin(), name.end(), ' ', '_');
    return name;
}

} // namespace

Scene::Impl::MadeKey Scene::Impl::GetMadeKey(std::uint64_t model, const MaterialOverride& over) {
    return {model,          over.material.id, over.part.id,   over.material_2.id, over.part_2.id, over.material_3.id, over.part_3.id,
            over.material_4.id, over.part_4.id};
}

const MaterialAsset* Scene::Impl::GetMaterialAsset(Scene& scene, AssetRef material) {
    const auto found = materials.find(material.id);
    if (found != materials.end()) {
        return found->second.get();
    }
    std::shared_ptr<const MaterialAsset>& kept = materials[material.id];
    const std::string name = scene.GetAssetName(material);
    std::string text;
    std::string error;
    auto asset = std::make_shared<MaterialAsset>();
    if (!material_source || !material_source(name, text)) {
        error = "no material named \"" + name + "\"";
    } else if (ParseMaterial(text, *asset, error)) {
        kept = asset;
        return asset.get();
    }
    material_errors[name] = error;
    std::fprintf(stderr, "scene: material %s: %s\n", name.c_str(), error.c_str());
    return nullptr;
}

// What is drawn with a model's material (or a shape) and cannot be.
std::string Scene::Impl::FindProblem(const LoadedModel* model, size_t index, const Material& material) const {
    if (model == nullptr) {
        return services.renderer->FindMaterialProblem(material, cube_mesh, false);
    }
    for (size_t mesh = 0; mesh < model->render.meshes.size(); ++mesh) {
        if (model->render.mesh_material_index[mesh] == static_cast<int>(index)) {
            const std::string problem = services.renderer->FindMaterialProblem(material, model->render.meshes[mesh], model->render.mesh_is_skinned[mesh] != 0);
            if (!problem.empty()) {
                return problem;
            }
        }
    }
    return std::string();
}

void Scene::SetMaterialSource(MaterialSource source) {
    impl_->material_source = std::move(source);
    ForgetMaterials();
}

void Scene::ForgetMaterials() {
    impl_->materials.clear();
    impl_->made_materials.clear();
    impl_->material_errors.clear();
}

const std::map<std::string, std::string>& Scene::GetMaterialErrors() const {
    return impl_->material_errors;
}

std::vector<std::string> Scene::GetMaterialParts(flecs::entity entity) {
    std::vector<std::string> parts;
    if (const LoadedModel* model = GetModel(entity)) {
        for (size_t i = 0; i < model->model.materials.size(); ++i) {
            const std::string name = PartName(model->model.materials[i].name);
            parts.push_back(name.empty() ? "#" + std::to_string(i) : name);
        }
    }
    return parts;
}

void Scene::LoadMaterials() {
    Impl& impl = *impl_;
    if (impl.services.renderer == nullptr) {
        return;
    }
    impl.overrides_query.each([&](flecs::entity entity, const MaterialOverride& over) {
        const ModelRenderer* renderer = entity.try_get<ModelRenderer>();
        const LoadedModel* model = renderer != nullptr ? GetModel(renderer->model) : nullptr;
        if (renderer != nullptr && model == nullptr) {
            return;
        }
        const Impl::MadeKey key = Impl::GetMadeKey(model != nullptr ? renderer->model.id : 0, over);
        if (impl.made_materials.count(key) != 0) {
            return;
        }
        Impl::MadeMaterials& made = impl.made_materials[key];
        made.materials = model != nullptr ? model->render.materials : std::vector<Material>(1);
        for (const auto& [material, part] : Slots(over)) {
            if (material.id == 0) {
                continue;
            }
            const MaterialAsset* asset = impl.GetMaterialAsset(*this, material);
            if (asset == nullptr) {
                continue;
            }
            const std::string part_name = GetAssetName(part);
            bool any = false;
            for (size_t i = 0; i < made.materials.size(); ++i) {
                const bool wanted = model == nullptr || part_name.empty() || part_name == "#" + std::to_string(i) || part_name == PartName(model->model.materials[i].name);
                if (!wanted) {
                    continue;
                }
                any = true;
                std::string error;
                const Material before = made.materials[i];
                const auto tell = [&](const std::string& what) {
                    if (impl.material_errors.emplace(GetAssetName(material), what).second) {
                        std::fprintf(stderr, "scene: material %s: %s\n", GetAssetName(material).c_str(), what.c_str());
                    }
                };
                if (!ApplyMaterial(*asset, *impl.services.renderer, impl.services.assets, made.materials[i], error)) {
                    tell(error);
                }
                // One its shader was not built for would be a fatal error where it is drawn: solid, or the one before.
                std::string problem = impl.FindProblem(model, i, made.materials[i]);
                if (!problem.empty()) {
                    tell(problem);
                    made.materials[i].blend = BlendMode::Opaque;
                    if (!impl.FindProblem(model, i, made.materials[i]).empty()) {
                        made.materials[i] = before;
                    }
                }
                made.sets_color = made.sets_color || asset->Find("color") != nullptr;
            }
            if (!any && impl.material_errors.emplace(GetAssetName(material), "the model has no part " + part_name).second) {
                std::fprintf(stderr, "scene: material %s: the model has no part %s\n", GetAssetName(material).c_str(), part_name.c_str());
            }
        }
    });
}

bool Scene::PlayAnimation(flecs::entity entity, const std::string& clip, float fade_seconds, bool loop) {
    const LoadedModel* model = GetModel(entity);
    if (model == nullptr || model->animations == nullptr || !entity.has<Animator>()) {
        return false;
    }
    const int index = model->animations->FindClip(clip.c_str());
    if (index < 0) {
        return false;
    }
    AnimationPlayer& player = impl_->GetPlayer(*this, entity);
    player.SetState(impl_->ToState(entity.get<Animator>()));
    player.Play(index, fade_seconds, loop);
    impl_->FromState(player.GetState(), entity.ensure<Animator>());
    entity.modified<Animator>();
    return true;
}

const std::vector<glm::mat4>& Scene::GetJointModelMatrices(flecs::entity entity) {
    const auto found = impl_->players.find(entity.id());
    if (found == impl_->players.end()) {
        if (!entity.has<Animator>() || GetModel(entity) == nullptr || GetModel(entity)->animations == nullptr) {
            return kNoMatrices;
        }
        return impl_->GetPlayer(*this, entity).GetJointModelMatrices();
    }
    return found->second->GetJointModelMatrices();
}

void Scene::SetBodyPosition(flecs::entity entity, const glm::dvec3& position, const glm::quat& rotation) {
    Transform& transform = entity.ensure<Transform>();
    transform.position = position;
    transform.rotation = rotation;
    entity.modified<Transform>();
    const PhysicsLink* link = entity.try_get<PhysicsLink>();
    if (link != nullptr && link->body != 0 && impl_->services.physics != nullptr) {
        impl_->services.physics->SetPosition(BodyHandle{link->body}, position, rotation);
    }
}

void Scene::SetBodyVelocity(flecs::entity entity, const glm::vec3& velocity) {
    if (RigidBody* body = entity.try_get_mut<RigidBody>()) {
        body->velocity = velocity;
    }
    const PhysicsLink* link = entity.try_get<PhysicsLink>();
    if (link != nullptr && link->body != 0 && impl_->services.physics != nullptr) {
        impl_->services.physics->SetVelocity(BodyHandle{link->body}, velocity);
    }
}

void Scene::AddImpulse(flecs::entity entity, const glm::vec3& impulse) {
    const PhysicsLink* link = entity.try_get<PhysicsLink>();
    if (link != nullptr && link->body != 0 && impl_->services.physics != nullptr) {
        impl_->services.physics->AddImpulse(BodyHandle{link->body}, impulse);
    }
}

void Scene::SetCharacterPosition(flecs::entity entity, const glm::dvec3& feet) {
    Transform& transform = entity.ensure<Transform>();
    transform.position = feet;
    entity.modified<Transform>();
    const PhysicsLink* link = entity.try_get<PhysicsLink>();
    if (link != nullptr && link->character != 0 && impl_->services.physics != nullptr) {
        impl_->services.physics->SetCharacterPosition(CharacterHandle{link->character}, feet);
    }
}

bool Scene::PlaySound(flecs::entity entity) {
    return impl_->StartSound(*this, entity);
}

void Scene::StopSound(flecs::entity entity, float fade_seconds) {
    const auto found = impl_->voices.find(entity.id());
    if (found != impl_->voices.end() && impl_->services.audio != nullptr) {
        impl_->services.audio->Stop(found->second, fade_seconds);
        impl_->voices.erase(found);
    }
}

bool Scene::GetCamera(Camera& camera) const {
    bool found = false;
    impl_->cameras_query.each([&](const CameraComponent& lens, const WorldTransform& place) {
        if (found || !lens.active) {
            return;
        }
        found = true;
        camera.position = place.position;
        camera.target = place.position + glm::dvec3(place.GetForward());
        camera.up = place.GetUp();
        camera.vertical_fov_degrees = lens.vertical_fov_degrees;
        camera.near_plane = lens.near_plane;
        camera.far_plane = lens.far_plane;
    });
    return found;
}

void Scene::Draw(Renderer& renderer) {
    Impl& impl = *impl_;
    impl.draw_query.each([&](flecs::entity entity, const ModelRenderer& model_renderer, const WorldTransform& place) {
        if (!model_renderer.visible) {
            return;
        }
        const LoadedModel* model = GetModel(model_renderer.model);
        if (model == nullptr) {
            return;
        }
        const std::vector<Material>* materials = &model->render.materials;
        if (const MaterialOverride* over = entity.try_get<MaterialOverride>()) {
            const auto made = impl.made_materials.find(Impl::GetMadeKey(model_renderer.model.id, *over));
            if (made != impl.made_materials.end()) {
                materials = &made->second.materials;
            }
        }
        const auto player = impl.players.find(entity.id());
        DrawModel(renderer, model->render, *materials, place.ToTransform(),
                  player != impl.players.end() ? player->second->GetJointMatrices() : model->render.rest_joint_matrices, entity.id());
    });
    impl.shapes_query.each([&](flecs::entity entity, const ShapeRenderer& shape, const WorldTransform& place) {
        if (shape.visible) {
            Material material;
            bool colored = true;
            if (const MaterialOverride* over = entity.try_get<MaterialOverride>()) {
                const auto made = impl.made_materials.find(Impl::GetMadeKey(0, *over));
                if (made != impl.made_materials.end()) {
                    material = made->second.materials[0];
                    colored = !made->second.sets_color;
                }
            }
            if (colored) {
                material.color = shape.color;
            }
            const MeshHandle mesh = shape.shape == BasicShape::Cube ? impl.cube_mesh : shape.shape == BasicShape::Plane ? impl.plane_mesh : impl.sphere_mesh;
            renderer.DrawMesh(mesh, place.ToTransform(), material, entity.id());
        }
    });
    impl.lights_query.each([&](const Light& light, const WorldTransform& place) {
        if (light.kind == LightKind::Point) {
            PointLight point;
            point.position = place.position;
            point.color = light.color;
            point.intensity = light.intensity;
            point.range = light.range;
            renderer.DrawLight(point);
        } else {
            SpotLight spot;
            spot.position = place.position;
            spot.direction = place.GetForward();
            spot.color = light.color;
            spot.intensity = light.intensity;
            spot.range = light.range;
            spot.inner_angle_degrees = light.inner_angle_degrees;
            spot.outer_angle_degrees = light.outer_angle_degrees;
            spot.shadows = light.shadows;
            renderer.DrawLight(spot);
        }
    });
    impl.DrawParticles(*this, renderer);
}

void Scene::ForgetPrefabs() {
    if (!impl_->prefabs.empty()) {
        impl_->old_prefabs = std::move(impl_->prefabs);
    }
    impl_->prefabs.clear();
    impl_->prefab_bases.clear();
}

void Scene::TakeBackPrefabs() {
    for (const auto& [name, block] : impl_->old_prefabs) {
        impl_->prefabs[name] = block;
    }
}

void Scene::SetPrefabSource(PrefabSource source) {
    impl_->prefab_source = std::move(source);
    impl_->prefabs.clear();
}

// --- Impl ---

Scene::Impl::Impl(flecs::world& world_)
    : world(world_),
      scene_entities(world_.query<const SceneEntity>()),
      models_query(world_.query<const ModelRenderer>()),
      overrides_query(world_.query<const MaterialOverride>()),
      draw_query(world_.query<const ModelRenderer, const WorldTransform>()),
      shapes_query(world_.query<const ShapeRenderer, const WorldTransform>()),
      lights_query(world_.query<const Light, const WorldTransform>()),
      cameras_query(world_.query<const CameraComponent, const WorldTransform>()),
      bodies_query(world_.query_builder<const RigidBody, const Collider, const WorldTransform>().without<PhysicsLink>().build()),
      characters_query(world_.query_builder<const CharacterController, const WorldTransform>().without<PhysicsLink>().build()),
      animators_query(world_.query<Animator>()),
      sounds_query(world_.query<SoundSource>()),
      character_input_query(world_.query<CharacterController, const PhysicsLink>()),
      dynamic_query(world_.query<Transform, RigidBody, const PhysicsLink>()),
      character_output_query(world_.query<Transform, CharacterController, const PhysicsLink>()) {}

void Scene::Impl::Shutdown() {
    for (flecs::observer& observer : observers) {
        observer.destruct();
    }
    observers.clear();
    if (services.physics != nullptr) {
        world.each([this](flecs::entity, const PhysicsLink& link) {
            if (link.body != 0) {
                services.physics->RemoveBody(BodyHandle{link.body});
            }
            if (link.character != 0) {
                services.physics->RemoveCharacter(CharacterHandle{link.character});
            }
        });
    }
    if (services.audio != nullptr) {
        for (const auto& voice : voices) {
            services.audio->Stop(voice.second);
        }
    }
    voices.clear();
    players.clear();
    for (flecs::system& system : systems) {
        system.destruct();
    }
    systems.clear();
    if (services.renderer != nullptr) {
        services.renderer->DestroyMesh(cube_mesh);
        services.renderer->DestroyMesh(plane_mesh);
        services.renderer->DestroyMesh(sphere_mesh);
        services.renderer->DestroyTexture(particle_dot);
    }
}

flecs::entity Scene::Impl::MakeEntity(const std::string& name, flecs::entity parent) {
    flecs::entity entity = world.entity();
    if (parent) {
        entity.child_of(parent);
    }
    if (!name.empty()) {
        // Names are unique among siblings in flecs: a taken one gets _2, _3, ...
        std::string unique = name;
        for (int i = 2; (parent ? parent.lookup(unique.c_str(), false) : world.lookup(unique.c_str(), "::", "::", false)); ++i) {
            unique = name + "_" + std::to_string(i);
        }
        entity.set_name(unique.c_str());
    }
    entity.add<SceneEntity>();
    entity.set<Transform>(Transform());
    made_order[entity.id()] = next_order++;
    return entity;
}

std::uint64_t Scene::Impl::GetOrder(flecs::entity entity) const {
    // Entities a game made itself (with SceneEntity added by hand) come after, by number.
    const auto found = made_order.find(entity.id());
    return found != made_order.end() ? found->second : (1ull << 63) + static_cast<std::uint32_t>(entity.id());
}

const LoadedModel* Scene::Impl::GetModel(AssetRef model, const std::string& name) {
    if (model.id == 0) {
        return nullptr;
    }
    const auto found = models.find(model.id);
    if (found != models.end()) {
        return found->second;
    }
    const LoadedModel* loaded = nullptr;
    if (services.renderer != nullptr && services.assets != nullptr && !name.empty()) {
        std::string error;
        loaded = services.assets->LoadModel(*services.renderer, name, error);
        if (loaded == nullptr) {
            std::fprintf(stderr, "scene: %s\n", error.c_str());
        }
    }
    models[model.id] = loaded;
    return loaded;
}

AnimationPlayerState Scene::Impl::ToState(const Animator& animator) const {
    AnimationPlayerState state;
    state.clip = animator.clip;
    state.time = animator.time;
    state.speed = animator.speed;
    state.loop = animator.loop;
    state.fading_clip = animator.fading_clip;
    state.fading_time = animator.fading_time;
    state.fading_speed = animator.fading_speed;
    state.fading_loop = animator.fading_loop;
    state.fade_seconds = animator.fade_seconds;
    state.fade_elapsed = animator.fade_elapsed;
    return state;
}

void Scene::Impl::FromState(const AnimationPlayerState& state, Animator& animator) const {
    animator.clip = state.clip;
    animator.time = state.time;
    animator.speed = state.speed;
    animator.loop = state.loop;
    animator.fading_clip = state.fading_clip;
    animator.fading_time = state.fading_time;
    animator.fading_speed = state.fading_speed;
    animator.fading_loop = state.fading_loop;
    animator.fade_seconds = state.fade_seconds;
    animator.fade_elapsed = state.fade_elapsed;
}

AnimationPlayer& Scene::Impl::GetPlayer(Scene& scene, flecs::entity entity) {
    std::unique_ptr<AnimationPlayer>& player = players[entity.id()];
    if (player == nullptr) {
        const LoadedModel* model = scene.GetModel(entity);
        player = std::make_unique<AnimationPlayer>(*model->animations);
        const Animator* animator = entity.try_get<Animator>();
        if (animator != nullptr) {
            player->SetState(ToState(*animator));
        }
    }
    return *player;
}

SoundHandle Scene::Impl::GetSound(AssetRef sound, const std::string& name, bool streamed) {
    std::map<std::uint64_t, SoundHandle>& loaded = streamed ? streamed_sounds : sounds;
    const auto found = loaded.find(sound.id);
    if (found != loaded.end()) {
        return found->second;
    }
    SoundHandle handle;
    std::string path;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    if (streamed && services.audio != nullptr && services.assets != nullptr && !name.empty()) {
        if (services.assets->FindFileOnDisk(name + ".wav", path, offset, size) || services.assets->FindFileOnDisk(name + ".ogg", path, offset, size)) {
            std::string error;
            handle = services.audio->LoadStreamedSound(path.c_str(), offset, size, error);
            if (handle.id == 0) {
                std::fprintf(stderr, "scene: sound %s: %s\n", name.c_str(), error.c_str());
            }
        } else {
            std::fprintf(stderr, "scene: no sound named %s\n", name.c_str());
        }
    } else if (services.audio != nullptr && services.assets != nullptr && !name.empty()) {
        std::vector<std::uint8_t> bytes;
        if (services.assets->ReadFile(name + ".wav", bytes) || services.assets->ReadFile(name + ".ogg", bytes)) {
            std::string error;
            handle = services.audio->LoadSoundFromMemory(bytes.data(), bytes.size(), error);
            if (handle.id == 0) {
                std::fprintf(stderr, "scene: sound %s: %s\n", name.c_str(), error.c_str());
            }
        } else {
            std::fprintf(stderr, "scene: no sound named %s\n", name.c_str());
        }
    }
    loaded[sound.id] = handle;
    return handle;
}

bool Scene::Impl::StartSound(Scene& scene, flecs::entity entity) {
    SoundSource* source = entity.try_get_mut<SoundSource>();
    if (source == nullptr) {
        return false;
    }
    source->started = true;
    if (services.audio == nullptr) {
        return false;
    }
    const SoundHandle sound = GetSound(source->sound, scene.GetAssetName(source->sound), source->streamed);
    if (sound.id == 0) {
        return false;
    }
    PlaySettings settings;
    settings.group = source->group < SoundGroup::Count ? source->group : SoundGroup::Effects;
    settings.pitch = std::clamp(source->pitch, 0.01f, 100.0f);
    settings.volume = source->volume;
    settings.loop = source->loop;
    settings.positional = source->positional;
    const WorldTransform* place = entity.try_get<WorldTransform>();
    settings.position = place != nullptr ? place->position : glm::dvec3(0.0);
    settings.reference_distance = source->reference_distance;
    settings.max_distance = source->max_distance;
    settings.delay_by_distance = source->delay_by_distance;
    const auto old = voices.find(entity.id());
    if (old != voices.end()) {
        services.audio->Stop(old->second);
    }
    voices[entity.id()] = services.audio->Play(sound, settings);
    return true;
}

void Scene::Impl::ComputeWorldTransform(flecs::entity entity, const Transform& local, const WorldTransform* parent, WorldTransform& out) {
    if (parent == nullptr) {
        out.position = local.position;
        out.rotation = local.rotation;
        out.scale = local.scale;
        return;
    }
    const AttachToJoint* attach = entity.try_get<AttachToJoint>();
    if (attach != nullptr && attach->joint >= 0) {
        const auto player = players.find(entity.parent().id());
        if (player != players.end()) {
            const std::vector<glm::mat4>& joints = player->second->GetJointModelMatrices();
            if (static_cast<size_t>(attach->joint) < joints.size()) {
                const WorldTransform joint = FromMatrix(joints[static_cast<size_t>(attach->joint)]);
                out = Compose(Compose(*parent, joint.position, joint.rotation, joint.scale), local.position, local.rotation, local.scale);
                return;
            }
        }
    }
    out = Compose(*parent, local.position, local.rotation, local.scale);
}

void Scene::Impl::CreateParts(Scene& scene) {
    PhysicsWorld* physics = services.physics;
    if (physics != nullptr) {
        bodies_query.each([&](flecs::entity entity, const RigidBody& body, const Collider& collider, const WorldTransform& place) {
            if (entity.parent() && entity.parent().has<Transform>()) {
                return;  // only entities without a scene parent
            }
            BodySettings settings;
            settings.position = place.position;
            settings.rotation = place.rotation;
            settings.dynamic = body.kind == RigidBodyKind::Dynamic;
            settings.mass = body.mass;
            settings.friction = body.friction;
            settings.bounciness = body.bounciness;
            settings.velocity = body.velocity;
            const glm::vec3 scale = glm::abs(place.scale);
            const float across = std::max(scale.x, scale.z);
            BodyHandle handle;
            switch (collider.shape) {
            case ColliderShape::Box:
                handle = physics->AddBox(collider.half_size * scale, settings);
                break;
            case ColliderShape::Sphere:
                handle = physics->AddSphere(collider.radius * std::max(across, scale.y), settings);
                break;
            case ColliderShape::Capsule:
                handle = physics->AddCapsule(collider.half_height * scale.y, collider.radius * across, settings);
                break;
            case ColliderShape::Cylinder:
                handle = physics->AddCylinder(collider.half_height * scale.y, collider.radius * across, settings);
                break;
            case ColliderShape::Mesh: {
                const LoadedModel* model = scene.GetModel(entity);
                if (model == nullptr) {
                    break;
                }
                std::vector<glm::vec3> points;
                std::vector<std::uint32_t> indices;
                for (const ModelInstance& instance : model->model.instances) {
                    const ModelMesh& mesh = model->model.meshes[static_cast<size_t>(instance.mesh_index)];
                    const std::uint32_t first = static_cast<std::uint32_t>(points.size());
                    for (const MeshVertex& vertex : mesh.vertices) {
                        points.push_back(place.scale * glm::vec3(instance.transform * glm::vec4(vertex.position, 1.0f)));
                    }
                    for (const std::uint32_t index : mesh.indices) {
                        indices.push_back(first + index);
                    }
                }
                if (points.empty()) {
                    break;
                }
                if (settings.dynamic) {
                    handle = physics->AddConvexHull(points.data(), static_cast<int>(points.size()), settings);
                } else {
                    handle = physics->AddMesh(points.data(), static_cast<int>(points.size()), indices.data(), static_cast<int>(indices.size()),
                                              settings);
                }
                break;
            }
            }
            entity.set<PhysicsLink>(PhysicsLink{handle.id, 0});
        });
        characters_query.each([&](flecs::entity entity, const CharacterController& controller, const WorldTransform& place) {
            if (entity.parent() && entity.parent().has<Transform>()) {
                return;
            }
            CharacterSettings settings;
            settings.position = place.position;
            settings.height = controller.height;
            settings.radius = controller.radius;
            settings.max_slope_degrees = controller.max_slope_degrees;
            settings.step_height = controller.step_height;
            settings.jump_speed = controller.jump_speed;
            entity.set<PhysicsLink>(PhysicsLink{0, physics->AddCharacter(settings).id});
        });
    }
    animators_query.each([&](flecs::entity entity, Animator&) {
        if (players.count(entity.id()) == 0) {
            const LoadedModel* model = scene.GetModel(entity);
            if (model != nullptr && model->animations != nullptr) {
                GetPlayer(scene, entity);
            }
        }
    });
    sounds_query.each([&](flecs::entity entity, SoundSource& source) {
        if (source.play_on_start && !source.started && services.audio != nullptr) {
            StartSound(scene, entity);
            source.started = true;
        }
    });
}

void Scene::Impl::StepPhysics(float delta) {
    PhysicsWorld* physics = services.physics;
    if (physics == nullptr) {
        return;
    }
    character_input_query.each([&](CharacterController& controller, const PhysicsLink& link) {
        if (link.character != 0) {
            physics->SetCharacterInput(CharacterHandle{link.character}, controller.walk_velocity, controller.jump);
            controller.jump = false;
        }
    });
    if (services.step_physics) {
        physics->Step(delta);
    }
    dynamic_query.each([&](Transform& transform, RigidBody& body, const PhysicsLink& link) {
        if (link.body != 0 && body.kind == RigidBodyKind::Dynamic) {
            const BodyHandle handle{link.body};
            transform.position = physics->GetPosition(handle);
            transform.rotation = physics->GetRotation(handle);
            body.velocity = physics->GetVelocity(handle);
        }
    });
    character_output_query.each([&](Transform& transform, CharacterController& controller, const PhysicsLink& link) {
        if (link.character != 0) {
            const CharacterHandle handle{link.character};
            transform.position = physics->GetCharacterPosition(handle);
            controller.on_ground = physics->IsCharacterOnGround(handle);
            controller.velocity = physics->GetCharacterVelocity(handle);
        }
    });
}

void Scene::Impl::Animate(float delta) {
    animators_query.each([&](flecs::entity entity, Animator& animator) {
        const auto player = players.find(entity.id());
        if (player == players.end()) {
            return;
        }
        player->second->SetState(ToState(animator));
        player->second->Update(delta);
        FromState(player->second->GetState(), animator);
    });
}

void Scene::Impl::UpdateSound(Scene& scene, float delta) {
    AudioSystem* audio = services.audio;
    if (audio == nullptr) {
        return;
    }
    for (auto voice = voices.begin(); voice != voices.end();) {
        const flecs::entity entity = world.entity(voice->first);
        const WorldTransform* place = entity.is_alive() ? entity.try_get<WorldTransform>() : nullptr;
        if (place == nullptr || !audio->IsPlaying(voice->second)) {
            voice = voices.erase(voice);
            continue;
        }
        audio->SetVoicePosition(voice->second, place->position);
        if (const SoundSource* source = entity.try_get<SoundSource>()) {
            audio->SetVoiceVolume(voice->second, source->volume);
            audio->SetVoicePitch(voice->second, std::clamp(source->pitch, 0.01f, 100.0f));
        }
        ++voice;
    }
    Camera camera;
    if (scene.GetCamera(camera)) {
        audio->SetListener(camera.position, glm::vec3(glm::normalize(camera.target - camera.position)), camera.up);
    }
    audio->Update(delta);
}

void Scene::Impl::CreateSystems(Scene& scene) {
    const auto world_transforms = [this](flecs::entity entity, const Transform& local, const WorldTransform* parent, WorldTransform& out) {
        ComputeWorldTransform(entity, local, parent, out);
    };
    systems.push_back(world.system<const Transform, const WorldTransform*, WorldTransform>("poligon_scene_world_transforms_before")
                          .term_at(1)
                          .parent()
                          .cascade()
                          .kind(flecs::PreUpdate)
                          .each(world_transforms));
    systems.push_back(world.system("poligon_scene_create_parts").kind(flecs::PreUpdate).run([this, &scene](flecs::iter& it) {
        while (it.next()) {
        }
        CreateParts(scene);
    }));
    CreatePartSystems(scene);
    systems.push_back(world.system("poligon_scene_physics").kind(flecs::PostUpdate).run([this](flecs::iter& it) {
        const float delta = it.delta_time();
        while (it.next()) {
        }
        StepPhysics(delta);
    }));
    systems.push_back(world.system("poligon_scene_animation").kind(flecs::PostUpdate).run([this](flecs::iter& it) {
        const float delta = it.delta_time();
        while (it.next()) {
        }
        Animate(delta);
    }));
    systems.push_back(world.system<const Transform, const WorldTransform*, WorldTransform>("poligon_scene_world_transforms_after")
                          .term_at(1)
                          .parent()
                          .cascade()
                          .kind(flecs::PostUpdate)
                          .each(world_transforms));
    CreateLastPartSystems(scene);
    systems.push_back(world.system("poligon_scene_sound").kind(flecs::PostUpdate).run([this, &scene](flecs::iter& it) {
        const float delta = it.delta_time();
        while (it.next()) {
        }
        UpdateSound(scene, delta);
    }));

    observers.push_back(world.observer<const PhysicsLink>().event(flecs::OnRemove).each([this](const PhysicsLink& link) {
        if (services.physics == nullptr) {
            return;
        }
        if (link.body != 0) {
            services.physics->RemoveBody(BodyHandle{link.body});
        }
        if (link.character != 0) {
            services.physics->RemoveCharacter(CharacterHandle{link.character});
        }
    }));
    observers.push_back(world.observer<const SceneEntity>().event(flecs::OnRemove).each([this](flecs::entity entity, const SceneEntity&) {
        bases.erase(entity.id());
        made_order.erase(entity.id());
    }));
    observers.push_back(world.observer<const Animator>().event(flecs::OnRemove).each([this](flecs::entity entity, const Animator&) {
        players.erase(entity.id());
    }));
    observers.push_back(world.observer<const SoundSource>().event(flecs::OnRemove).each([this](flecs::entity entity, const SoundSource&) {
        const auto voice = voices.find(entity.id());
        if (voice != voices.end()) {
            if (services.audio != nullptr) {
                services.audio->Stop(voice->second);
            }
            voices.erase(voice);
        }
    }));
}

} // namespace poligon
