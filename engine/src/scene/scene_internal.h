#pragma once

// The Scene's state beside the flecs world (scene.cpp: systems; scene_text.cpp: levels and prefabs).

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "poligon/animation/animation.h"
#include "poligon/assets/material_asset.h"
#include "poligon/audio/audio.h"
#include "poligon/render/renderer.h"
#include "poligon/scene/scene.h"
#include "poligon/world/navigation.h"
#include "poligon/world/particles.h"

namespace poligon {

inline std::uint64_t HashName(const std::string& name) {
    std::uint64_t hash = 14695981039346656037ull;  // FNV-1a
    for (const char c : name) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    return hash == 0 ? 1 : hash;
}

// One "entity ... end" block of a level or a prefab, read but not made yet.
struct EntityBlock {
    int line = 0;
    std::string name;
    std::string prefab;
    std::vector<std::pair<int, std::string>> lines;  // component lines
    std::vector<EntityBlock> children;
    // What is changed of what the prefab made: its children by name ("child NAME" blocks; `name` is the
    // child's), and what is taken away.
    std::vector<EntityBlock> changed_children;
    std::vector<std::string> without_children;
    std::vector<std::string> without_components;
};

// What a prefab gave an entity: saving the entity writes only what differs from it.
struct PrefabBase {
    std::map<std::string, std::string> values;  // "Component.member" -> its text
    std::set<std::string> components;
    std::vector<std::string> children;  // their keys
    std::vector<std::shared_ptr<PrefabBase>> of_children;  // and what the prefab gave them
    // What it is called in a level's text by the one it is a child of: its name, or #N, the N-th without one
    // that the prefab made. Empty for the entity made from a prefab itself.
    std::string key;
};

using PrefabBases = std::map<flecs::entity_t, std::shared_ptr<PrefabBase>>;

struct Scene::Impl {
    explicit Impl(flecs::world& world);

    flecs::world& world;
    SceneServices services;
    std::vector<flecs::entity_t> components;
    std::map<std::string, MemberDescription> descriptions;
    std::map<std::uint64_t, std::string> asset_names;
    // scene_refs.cpp
    std::map<std::uint64_t, std::string> lost_refs;  // EntityRefs whose entity is not there, as text
    bool keeps_lost_refs = false;                    // while a level or a prefab is read: they are no errors
    flecs::entity refs_within;                       // while a prefab is written: others are none
    std::map<std::string, std::vector<std::string>> required;  // component: those it needs
    EntityRef MakeLostRef(const std::string& text);
    bool HoldsRefs(flecs::entity_t type) const;
    void ForEachRef(const std::function<void(flecs::entity, const std::string&, EntityRef&)>& visit) const;
    // What points at something under `top`, which is about to be made anew, is kept as text (ResolveEntityRefs).
    void LoseRefsInto(const Scene& scene, flecs::entity top);
    std::map<std::uint64_t, const LoadedModel*> models;
    std::map<std::uint64_t, SoundHandle> sounds;
    std::map<std::uint64_t, SoundHandle> streamed_sounds;
    std::map<flecs::entity_t, std::unique_ptr<AnimationPlayer>> players;
    std::map<flecs::entity_t, VoiceHandle> voices;
    PrefabSource prefab_source;
    MeshHandle cube_mesh;
    MeshHandle plane_mesh;
    MeshHandle sphere_mesh;
    MaterialSource material_source;
    std::map<std::uint64_t, std::shared_ptr<const MaterialAsset>> materials;  // null: not there, or wrong
    std::map<std::string, std::string> material_errors;
    // What is drawn for a model (its id first; 0 for a shape) with a MaterialOverride's ids.
    using MadeKey = std::array<std::uint64_t, 9>;
    struct MadeMaterials {
        std::vector<Material> materials;
        bool sets_color = false;
    };
    std::map<MadeKey, MadeMaterials> made_materials;
    static MadeKey GetMadeKey(std::uint64_t model, const MaterialOverride& over);
    const MaterialAsset* GetMaterialAsset(Scene& scene, AssetRef material);
    std::string FindProblem(const LoadedModel* model, size_t index, const Material& material) const;
    std::map<std::string, EntityBlock> prefabs;
    std::map<std::string, EntityBlock> old_prefabs;  // before ForgetPrefabs
    std::map<std::string, std::shared_ptr<PrefabBase>> prefab_bases;  // what each prefab gives, once made
    PrefabBases bases;  // of every entity a prefab made or that was made from one
    // The order entities were made in (flecs reuses the numbers of deleted ones, so the numbers
    // themselves do not keep it): levels are written in this order.
    std::map<flecs::entity_t, std::uint64_t> made_order;
    std::uint64_t next_order = 0;
    std::uint64_t GetOrder(flecs::entity entity) const;

    std::vector<flecs::system> systems;
    std::vector<flecs::observer> observers;
    flecs::query<const SceneEntity> scene_entities;
    flecs::query<const ModelRenderer> models_query;
    flecs::query<const MaterialOverride> overrides_query;
    flecs::query<PathFollower, Transform> followers_query;
    flecs::query<NavAgent, Transform> agents_query;
    flecs::query<Trigger, const WorldTransform> triggers_query;
    flecs::query<const CharacterController, const WorldTransform> trigger_characters_query;
    flecs::query<const RigidBody, const WorldTransform> trigger_bodies_query;
    flecs::query<const ParticleSource, const WorldTransform> particles_query;
    std::shared_ptr<const NavMesh> nav_mesh;
    std::function<void(flecs::entity, flecs::entity, bool)> trigger_handler;
    std::map<flecs::entity_t, std::set<flecs::entity_t>> inside_triggers;
    std::map<flecs::entity_t, std::unique_ptr<ParticleEmitter>> emitters;
    std::map<std::uint64_t, TextureHandle> particle_textures;
    TextureHandle particle_dot;
    // scene_parts.cpp
    void RegisterParts();
    void DescribeParts();
    void CreatePartSystems(Scene& scene);
    void CreateLastPartSystems(Scene& scene);
    void FollowPaths(Scene& scene, float delta);
    void MoveAgents(float delta);
    void UpdateTriggers();
    void DrawParticles(Scene& scene, Renderer& renderer);
    flecs::query<const ModelRenderer, const WorldTransform> draw_query;
    flecs::query<const ShapeRenderer, const WorldTransform> shapes_query;
    flecs::query<const Light, const WorldTransform> lights_query;
    flecs::query<const CameraComponent, const WorldTransform> cameras_query;
    flecs::query<const RigidBody, const Collider, const WorldTransform> bodies_query;
    flecs::query<const CharacterController, const WorldTransform> characters_query;
    flecs::query<Animator> animators_query;
    flecs::query<SoundSource> sounds_query;
    flecs::query<CharacterController, const PhysicsLink> character_input_query;
    flecs::query<Transform, RigidBody, const PhysicsLink> dynamic_query;
    flecs::query<Transform, CharacterController, const PhysicsLink> character_output_query;

    void CreateSystems(Scene& scene);
    void DescribeOwnComponents();
    void Shutdown();
    flecs::entity MakeEntity(const std::string& name, flecs::entity parent);
    const LoadedModel* GetModel(AssetRef model, const std::string& name);
    AnimationPlayerState ToState(const Animator& animator) const;
    void FromState(const AnimationPlayerState& state, Animator& animator) const;
    AnimationPlayer& GetPlayer(Scene& scene, flecs::entity entity);
    SoundHandle GetSound(AssetRef sound, const std::string& name, bool streamed);
    bool StartSound(Scene& scene, flecs::entity entity);
    void ComputeWorldTransform(flecs::entity entity, const Transform& local, const WorldTransform* parent, WorldTransform& out);
    void CreateParts(Scene& scene);
    void StepPhysics(float delta);
    void Animate(float delta);
    void UpdateSound(Scene& scene, float delta);
};

} // namespace poligon
