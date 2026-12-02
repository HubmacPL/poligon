# Scene and Application

A layer over the engine's modules in which a game says what there is (an entity with a model, a body, a light, a sound, a camera) instead of calling the modules every tick and every frame; the scene's systems draw, simulate, animate and play it. `Application` and `RunApplication` start a whole game on it: window, renderer, flecs world, physics, sound, assets, input with recording and replay, the standard command line, the level, the loop and the results at the end.

Headers: `poligon/scene/scene.h`, `poligon/scene/scene_level.h`, `poligon/scene/application.h`. Library: `poligon_scene` (area `scene`, above every other area of the game side). Example: `examples/scene/scene`. Tests: `tests/scene/scene_test.cpp` (without a window), `tests/scene/scene_model_test.cpp` (cooked model, clip, joint, sound; both backends).

**State: built**; the editor ([editor.md](editor.md)) and game projects ([project.md](project.md)) stand on it.

## A layer, not a replacement

- Everything below stays as it is and can still be used directly, beside a scene or without one. `poligon_runtime` does not contain the scene: a game that wants it links `poligon_scene` (`poligon_engine`, for tools, tests and examples, has it). A game that does not builds and runs without it.
- Rule of the area: it only uses the modules below it and changes nothing in them.

## Entities and components

Entities are flecs entities ([ecs.md](ecs.md)), so the scene's state is in the state dump and the hash. Components are plain values with registered members:

| Component | What the scene does with it |
|---|---|
| `Transform` (`poligon/core/math.h`) | where the entity is relative to its parent (flecs `child_of`), or in the world |
| `WorldTransform` | worked out by the scene before (PreUpdate) and after (PostUpdate) the game's systems; read only, not saved |
| `ModelRenderer` | draws a cooked model by name (`AssetRef`), posed by the `Animator` |
| `ShapeRenderer` | draws a plain cube, plane or sphere in one color: for trying things out, tests, the editor |
| `Animator` | the state of an `AnimationPlayer` as a value; `Scene::PlayAnimation(entity, "walk")` |
| `AttachToJoint` | puts a child at a joint of its parent's model (a rifle in a hand, the camera at the eyes; joints no vertex follows are kept by `keep_joint`, [animation.md](animation.md)) |
| `RigidBody`, `Collider` | a static or dynamic body in the physics world (box, sphere, capsule, cylinder, or the model's triangles); a dynamic body moves its entity |
| `CharacterController` | a walking character: the game sets `walk_velocity` and `jump`, the scene moves it |
| `Light` | a point or spot light (spot along the entity's -Z) |
| `SoundSource` | a sound asset at the entity, following it; starts by itself or by `Scene::PlaySound`; its `group`, its `pitch` and `volume` (followed while it plays) and `streamed` (read from the file while it plays: music) |
| `Path`, `PathFollower` | a way through the world (the entity's children are its points; closed, smooth) and what moves along it |
| `NavAgent` | walks to a place around what is in the way by the level's navigation mesh: as a `CharacterController`, or by itself |
| `Trigger` | a box or sphere that notices characters and dynamic bodies coming in and going out: `inside`, `entered`, `left`, and `Scene::SetTriggerHandler` |
| `ParticleSource` | particles in a box around the entity (drawn only, not in the hash) |
| `MaterialOverride` | materials over what the entity draws (below) |
| `CameraComponent` | the first active one is the scene's camera (`Scene::GetCamera`); the listener follows it |

- An asset is held as `AssetRef`, a 64-bit hash of its name (`Scene::GetAssetRef`), so that a component stays a value; the scene keeps the names.
- Another entity is held as `EntityRef` (a turret's target, the door a button opens): the living entity's number, so renaming, moving or undoing breaks nothing; `ref.Get(world)` gives the entity, or 0 when there is none any more. Levels and prefabs write where it is: from the holder on (`./lid`, `../door`, `..`, `.`) when both are under the same entity at the top, so that copies and prefabs point at their own, else from the top (`gate/button`); `-` for none. A level that names one that is not there opens, keeps the text, says so on the error stream and in the level check (`Scene::FindLostEntityRefs`, `ResolveEntityRefs`). A prefab's file holds only what points inside it; what points outside stays a change of that one entity and cannot be applied to the prefab. An entity without a name is `#N` there, its place among its siblings. Example: `example_references`; test: `entity_ref_test`.
- What cannot be a value (a body, a character, an animation player, a voice) the scene keeps beside the world by entity; `PhysicsLink` shows the body and character ids in the dump. `Scene::Refresh(entity)` remakes them after a tool changed an entity by hand.
- Systems: `PreUpdate` world places, then making what is missing (bodies, characters, players; models are loaded by name; sounds that start by themselves). The game's systems run in `OnUpdate`. `PostUpdate`: characters' input, the physics step (`SceneServices::step_physics`), dynamic bodies and characters back into `Transform`, the animation players, world places again, sound positions, the listener and `AudioSystem::Update`.
- Bodies and characters only for entities without a scene parent. Dynamic bodies are moved through the scene (`SetBodyPosition`, `SetBodyVelocity`, `AddImpulse`, `SetCharacterPosition`), not by writing the components.
- `Scene::RequireComponent("Player", "CharacterController")`: the first does nothing without the second on the same entity. The editor adds it with the first and refuses to take it away before; the level check and a game's start name what is missing. Nothing is added while the game runs or a level is read.
- A game's own component joins levels, prefabs and the editor with `Scene::RegisterComponent<T>()` after its members are registered. `Scene::Describe("Deer.speed", text, minimum, maximum)` says what a component or a member is: the editor's tooltip and what its `describe` tells an agent; the scene's own are described in `scene_describe.cpp`. `GetDefaultLines` gives a component's members as they are when it is new.

## Levels and prefabs (text)

Entities are blocks in the level file ([assets.md](assets.md), "The level file"); `LoadSceneLevel` gives the level's own lines to `ParseLevel` and the blocks to the scene, `SaveSceneLevel` writes both:

```
entity hunter
    prefab characters/hunter
    Transform.position 12 0.5 -40
    entity rifle
        AttachToJoint.joint AttachHandRight
        ModelRenderer.model weapons/rifle_243
    end
end
```

- One line per member that differs from the component's default, or, for an entity made from a prefab, from the prefab's value; a component alone on a line is there with its defaults; children are blocks inside their parent's.
- Values as in the render settings file: numbers as short as reads back exactly, quaternions x y z w, bools 0 or 1, enums by name, assets, clips and joints by name. An unknown component or member, a bad value or a block without `end` is an error naming the line.
- A prefab is `NAME.prefab`: `poligon-prefab 1` and one block. `Scene::Spawn(prefab, transform, error)` makes one at run time. Where prefabs come from: `Scene::SetPrefabSource` (`MakePrefabFolderSource(folder)` reads a folder).
- **What an entity changes of its prefab**: `child NAME ... end` changes a child the prefab made (nested, also those of a prefab inside it; `#N` is the N-th child without a name), `without_child NAME` and `without_component NAME` take one away, `entity` blocks add children. What is said of a child the prefab does not have any more is passed over with a message.
- **Variants**: a prefab whose own entity says `prefab BASE` is BASE with its changes. **Nesting**: a prefab's children may be made from prefabs. A prefab that holds itself is an error.
- In code (`example_prefabs`): `GetPrefabChanges`, `IsChangedFromPrefab`, `GetPrefabValue`, `GetPrefabRoot`; `RevertToPrefab` and `MakeAppliedPrefab` take one change or all, `MakePrefabText` writes an entity as a prefab or as a variant, `TurnIntoPrefab` and `UnpackPrefab` do what they say, `ForgetPrefabs` makes changed files be read anew. Where the top entity stands and how it is turned is the level's and no change; its scale is one.
- Entity names are optional; flecs keeps them unique among siblings, so a taken name gets `_2`, `_3`.
- Save games: `SaveEntities(entities, components)` writes chosen entities as blocks, `ApplyEntities` puts them back in place, `CreateParts` makes bodies and characters at once ([save_games.md](save_games.md)).

## Materials (text)

A material is `NAME.material`, a surface by name (`poligon/assets/material_asset.h`; `example_materials`):

```
poligon-material 1
shader leaves
color 0.8 0.7 0.5 1
roughness 0.4
texture base_color bark/oak
parameter sway 0.03
```

- It holds only what it sets; the rest is the material it is put over. The values are those of `struct Material`; `texture` names a texture of the asset list (`-` for none), in the standard material `base_color`, `normal`, `orm`, `emissive` or `occlusion`, with a shader one of its own; `shader` is a cooked material shader ([shaders.md](shaders.md)) and `parameter` one of its parameters. `ParseMaterial` names the line of an error.
- The component `MaterialOverride` puts up to four materials over what an entity draws, in order: over a part of its model (a material of the model by name, spaces as `_`, or `#N`), over all of it, or over a ShapeRenderer. A model's own textures stay where a material names none, also under a shader with textures of the same names.
- `Scene::SetMaterialSource` (`MakeMaterialFolderSource(folder)`; `ApplicationConfig::material_folder`, a project's `materials`) says where they come from; `LoadMaterials` loads those in use, with shaders and textures (reading a level and `Application` call it); `ForgetMaterials` reads changed files again. What is wrong with one is said once and kept (`GetMaterialErrors`): the rest of it is applied.

## Application

```cpp
class Hunt : public poligon::Application {
    void OnSetUpInput(poligon::Input& input) override;   // actions and bindings
    void OnCreateWorld() override;                       // the game's components and systems
    void OnStart() override;                             // after the level is loaded
    void OnTick(const poligon::TickInfo& tick) override; // before the systems run
    void OnCamera(poligon::Camera& camera) override;     // change the scene's camera
    void OnDraw() override;                              // draw more, between BeginFrame and EndFrame
    void OnDebugWindows() override;                      // ImGui windows (never headless)
};
int main(int argc, char** argv) {
    poligon::ApplicationConfig config;
    config.name = "hunt";
    config.asset_paths = {"data/cooked"};
    config.level = "data/levels/reserve.level";
    config.prefab_folder = "data/prefabs";
    Hunt hunt;
    return poligon::RunApplication(hunt, config, argc, argv);
}
```

- `ApplicationConfig::ui_folder` (a project's `ui` folder): when it is there, the game has a user interface (`GetUi`, `GetUiActions`; [ui.md](ui.md)), its actions are added before `OnSetUpInput`, it takes the input every tick before `OnTick`, is drawn after `OnDraw`, and Escape is its "back" instead of ending the game.
- `ApplicationConfig::project` names the game's project file ([project.md](project.md)), which fills in the assets, level, prefabs and land left empty.
- Command line: the standard options ([game_loop.md](game_loop.md)) plus `--project PATH`, `--level PATH`, `--assets PATH;PATH`, `--land PATH` and the config's own (`ApplicationConfig::options`, read from `GetOptions().extra`). Paths of the config are relative to the program's folder, those on the command line to the current folder.
- At the end it prints `ticks=`, `frames=` (headless) and `state_hash=`, and writes `--dump-state`, `--dump-frame`, `--record` and `--hash-log`, as the toy game does.
- The look: `ApplicationConfig::render_settings`, the level's `render_settings` file, `--render-settings`, then `--quality`. Keys with a window: Escape quits, Tab hides the windows (render settings, frame stats, world, the game's), F the free camera.
- The level's things put by hand (`object` lines) are drawn and get a static body of their triangles, on the land (the lowest ground under the footprint's middle and corners, so that no corner hangs in the air) or at height 0 without one.
- A level that names a world has its land ([assets.md](assets.md), The level's land): `GetLand`. It is cooked into `ApplicationConfig::land_folder` (`--land PATH`) when out of date, drawn around the camera, with bodies around every dynamic body and character of the scene before each tick (by the game's state alone). Without a camera entity the view starts at the level's start. `Environment::wind_time` is game time.
- Everything is reachable: `GetRenderer`, `GetPhysics`, `GetAudio`, `GetAssets`, `GetInput`, `GetWorld`, `GetScene`, `GetLevel`.

## Navigation

`NavMesh` (`poligon/world/navigation.h`, on Recast and Detour): where a walker can go and the way from one place to another. `BuildNavMesh` makes it from triangles, tile by tile (48 m at the default cell of 0.25 m, at most 8192 tiles); the same triangles give the same bytes, and the same mesh the same ways, so agents are repeatable. The editor's `nav.build` makes `LEVEL.navmesh`, which the level names (`navmesh FILE`) and `Application` gives the scene (`Scene::SetNavMesh`). Test: `scene_parts_test`.

## A game inside another program

`GameSession` (`poligon/scene/game_session.h`) runs an `Application` tick by tick with the host's renderer and assets: what the editor's Play does. `Start` takes the game, its config and a level as text; `Tick` is one tick, `Draw` a picture by the game's camera or another, `GetInput().HoldAction` gives input, `GetLevelText` is everything as a level, to go on from. It has its own flecs world, physics and sound. After the same ticks from the same level its state hash is that of the game's program (`editor_build_test`: 120 ticks, the template's game with a walker, physics and scripts).

## Measured and checked

- `scene_test`: a crate from a prefab falls 3 m onto a static ground box and rests at 0.48 m (Jolt's convex radius); a character walks 1 m/s for 2 s (5 m to 6.98 m) on the ground; a light under the character follows it to 1e-9 m; the level written back has the crate as its prefab plus one line, `Collider` alone, the light's changed range only; read back and written again the text is the same; two scenes from it are identical after 90 ticks; a double read back is the same to the bit; errors name the line (unknown component, enum value, block without end, missing prefab); destroying an entity removes its body.
- `material_override_test` (both backends): materials read, written and refused with their line; over a sphere a color, a glow and one over another; a shader of the game's own with its default and a set parameter; the shader exchanged while in use (`AssetLibrary::ReloadMaterialShader`); a shader, a material and a parameter that are not there told.
- `prefab_test`: a level that changes, takes away and adds children of a prefab, of one inside it and of unnamed ones is written back the same and gives the same world; variants; an entity saved as a prefab and as a variant with a prefab in it; changes taken back and applied one by one and all at once; unpacking; a prefab that does not read. `prefab_commands_test`: the same through the editor.
- `scene_model_test` (both backends): the cooked arm's clip named in the level plays; the rifle stand-in on `grip` is at (9.753, 1.460, 0) half way, where the clip puts the joint (to 2e-3 m), keeping its own scale; clip, joint and model are written back by name; the looping sound 5 m in front of the camera is heard equally on both sides; drawn once.
- `example_scene`: the level of `examples/scene/scene` with a tower of two crates, a third dropped at tick 30 (rests at 2.49 m), a sign turned by the game's own `Spinner` component, a lamp and a camera.
- `example_scene_land`: a 512 m land with a lake cooked on the first run; a crate dropped from the level rests 0.51 m above the ground under it, a walker made at the start stands on the ground (0.02 m); two runs give the same state hash.

## Simplifications (named)

- The `Animator` plays layer 0 only and ignores root motion; a game that needs layers or root motion keeps an `AnimationPlayer` of its own for that entity.
- `RigidBody` is static or dynamic; no kinematic bodies (moved by the game, pushing others) yet.
- A trigger looks at middles, not at shapes. An agent asks for its way every tick (it keeps no state), and agents do not step aside for each other. Navigation meshes hold what stands still: static bodies (spheres, capsules and cylinders by their boxes), things put by hand, the land where it is not deeper than 0.7 m under water; not plants.
- A material goes over models and shapes of entities, not over plants, terrain, water or things put by hand. Over a model whose own material has a shader, one without a shader keeps that shader.
- A prefab's child keeps its name and its parent in a level (its name is how its changes are saved). A changed value of a nested prefab goes, on Apply, into the prefab around it, not into the nested one. Unpack takes everything apart, also prefabs inside.
- What a prefab gives is remembered per prefab, once (1000 of two entities: 265 ms with and without it, 806 ms when each remembered its own).
- Prefabs are read from a folder, not from the cooked assets or the archive.
- `Scene::LoadModels` loads with the loading threads but waits for them (no loading bar).
