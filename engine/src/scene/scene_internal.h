#pragma once

// The Scene's state beside the flecs world (scene.cpp: systems; scene_text.cpp: levels and prefabs).

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "poligon/animation/animation.h"
#include "poligon/audio/audio.h"
#include "poligon/render/renderer.h"
#include "poligon/scene/scene.h"

namespace poligon {

// One "entity ... end" block of a level or a prefab, read but not made yet.
struct EntityBlock {
    int line = 0;
    std::string name;
    std::string prefab;
    std::vector<std::pair<int, std::string>> lines;  // component lines
    std::vector<EntityBlock> children;
};

struct Scene::Impl {
    explicit Impl(flecs::world& world);

    flecs::world& world;
    SceneServices services;
    std::vector<flecs::entity_t> components;
    std::map<std::string, MemberDescription> descriptions;
    std::map<std::uint64_t, std::string> asset_names;
    std::map<std::uint64_t, const LoadedModel*> models;
    std::map<std::uint64_t, SoundHandle> sounds;
    std::map<flecs::entity_t, std::unique_ptr<AnimationPlayer>> players;
    std::map<flecs::entity_t, VoiceHandle> voices;
    PrefabSource prefab_source;
    MeshHandle cube_mesh;
    MeshHandle plane_mesh;
    std::map<std::string, EntityBlock> prefabs;
    // The order entities were made in (flecs reuses the numbers of deleted ones, so the numbers
    // themselves do not keep it): levels are written in this order.
    std::map<flecs::entity_t, std::uint64_t> made_order;
    std::uint64_t next_order = 0;
    std::uint64_t GetOrder(flecs::entity entity) const;

    std::vector<flecs::system> systems;
    std::vector<flecs::observer> observers;
    flecs::query<const SceneEntity> scene_entities;
    flecs::query<const ModelRenderer> models_query;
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
    SoundHandle GetSound(AssetRef sound, const std::string& name);
    bool StartSound(Scene& scene, flecs::entity entity);
    void ComputeWorldTransform(flecs::entity entity, const Transform& local, const WorldTransform* parent, WorldTransform& out);
    void CreateParts(Scene& scene);
    void StepPhysics(float delta);
    void Animate(float delta);
    void UpdateSound(Scene& scene, float delta);
};

} // namespace poligon
