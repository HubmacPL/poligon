# Skeletal animation

How a model bends: a skeleton of joints, a mesh whose vertices follow them, and clips that say how the joints move over time.

Headers: `poligon/animation/animation.h`, `poligon/animation/animation_build.h` (tool side), `poligon/assets/model.h`, `poligon/render/renderer.h`. Example: `examples/animation/animation`. Test: `tests/animation/skinning_render_test.cpp`.

## Terms

- **Joint** (bone): a point of the skeleton with a place relative to its parent joint. Moving a joint moves all joints below it.
- **Skinning**: each vertex of the mesh follows up to four joints, each with a weight; the weights add up to 1. When the joints move, the vertex goes to the weighted mix of where each joint would carry it.
- **Rest pose**: where the joints are when no animation plays. **Bind pose**: where they were when the mesh was attached to them. A joint's `inverse_bind` matrix takes a vertex from the mesh into that joint's space in the bind pose.
- **Pose**: one `JointTransform` (translation, rotation, scale relative to the parent) per joint.
- **Joint matrices**: one matrix per joint that takes a vertex from where it was modeled to where the posed joint puts it. This is what the graphics card needs.

## Data

- `Skeleton` is a list of `Joint`s; a parent always comes before its children. `Skeleton::FindJoint(name)` finds one by name.
- `AnimationClip` has a name, a duration in seconds and one `AnimationChannel` per moving joint, each with separate lists of translation, rotation and scale keys (time in seconds, value).
- `LoadModelFromFile` fills `Model::skeleton` and `Model::animations` when the file has a skinned mesh. The joints are the file's bones that some vertex follows (a weight above 0) plus every node above them in the file's tree. A joint of a skin that no vertex follows is left out, whatever the file lists: Assimp's glTF importer gives such a joint a weight of 0 on the mesh's first vertex, and some of those used to get into the skeleton, so that levels of one model with the same skeleton and weights had different joints (the full model then refused its simpler level). A simpler level is posed by the full model's joints, matched by name, so its joints must be in the full model's skeleton: when cooking, the cooker reads the simpler levels first and makes the full model's skeleton from the joints its own mesh follows and those any of its levels follows (`ModelImportOptions::extra_joints`; a joint only a simpler level follows takes its bind pose from that level). Such a joint must be a node of the full model's file (glTF exporters write the whole skeleton into each level's skin), or the cooker reports it. A level that follows fewer joints is fine. `ModelMesh::skin` holds one `SkinVertex` (four joint numbers, four weights) per vertex; it is empty for a rigid mesh.
- Limits: 256 joints per skeleton (a model with more is loaded without its skeleton, with a warning), four joints per vertex (the four strongest are kept). Animations of rigid parts (a door, a wheel) are not loaded.
- `model_viewer FILE --headless` prints the joint count and the clips with their durations.

## Playing clips

```cpp
const poligon::AnimationSet& animations = *loaded_model->animations;  // a cooked model; or BuildAnimationSet
poligon::AnimationPlayer player(animations);                          // one per character
player.Play(animations.FindClip("Walk"));
player.Update(tick.delta_seconds);                                    // every tick
poligon::DrawModel(renderer, render_model, transform, player.GetJointMatrices());   // every frame
```

- `AnimationSet` prepares a skeleton and its clips for playing; build it once per model and share it. `AnimationPlayer` keeps the time for one character. The set must outlive its players.
- A cooked model (poligon/assets/assets.h) brings its set ready: `LoadedModel::animations`, loaded from the ozz-animation archive the cooker stored, with no building. `AnimationSet::SaveArchive()` gives that archive (ozz's own format for built skeletons and clips) and `AnimationSet::LoadArchive(skeleton, bytes, error)` reads it back for the skeleton it was made from; a set read back plays exactly like the one saved (`tests/animation/animation_archive_test.cpp`). Building from clips, `BuildAnimationSet(skeleton, clips)` in `poligon/animation/animation_build.h`, is for models read straight from files (the cooker, the viewer, examples). It lives in its own library, `poligon_animation_build`, with ozz's offline part; a game that loads cooked models links only `poligon_animation` (the toy game does, see building.md).
- `Play(clip, fade_seconds, loop)` starts a clip from its beginning. What was playing fades out over `fade_seconds` while the new clip fades in, so a walk turns into a run without a jerk. A looping clip starts over at its end; one that does not loop stops on its last moment (`IsFinished()`).
- `SetSpeed(2.0f)` plays twice as fast; `GetClip()`, `GetTime()` tell where the player is.
- Time moves only in `Update`, by the amount given. With the fixed tick this makes playback repeatable: the same steps give bit-identical joint matrices (tested).
- The work is done by the ozz-animation library (MIT); nothing of it shows outside `animation.cpp`. Clips are stored compressed, so a pose comes back with an error of a fraction of a millimeter per meter. Between two keys rotations are mixed along a straight line and normalized, which is exact enough for keys as close together as animation files have them.
- A clip that does not name a joint, or one of its three parts, leaves that part in its rest pose.
- Viewer: `model_viewer FILE TURN TILT DISTANCE CLIP` plays the named clip; C switches to the next one. With `--headless --ticks N` the picture is taken N sixtieths of a second into the clip.
- `forest_scene` has four foxes in the clearing (two moving around it, one standing, one howling). It uses the realistic fox in `poligon-assets/source/sketchfab/fox_realistic_demo` (FBX, 103 joints) when it is there, otherwise the Khronos sample in `poligon-assets/source/khronos/fox`.

## From pose to picture

Without a player, a pose can be set by hand:

```cpp
std::vector<poligon::JointTransform> pose = poligon::GetRestPose(model.skeleton);
pose[joint].rotation = ...;                       // or, later, a pose sampled from a clip
const std::vector<glm::mat4> matrices = poligon::ComputeJointMatrices(model.skeleton, pose);
poligon::DrawModel(renderer, render_model, transform, matrices);
```

- `DrawModel(renderer, render_model, transform)` without matrices draws a skinned model in its rest pose.
- A last argument `object_id` (any nonzero number that stays the same for the animal) lets temporal anti-aliasing follow the model's movement and pose (motion vectors, see [rendering.md](rendering.md)).
- Below `DrawModel`: `Renderer::CreateSkinnedMesh(vertices, skin, ...)` and `Renderer::DrawSkinnedMesh(mesh, transform, material, joint_matrices, joint_count)`. The matrices are copied at the call.
- A skinned mesh is placed by its joints and by `transform`; the node it hangs on in the file is ignored, as glTF prescribes.

## In the renderer

- A skinned mesh has a second vertex buffer with joints and weights and is drawn by `mesh_skinned.vert.hlsl`, in the scene, depth and shadow passes alike, so shadows, ambient occlusion and fog follow the pose. The fragment shaders are the same as for rigid meshes.
- The joint matrices of all skinned meshes of a frame go into one buffer on the graphics card, uploaded once in `EndFrame`; each draw only says where its matrices start.
- The shader reads that buffer as plain bytes (`ByteAddressBuffer`). With `StructuredBuffer`, Direct3D 12 through SDL GPU silently reads zeros and the mesh disappears, with no message from the debug layer.
- Culling uses a box that encloses the mesh in its current pose: the mesh's own box as moved by every joint.

## Root motion

Clips often carry the animal's movement over the ground: a walk moves it 0.78 m forward each loop, a turn swings it round. Played in place at a speed set by hand, the feet slide. With root motion the clip's own movement moves the character instead.

```cpp
poligon::RootMotionSettings root_motion;
root_motion.joint = "root";                      // the joint that moves with the character in the clips
auto set = poligon::BuildAnimationSet(skeleton, clips, &root_motion);   // or "root_motion root" in the asset list
// every tick:
const poligon::RootMotion motion = player.Update(tick.delta_seconds);
position += rotation * motion.translation;
rotation = rotation * motion.rotation;
```

- `BuildAnimationSet(skeleton, clips, &settings)` takes the named joint's movement out of every clip with ozz-animation's `MotionExtractor`: its steps along x and z, with `vertical` also along y, and with `turn` (on by default) its turns about y, measured from the clip's first moment. The clip then plays in place (the joint stays where it was at the start), and the movement is kept beside it as two tracks (ozz's `Float3Track` and `QuaternionTrack`). The joint may be a root or lie under roots that do not move; the movement is found in its parent's space (whose y must point up) and handed out in the model's, turned and scaled by the parent's rest place.
- A clip may bring its root motion as keys instead (`AnimationClip::root_motion`: times, translations, rotations in the model's space), for a tool that has it apart from the joints; such a clip keeps its joints as they are.
- `AnimationPlayer::Update` returns how the clips moved the character over the step (`RootMotion`: a translation and a rotation from where the character stood and faced): across the end of a looping clip, the clip's whole movement once more for every end passed; while one clip fades into another, both movements mixed by their weights (ozz's `MotionBlendingJob`), so a walk fading into an idle slows to a stop. Clips without root motion give the identity. `AnimationSet::HasRootMotion(clip)` and `GetClipRootMotion(clip)` (the movement from the clip's start to its end) tell what a clip carries.
- The cooked archive keeps the tracks after the clips; archives without them still load. In the asset list: `root_motion JOINT` (the rest of the line, spaces included), `root_motion_vertical 1`, `root_motion_turn 0` ([assets.md](assets.md)).
- Example `examples/animation/root_motion`; test `tests/animation/root_motion_test.cpp` (6 m from 3 s of a 2 m walk across its ends, four quarter turns closing a square, a fade slowing to a stop, a turned and scaled armature, the archive, keys given in code).

## The player's state

`AnimationPlayer::GetState()` gives everything the player remembers as plain values (`AnimationPlayerState`: the clip, its time, speed and looping, the clip fading out with the same, the fade's length and progress), and `SetState(state)` puts it back: a player given another's state plays on exactly as that one, pose and root motion. A game keeps it in an ECS component, so that the state dump and hash cover what its animals are doing. The animation library knows nothing of flecs, so the game registers the members itself:

```cpp
world.component<poligon::AnimationPlayerState>()
    .member<int>("clip").member<float>("time").member<float>("speed").member<bool>("loop")
    .member<int>("fading_clip").member<float>("fading_time").member<float>("fading_speed").member<bool>("fading_loop")
    .member<float>("fade_seconds").member<float>("fade_elapsed");
// after Update:  entity.set<poligon::AnimationPlayerState>(player.GetState());
// after loading a state:  player.SetState(entity.get<poligon::AnimationPlayerState>());
```

## Layers

A character can play several clips at once, each over its own part of the body (gap 47 of the port: legs walking while the upper body aims or reloads):

```cpp
poligon::AnimationPlayer player(animations);
const int upper = player.AddLayer(poligon::AnimationLayerBlend::Override,
                                  poligon::MakeJointMask(skeleton, skeleton.FindJoint("Spine")));
const int recoil = player.AddLayer(poligon::AnimationLayerBlend::Additive);
player.Play(walk);                                  // layer 0: the whole body
player.PlayOnLayer(upper, aim);                     // the spine and everything under it
player.PlayOnLayer(recoil, kick, 0.0f, false);      // added on top when the gun fires
player.PlayOnLayer(upper, reload, 0.2f);            // the upper body changes; the legs walk on
```

- Layer 0 is what `Play` has always played. `AddLayer(blend, joint_weights)` adds layers above it (at most `kMaxAnimationLayers` = 8 with layer 0); each has its own clip, time, speed, fade, a weight (`SetLayerWeight`, 0 to 1) and a weight per joint (`SetLayerJointWeights`; empty = every joint). `MakeJointMask(skeleton, joint, weight)` gives a joint and everything under it.
- `Override` layers are mixed from the top down: on every joint a layer takes its weight times its joint weight of what the layers below would show, and layer 0 (or the rest pose, where it plays nothing) the rest. So a layer with a mask from the spine up replaces the upper body and leaves the legs exactly as layer 0 has them; at a weight of 0.5 the upper body is half way between. A clip played on a layer that played nothing fades in over the pose below; `StopLayer(layer, fade)` fades it out again.
- `Additive` layers add the movement of their clip from the clip's first moment, times their weights, to the mixed pose (as ozz-animation's additive builder makes such clips: rotation `conj(first) * now`, translation `now - first`, scale `now / first`; the difference is taken while playing, so any clip of the set can be played as additive). A recoil or breathing made as an ordinary clip that starts at rest works as it is.
- Root motion comes from layer 0 only.
- Mixed by ozz-animation's `BlendingJob` with per-joint weights and additive layers. Without layers playing, the player takes its former path, so a player with only layer 0 gives the same matrices as before layers existed.
- State: `GetLayersState()` and `SetLayersState(state)` give and take the layers above 0 as values (`AnimationLayersState`: `count` and an array of `AnimationLayerState`, which has the fields of `AnimationPlayerState` and the layer's weight), beside `GetState()` for layer 0. The layers themselves (how many, override or additive, joint weights) are the player's setup, made before the state is set. Registered for flecs as in `tests/animation/animation_layers_test.cpp`: `AnimationLayerState`'s members, then `.member<poligon::AnimationLayerState>("layers", poligon::kMaxAnimationLayers - 1)`.
- Test: `tests/animation/animation_layers_test.cpp` (a skeleton with a leg and a spine with an arm under the pelvis: walk below and wave above posed as each clip at 0.5 s within 0.002; a fade on the upper layer leaves the leg and pelvis to the bit; an additive recoil at 0.5 gives half the push, 0.1000 of 0.2, and half the turn, 9.99 of 20 degrees; a layer half way through its fade in is half in; after a stop's fade layer 0's pose; two players and a fresh one given both states agree to the bit; the layers' state in the state hash). Example: `examples/animation/animation_layers`.

## Joints no vertex follows (camera, attachment points)

A skeleton keeps only the joints some vertex follows and the nodes above them (so that levels of one model agree), which leaves out joints a game needs though nothing is skinned to them: the first-person camera's place at the head, the point a weapon hangs on at a hand, which the game's clips move (gap 53 of the port). The asset list keeps them:

```
model hands/hunter
source hunter_arms.gltf
keep_joint CameraPosition
keep_joint AttachHandLeft
keep_joint AttachHandRight
```

- `keep_joint NAME` (one line each) keeps that node of the file in the skeleton, with the nodes above it, and with what the clips do to it. A name the file has no node of stops the cook with `keep_joint NAME: FILE has no node of that name`. `keep_joint *` keeps every node a skin names as a joint (with or without weights) and every node a clip moves. From code: `ModelImportOptions::extra_joints` and `keep_all_joints`. Without the lines the skeleton is as before.
- `AnimationPlayer::GetJointModelMatrices()` gives where each joint is at the current moment in the model's own space (the joint matrix without its inverse bind matrix), whatever bind pose the file gave a joint without vertices: a weapon is drawn at `model place * GetJointModelMatrices()[grip]`, the camera put at `model place * GetJointModelMatrices()[camera]`.
- Test: in `tests/assets/assets_test.cpp` a skinned arm with "eye" (in the skin, no weights) and "grip" (under the arm, not in the skin), both moved 0.3 m by the clip: without `keep_joint` neither is in the cooked skeleton; with the names or with `*` both are; half way through the clip "eye" is at (0.15, 0.5, 0) and "grip" at (-0.247, 1.460, 0) on the arm the clip has turned 45 degrees; a misspelt name is an error naming it. Example: `examples/animation/animation_layers` follows its hand with `GetJointModelMatrices`.

## Known limits

- Normals of a skinned mesh are correct for joints that rotate and scale evenly; uneven scaling of a joint would need more math.
- The culling box is safe but generous for models whose joints lie far apart.
- A fade mixes two clips; switching clips faster than they fade drops the oldest one with a small jump.
- Not yet used from ozz: placing feet on uneven ground (two-bone IK).
- Animals in `forest_scene` slide slightly: their speed over the ground is set by hand, because the fox clips carry no movement of their own (they were made in place).
