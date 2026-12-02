#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "poligon/audio/audio.h"
#include "poligon/core/color.h"
#include "poligon/core/math.h"
#include "poligon/ecs/ecs.h"

namespace poligon {

class AssetLibrary;
class AudioSystem;
class NavMesh;
class PhysicsWorld;
class Renderer;
struct Camera;
struct LoadedModel;

// The scene: a layer over the engine's modules in which a game says what there is (an entity
// with a model, a body, a light, a sound) instead of calling the modules itself every tick and
// every frame. The scene's systems then draw, simulate, animate and play what there is. It is
// a layer on top: everything below it (Renderer, PhysicsWorld, AnimationPlayer, AudioSystem)
// stays as it is and can still be used directly, beside a scene or without one.
//
// Entities are flecs entities, so the scene's state is in the state dump and the state hash
// like the rest of a game's state. The scene's components are plain values with registered
// members; what cannot be a value (a body in the physics world, an animation player, a voice)
// is kept by the Scene beside the world and found by entity.
//
//     flecs::world world;
//     poligon::RegisterEngineTypes(world);
//     poligon::Scene scene(world, {&renderer, &assets, &physics, &audio});
//     flecs::entity crate = scene.CreateEntity("crate");
//     crate.set(poligon::Transform({0.0, 3.0, 0.0}));
//     crate.set(poligon::ModelRenderer{scene.GetAssetRef("props/crate")});
//     crate.set(poligon::RigidBody{poligon::RigidBodyKind::Dynamic});
//     crate.set(poligon::Collider{});
//     // every tick:
//     world.progress(tick.delta_seconds);  // the scene's systems run in it
//     // every frame:
//     renderer.BeginFrame(...);
//     scene.Draw(renderer);
//     renderer.EndFrame();
//
// Hierarchy: an entity with a flecs parent (child_of) is placed relative to it. A child with
// AttachToJoint is placed relative to a joint of its parent's model (a rifle in a hand).

// --- Components ---
//
// poligon::Transform (poligon/core/math.h) is the scene's placement component: where an entity
// is relative to its parent, or in the world for an entity without one.

// Where an entity is in the world, worked out by the scene from the Transforms up its parents
// before and after the game's systems (phases PreUpdate and PostUpdate). Read it, never set it:
// it is not saved in levels.
struct WorldTransform {
    glm::dvec3 position{0.0};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};

    Transform ToTransform() const { return Transform(position, rotation, scale); }
    // The direction the entity faces (its local -Z, as a camera looks), its right (+X) and up (+Y).
    glm::vec3 GetForward() const { return rotation * glm::vec3(0.0f, 0.0f, -1.0f); }
    glm::vec3 GetRight() const { return rotation * glm::vec3(1.0f, 0.0f, 0.0f); }
    glm::vec3 GetUp() const { return rotation * glm::vec3(0.0f, 1.0f, 0.0f); }
};

// An asset by name, as a value: a 64-bit hash of the name (Scene::GetAssetRef), so that a
// component holding it can be dumped and compared. The Scene keeps the names; levels and
// prefabs write the name.
struct AssetRef {
    std::uint64_t id = 0;  // 0 = none
};

// Another entity, as a value in a component: the button that opens a door, the target of a turret. In the
// editor an entity is dragged onto it; levels and prefabs write where it is, from the holder on ("./lid",
// "../key") when both are under the same entity at the top, else from the top ("gate/button"). Renaming or
// moving the entity breaks nothing. In a system:
//     .each([](flecs::entity entity, Door& door) { const flecs::entity button = door.button.Get(entity.world()); if (button) ... })
struct EntityRef {
    std::uint64_t id = 0;  // the entity's; 0 = none

    // The entity, or 0 when there is none (any more).
    flecs::entity Get(const flecs::world& world) const;
};

// A cooked model drawn where the entity is: its meshes, posed by the entity's Animator if it
// has one.
struct ModelRenderer {
    AssetRef model;
    bool visible = true;
};

enum class BasicShape {
    Cube,   // 1 x 1 x 1 m around the entity (a Box collider's default size)
    Plane,  // 1 x 1 m, flat, facing up
    Sphere,  // 1 m across
};

// A plain shape in one color where the entity is, scaled by its Transform: for trying things out
// before there are models, for tests, and as a stand-in in the editor.
struct ShapeRenderer {
    BasicShape shape = BasicShape::Cube;
    Color color{0.8f, 0.8f, 0.8f, 1.0f};
    bool visible = true;
};

// Materials (poligon/assets/material_asset.h) over what the entity draws: each over a part of its model (a
// material of the model by name, spaces as _, or #N; none: all of it), in this order. Over a
// ShapeRenderer they are all over the whole shape, whose color stays when no material sets one.
struct MaterialOverride {
    AssetRef material;
    AssetRef part;
    AssetRef material_2;
    AssetRef part_2;
    AssetRef material_3;
    AssetRef part_3;
    AssetRef material_4;
    AssetRef part_4;
};

// Plays the clips of the entity's model (ModelRenderer): the state of an AnimationPlayer
// (poligon/animation/animation.h, AnimationPlayerState) as a component, so that the dump and the
// hash cover it and a game sets it as any other value. Scene::PlayAnimation starts a clip by name.
// Levels and prefabs write clips by name. Layers above the first are not in the scene yet: a game
// that needs them uses an AnimationPlayer of its own.
struct Animator {
    int clip = -1;  // -1 = the rest pose
    float time = 0.0f;
    float speed = 1.0f;
    bool loop = true;
    int fading_clip = -1;
    float fading_time = 0.0f;
    float fading_speed = 1.0f;
    bool fading_loop = true;
    float fade_seconds = 0.0f;
    float fade_elapsed = 0.0f;
};

// Places the entity at a joint of its parent's model (the parent's Animator poses it): a rifle in
// a hand, the camera at the eyes. The entity's Transform is then relative to the joint. Levels
// and prefabs write the joint by name; joints no vertex follows are kept by the asset list's
// "keep_joint" (docs/en/animation.md).
struct AttachToJoint {
    int joint = -1;
};

enum class RigidBodyKind {
    Static,   // never moves: ground, walls, rocks
    Dynamic,  // falls and is pushed; the physics world moves the entity
};

// A body in the physics world, of the shape the entity's Collider gives. A dynamic body moves
// its entity: the scene copies the body's place into the Transform (and its velocity here) after
// every step, so set a dynamic body's place and speed through the Scene (SetBodyPosition,
// SetBodyVelocity, AddImpulse), not by writing them. Only entities without a parent get a body.
struct RigidBody {
    RigidBodyKind kind = RigidBodyKind::Static;
    float mass = 10.0f;        // kilograms, dynamic only
    float friction = 0.5f;
    float bounciness = 0.0f;
    glm::vec3 velocity{0.0f};  // dynamic: the speed at the start, then the body's own
};

enum class ColliderShape {
    Box,       // half_size
    Sphere,    // radius
    Capsule,   // radius, half_height (of the straight part, along Y)
    Cylinder,  // radius, half_height
    Mesh,      // the triangles of the entity's model (static bodies), or their convex hull (dynamic)
};

// The shape of the entity's RigidBody, centered on the entity, scaled by its Transform's scale
// when the body is made.
struct Collider {
    ColliderShape shape = ColliderShape::Box;
    glm::vec3 half_size{0.5f};
    float radius = 0.5f;
    float half_height = 0.5f;
};

// A walking character in the physics world (PhysicsWorld::AddCharacter): an upright capsule
// whose feet are at the entity's place. The game sets walk_velocity and jump every tick; the
// scene moves the character and copies where it is into the Transform after the step. Only
// entities without a parent.
struct CharacterController {
    float height = 1.8f;
    float radius = 0.3f;
    float max_slope_degrees = 50.0f;
    float step_height = 0.4f;
    float jump_speed = 4.5f;
    glm::vec3 walk_velocity{0.0f};  // meters per second, in the world; set by the game
    bool jump = false;              // set by the game; cleared by the scene once used
    bool on_ground = false;         // set by the scene
    glm::vec3 velocity{0.0f};       // set by the scene
};

enum class LightKind {
    Point,
    Spot,  // shines along the entity's forward direction (local -Z)
};

// A point or spot light at the entity (Renderer::DrawLight; see PointLight and SpotLight).
struct Light {
    LightKind kind = LightKind::Point;
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
    float inner_angle_degrees = 15.0f;
    float outer_angle_degrees = 25.0f;
    bool shadows = false;
};

// A sound at the entity (a "sound" asset, see docs/en/audio.md), following it as it moves.
// It starts by itself once when the entity is first seen (play_on_start) or by
// Scene::PlaySound; `started` says that it has.
struct SoundSource {
    AssetRef sound;
    float volume = 1.0f;
    bool loop = false;
    bool play_on_start = true;
    bool positional = true;
    float reference_distance = 1.0f;
    float max_distance = 800.0f;
    bool delay_by_distance = false;
    bool started = false;  // set by the scene
    SoundGroup group = SoundGroup::Effects;  // whose volume it follows (AudioSystem::SetGroupVolume)
    // How fast and high it plays (PlaySettings::pitch); volume and pitch may be changed while it plays.
    float pitch = 1.0f;
    // Read from its file while it plays, not decoded at once: music, long ambience (AudioSystem::LoadStreamedSound).
    bool streamed = false;
};

// A camera at the entity, looking along its forward direction (local -Z). The scene's camera is
// the first active one (Scene::GetCamera); the sound listener follows it.
struct CameraComponent {
    float vertical_fov_degrees = 60.0f;
    float near_plane = 0.1f;
    float far_plane = 1000.0f;
    bool active = true;
};

// Tag: the entity belongs to the scene (made by CreateEntity, Spawn or a level); only such
// entities are saved into a level.
struct SceneEntity {};

// A way through the world: the entity's children are its points, in their order. Scene::GetPathPoints.
struct Path {
    bool closed = false;
    bool smooth = false;
};

// Moves the entity along a Path, named by its entity's path in the level (Scene::FindEntityByPath).
struct PathFollower {
    AssetRef path;
    float speed = 2.0f;
    bool loop = true;
    bool turn = true;
    bool moving = true;
    float distance = 0.0f;
};

// Walks to a place by the level's navigation mesh (poligon/world/navigation.h; "navmesh FILE" in the level):
// with a CharacterController as it walks, otherwise by its Transform. For entities without a parent.
struct NavAgent {
    glm::dvec3 target{0.0};
    float speed = 2.0f;
    float stop_distance = 0.3f;
    bool active = true;
    bool turn = true;
    bool arrived = false;    // set by the scene
    bool reachable = false;  // set by the scene
};

enum class TriggerShape {
    Box,     // half_size
    Sphere,  // radius
};

// A space that notices characters and dynamic bodies by their middles: who is inside, who came in and went
// out this tick (and Scene::SetTriggerHandler).
struct Trigger {
    TriggerShape shape = TriggerShape::Box;
    glm::vec3 half_size{1.0f};
    float radius = 1.0f;
    bool characters = true;
    bool bodies = true;
    int inside = 0;   // set by the scene
    int entered = 0;  // set by the scene
    int left = 0;     // set by the scene
};

// Particles around the entity (poligon/world/particles.h). They are drawn only: not in the state hash.
struct ParticleSource {
    AssetRef texture;
    float rate = 20.0f;
    int max_particles = 500;
    float lifetime = 2.0f;
    float lifetime_variation = 0.3f;
    glm::vec3 box_size{0.2f};
    glm::vec3 velocity{0.0f, 1.0f, 0.0f};
    glm::vec3 velocity_variation{0.3f};
    glm::vec3 acceleration{0.0f};
    float drag = 0.0f;
    float start_size = 0.2f;
    float end_size = 0.6f;
    Color start_color{0.8f, 0.8f, 0.8f, 0.6f};
    Color end_color{0.8f, 0.8f, 0.8f, 0.0f};
    float rotation_speed = 0.5f;
    float stretch = 0.0f;
    bool additive = false;
    bool lit = true;
    bool emitting = true;
    int seed = 0;
};

// Tag: the entity was made by its parent's prefab; saving the parent's level makes it again
// from the prefab, so of it only what is changed is saved.
struct FromPrefab {};

// An EntityRef that points at nothing though it should: the member ("Door.button") and what a level says of
// it; "" when the entity was deleted since.
struct LostEntityRef {
    flecs::entity holder;
    std::string member;
    std::string text;
};

// A component an entity has without one it needs (Scene::RequireComponent).
struct MissingComponent {
    std::string component;
    std::string needed;
};

// One thing that is changed of what a prefab made: of which entity, and how, as a level has it
// ("Transform.position 0 1 0", "without_component X", "without_child key", "entity coins" for one added).
struct PrefabChange {
    flecs::entity entity;
    std::string text;
};

// The prefab a scene entity was made from (Scene::Spawn, or "prefab NAME" in a level).
struct PrefabInstance {
    AssetRef prefab;
};

// Links to what the scene made for an entity in other modules (ids of bodies and characters in
// the physics world). Kept as values so that the dump shows them; not saved in levels.
struct PhysicsLink {
    std::uint32_t body = 0;
    std::uint32_t character = 0;
};

// What the scene works with. Each may be null: without a renderer and assets nothing is drawn
// or loaded (models, clips and sounds by name are then errors); without physics, RigidBody and
// CharacterController do nothing; without audio, SoundSource does nothing.
struct SceneServices {
    Renderer* renderer = nullptr;
    AssetLibrary* assets = nullptr;
    PhysicsWorld* physics = nullptr;
    AudioSystem* audio = nullptr;
    // The scene steps the physics world once a tick, in PostUpdate (PhysicsWorld::Step). Turn it
    // off when the game steps it itself.
    bool step_physics = true;
};

// Where prefabs come from: their text, by name ("animals/deer"). Return false when there is none.
using PrefabSource = std::function<bool(const std::string& name, std::string& text)>;

// Where materials come from (poligon/assets/material_asset.h).
using MaterialSource = std::function<bool(const std::string& name, std::string& text)>;

// The prefab source that reads FOLDER/NAME.prefab.
PrefabSource MakePrefabFolderSource(const std::string& folder);

// What a component or a member is (Scene::Describe); for numbers the range they should lie in, when
// minimum < maximum.
struct MemberDescription {
    std::string text;
    double minimum = 0.0;
    double maximum = 0.0;
};

class Scene {
public:
    // Registers the scene's components and creates its systems, so make it right after the world
    // (after RegisterEngineTypes) and before the game creates systems of its own or deletes any
    // entity (rule 3 of docs/en/ecs.md). It must be destroyed before the world and the services.
    Scene(flecs::world& world, const SceneServices& services);
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    flecs::world& GetWorld() const;
    const SceneServices& GetServices() const;

    // A game's own component, saved in levels and prefabs and shown in the editor like the
    // scene's own: its members must be registered (world.component<T>().member...), with
    // numbers, bools, enums, glm vectors, Color, AssetRef, EntityRef or structs of these.
    //     scene.RegisterComponent<Deer>();
    template <typename T>
    void RegisterComponent() {
        RegisterComponentId(world_.component<T>().id());
    }
    void RegisterComponentId(flecs::entity_t component);
    // The components levels and prefabs may hold, in the order they are written.
    const std::vector<flecs::entity_t>& GetComponents() const;
    // Says what a component ("Deer") or a member ("Deer.speed") is: the editor's tooltips, and what an
    // agent is told by its "describe". The editor refuses numbers out of the range; levels do not.
    void Describe(const std::string& path, const std::string& text, double minimum = 0.0, double maximum = 0.0);
    const MemberDescription* FindDescription(const std::string& path) const;  // nullptr: none
    // Says that a component does nothing without another on the same entity ("Player", "CharacterController").
    // The editor adds what is needed with it, does not take it away before, and the level check names what
    // is missing. Code that adds components itself adds both.
    void RequireComponent(const std::string& component, const std::string& required);
    std::vector<std::string> GetRequiredComponents(const std::string& component) const;
    std::vector<MissingComponent> FindMissingComponents(flecs::entity entity) const;
    // Which of an entity's components need this one.
    std::vector<std::string> FindComponentsNeeding(flecs::entity entity, const std::string& component) const;
    flecs::entity_t FindComponentByName(const std::string& name) const;  // of GetComponents; 0: none

    // --- Entities ---

    // A new scene entity with a Transform at the origin; `name` may be empty. Names are optional
    // and need not be unique; FindEntity gives the first.
    flecs::entity CreateEntity(const std::string& name = "");
    // An entity (and its children) from a prefab, placed at `transform`; nullptr-like (0) entity
    // and `error` when the prefab is missing or wrong.
    flecs::entity Spawn(const std::string& prefab, const Transform& transform, std::string& error, const std::string& name = "");
    // Deletes a scene entity, its children and what the scene made for them.
    void DestroyEntity(flecs::entity entity);
    // The first scene entity with this name, or 0.
    flecs::entity FindEntity(const std::string& name) const;
    // Every scene entity that a level would save (not those made by a prefab), parents before
    // their children, in the order they were made: the order of SaveEntities and of the editor's
    // tree.
    // With `with_prefab_children` also those prefabs made, which a level saves only as far as they are
    // changed.
    std::vector<flecs::entity> ListEntities(bool with_prefab_children = false) const;
    // The scene entities without a scene parent, and an entity's own children (not those its
    // prefab made), in that order.
    std::vector<flecs::entity> GetRoots() const;
    std::vector<flecs::entity> GetChildren(flecs::entity entity, bool with_prefab_children = false) const;
    // The prefab an entity was made from ("" for none).
    std::string GetPrefab(flecs::entity entity) const;
    // Names from the top down joined by / ("tower/flag"); an entity without a name is #N, the N-th such among
    // its siblings (those prefabs made too), from 0. 0 when there is none.
    flecs::entity FindEntityByPath(const std::string& path) const;
    std::string GetEntityPath(flecs::entity entity) const;
    // The entity a prefab made this one with: itself when it was made from a prefab at the top or by a
    // level, else the nearest above it; 0 when no prefab has to do with it.
    flecs::entity GetPrefabRoot(flecs::entity entity) const;
    // Whether the member ("Transform.position") of an entity differs from what its prefab gave it; and that
    // value as text (false when the prefab did not give the member).
    bool IsChangedFromPrefab(flecs::entity entity, const std::string& member_path) const;
    bool GetPrefabValue(flecs::entity entity, const std::string& member_path, std::string& value) const;
    // What is changed of an entity made from a prefab, and of its prefab's children. Where it stands is
    // not a change.
    std::vector<PrefabChange> GetPrefabChanges(flecs::entity entity) const;
    // Makes an entity and all the prefab made for it ordinary: they are saved whole from then on.
    void UnpackPrefab(flecs::entity entity);

    // Remakes what the scene made for the entity in other modules (its body, character, player,
    // voice) from its components, at the next tick: after a tool changed its Transform, Collider or
    // model by hand.
    void Refresh(flecs::entity entity);
    // Makes now what the scene would make at the start of the next tick: world places, then bodies,
    // characters and animation players of entities that have none. A game loading a save calls it after
    // ApplyEntities, so that PhysicsWorld::LoadState finds the bodies and characters it names.
    void CreateParts();

    // --- References to entities ---

    // An EntityRef of `holder` as levels have it ("-" for none), what such a text (or a path from the top)
    // means there, and the same as a value.
    std::string GetEntityRefText(flecs::entity holder, EntityRef ref) const;
    flecs::entity FindEntityByRefText(flecs::entity holder, const std::string& text) const;
    bool ReadEntityRef(flecs::entity holder, const std::string& text, EntityRef& ref, std::string& error);
    // A level may name an entity that is not there: the text is kept, and looked up again here.
    std::vector<LostEntityRef> FindLostEntityRefs() const;
    void ResolveEntityRefs();
    // Says on the error stream what of this and of RequireComponent is wrong; LoadSceneLevel does.
    void PrintProblems() const;

    // --- Assets ---

    AssetRef GetAssetRef(const std::string& name);  // also remembers the name
    std::string GetAssetName(AssetRef asset) const;  // "" when the name is not known
    // The model of an entity's ModelRenderer, loaded (nullptr without one, or without renderer
    // and assets, or when it cannot be loaded).
    const LoadedModel* GetModel(flecs::entity entity);
    const LoadedModel* GetModel(AssetRef model);
    // Loads every model the scene's entities name, on the loading threads (AssetLibrary::RequestModels
    // and FinishLoading). Levels call it; a game calls it after spawning many entities at once.
    bool LoadModels(std::string& error);

    // --- Animation, physics, sound ---

    // Starts a clip of the entity's model by name (Animator; see AnimationPlayer::Play).
    bool PlayAnimation(flecs::entity entity, const std::string& clip, float fade_seconds = 0.25f, bool loop = true);
    // Where each joint of the entity's model is in the model's space now
    // (AnimationPlayer::GetJointModelMatrices); empty without an Animator.
    const std::vector<glm::mat4>& GetJointModelMatrices(flecs::entity entity);
    void SetBodyPosition(flecs::entity entity, const glm::dvec3& position, const glm::quat& rotation);
    void SetBodyVelocity(flecs::entity entity, const glm::vec3& velocity);
    void AddImpulse(flecs::entity entity, const glm::vec3& impulse);
    void SetCharacterPosition(flecs::entity entity, const glm::dvec3& feet);
    bool PlaySound(flecs::entity entity);
    void StopSound(flecs::entity entity, float fade_seconds = 0.0f);

    // --- Drawing ---

    // The first active CameraComponent; false (camera unchanged) when there is none.
    bool GetCamera(Camera& camera) const;
    // Draws every visible model and light. Between Renderer::BeginFrame and EndFrame; changes
    // nothing in the world.
    void Draw(Renderer& renderer);

    // --- Levels and prefabs (text) ---
    //
    // Entities are written as blocks, one line per component member that is not its default
    // (or, for an entity made from a prefab, not the prefab's value); a component alone on a
    // line is there with its defaults; children are blocks inside their parent's:
    //
    //     entity hunter
    //         prefab characters/hunter
    //         Transform.position 12 0.5 -40
    //         Transform.rotation 0 0.383 0 0.924
    //         entity rifle
    //             AttachToJoint.joint AttachHandRight
    //             ModelRenderer.model weapons/rifle_243
    //         end
    //     end
    //
    // Values: numbers as in the render settings file (9 or 17 significant digits, exact when read
    // back), quaternions x y z w, bools 0 or 1, enums by name (Dynamic), assets by name, clips
    // and joints by name. An
    // unknown component or member, a bad value or a block without its end is an error naming the
    // line. A prefab file is "poligon-prefab 1" and one block; a block that names a prefab itself is a
    // variant of it. An entity made from a prefab may change what the prefab's children are like, take
    // children and components away, and have children of its own besides:
    //
    //     entity chest
    //         prefab props/chest
    //         without_component SoundSource
    //         child lid
    //             Transform.position 0 1.2 0
    //         end
    //         without_child key
    //         entity coins
    //             ...
    //         end
    //     end
    //
    // What it says of a child the prefab does not have (any more) is passed over with a message.

    void SetPrefabSource(PrefabSource source);
    // The points of a Path's entity in the world, curved ones with those between; fewer than two: no way.
    std::vector<glm::dvec3> GetPathPoints(flecs::entity path) const;
    // What NavAgents walk on; nullptr: they stand. The level's own is set when it is loaded (Application).
    void SetNavMesh(std::shared_ptr<const NavMesh> mesh);
    const NavMesh* GetNavMesh() const;
    std::shared_ptr<const NavMesh> GetSharedNavMesh() const;
    // Called after a tick's physics for everything that came into a Trigger or went out, in the order the
    // entities were made.
    void SetTriggerHandler(std::function<void(flecs::entity trigger, flecs::entity other, bool entered)> handler);
    // Moves the particles on; a system does it every tick (the editor, which runs no systems, calls it).
    void UpdateParticles(float delta);
    // Where MaterialOverride's materials come from (MakeMaterialFolderSource reads a folder).
    void SetMaterialSource(MaterialSource source);
    // Loads the materials entities use and that are not loaded yet, with their shaders and textures. Draw
    // shows what is loaded: call it before BeginFrame when MaterialOverride was set since the level was read
    // (Application does). What is wrong with a material is said once on the error stream (GetMaterialErrors).
    void LoadMaterials();
    // Reads materials anew at the next LoadMaterials: after their files or shaders were changed.
    void ForgetMaterials();
    // The errors of the materials in use, by the material's name.
    const std::map<std::string, std::string>& GetMaterialErrors() const;
    // The parts a MaterialOverride of the entity can name: its model's materials. Empty without a model.
    std::vector<std::string> GetMaterialParts(flecs::entity entity);
    // Reads prefabs anew when they are next needed: after their files were changed.
    void ForgetPrefabs();
    // Goes on with those known before ForgetPrefabs: one of the changed files does not read.
    void TakeBackPrefabs();
    // Makes the entities of the blocks in `lines` (each with its line number in the file); a
    // level's other lines are left in `rest`.
    // With `left_out`, a line the game's code does not know (a component or member that is gone, a value
    // of a type that is not its any more) is left out and named there instead of being an error: for
    // reading a level back after the game's code was changed.
    bool LoadEntities(const std::vector<std::pair<int, std::string>>& lines, std::string& error,
                      std::vector<std::pair<int, std::string>>* rest = nullptr, std::vector<std::string>* left_out = nullptr);
    bool LoadEntitiesFromText(const std::string& text, std::string& error);
    // The blocks of every scene entity without a scene parent (with their children inside).
    std::string SaveEntities() const;
    // --- Save games (poligon/core/save_file.h): the game chooses what it saves ---
    // The blocks of these entities, as a level has them (what differs from their prefab or the defaults,
    // references to entities by path), each with their children; an entity under a scene parent is
    // preceded by "parent PATH". With `components`, only those components of each entity and no children,
    // after a line "components A B".
    std::string SaveEntities(const std::vector<flecs::entity>& entities, const std::vector<std::string>& components) const;
    // Puts such text onto the scene as it is now. An entity the scene has at the block's path is changed in
    // place (it keeps its number, so others' references stay): every component the block names, or its
    // prefab gives it, is set to the prefab's value or its default and then to the block's lines; one the
    // block does not have is taken away; its own children are matched by name, made when missing and taken
    // away when the block has none of them, and what its prefab made is put back to the prefab's values and
    // the block's changes. With "components A B" only those components are touched. An entity the scene
    // does not have is made where its path says (from its prefab when it names one). References are read
    // by path once all is there. Errors name the line; what was put on before an error stays.
    bool ApplyEntities(const std::string& text, std::string& error);
    // One entity's block (with its children).
    std::string SaveEntity(flecs::entity entity) const;
    // The same with everything the prefab gave it written out, as of an entity without one.
    std::string SaveWholeEntity(flecs::entity entity) const;
    // An entity as a prefab's file, its own entity called `name`: without where it stands and how it is
    // turned. With `base` as a variant of that prefab: only what differs from it. Entities in it that are
    // made from prefabs stay so. Empty on an error.
    std::string MakePrefabText(flecs::entity entity, const std::string& name, const std::string& base, std::string& error);
    // Makes an ordinary entity, or one made from another prefab, one made from `prefab`, where it stands;
    // everything under it is made anew.
    bool TurnIntoPrefab(flecs::entity entity, const std::string& prefab, std::string& error);
    // Takes changes of an entity from its prefab back (GetPrefabChanges): one ("ShapeRenderer.color",
    // "SoundSource" for all of a component, "without_child key", "without_component X", "entity coins"), or
    // all with "", where it stands stays. What the prefab made is made anew: its children are other entities
    // afterwards.
    bool RevertToPrefab(flecs::entity entity, const std::string& change, std::string& error);
    // The file of the prefab (`prefab`) an entity is made from as it would be with that change of it, or
    // with all; the entity itself stays as it is, its children are made anew.
    std::string MakeAppliedPrefab(flecs::entity entity, const std::string& change, std::string& prefab, std::string& error);

    // Text of a component's members on `entity` that differ from `base` (its defaults or its
    // prefab's values), as lines "Component.member VALUE"; used by levels and the editor.
    std::vector<std::string> GetComponentLines(flecs::entity entity, flecs::entity_t component, bool only_changed) const;
    // The same lines of a component as it is when it is new.
    std::vector<std::string> GetDefaultLines(flecs::entity_t component) const;
    // Sets one member from text ("Transform.position", "1 2 3"); false and `error` when it is not
    // one or the value is wrong.
    bool SetMemberFromText(flecs::entity entity, const std::string& member_path, const std::string& value, std::string& error);

    // The scene's own state (engine/src/scene/scene_internal.h).
    struct Impl;

private:
    flecs::world& world_;
    std::unique_ptr<Impl> impl_;
};

// Splits a level file's text into its entity blocks (each line with its number) and the rest,
// in which the blocks' lines are left empty so that line numbers stay. LoadSceneLevel uses it;
// ParseLevel (poligon/world/level.h) reads the rest.
void SplitEntityBlocks(const std::string& text, std::string& rest, std::vector<std::pair<int, std::string>>& blocks);

} // namespace poligon
