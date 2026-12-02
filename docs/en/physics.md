# Physics

Bodies that fall, collide and come to rest, a character that walks on them, and rays for asking what lies in a direction.

Header: `poligon/physics/physics.h`. Examples: `examples/physics/physics`, `examples/physics/convex_shapes`. Tests: `tests/physics/physics_test.cpp`, `tests/physics/convex_shapes_test.cpp`.

## How it works

- The work is done by the Jolt Physics library (MIT). Nothing of it shows outside `physics.cpp`; `PhysicsWorld` is the whole interface.
- Units: meters, kilograms, seconds. +Y is up. Gravity is `PhysicsConfig::gravity`.
- Positions are `double` (`glm::dvec3`): body and character positions, ray origins and hits, height field origins, bounds. Jolt is built with `JPH_DOUBLE_PRECISION` from our overlay port `ports/joltphysics` (the vcpkg port of the same Jolt 5.6.0 with `DOUBLE_PRECISION=ON`; Jolt's code is unchanged). Velocities, sizes and rotations stay `float`. `GetTransform` returns a `poligon::Transform` (see "World positions and camera-relative drawing" in [rendering.md](rendering.md)).
- Far from the origin it works as near it: `physics_test` puts land, a resting crate and a walking character 16 km away (22.6 km from the origin) and requires the crate to stay put to 0.1 mm over 600 ticks and the walk to end where it ends near the origin, to 1 mm (measured: 0 m and 2e-12 m). Jolt keeps double positions and works out collisions in float relative to a nearby point, so precision does not fall with distance.
- The renderer knows nothing of physics. A game asks the world where a body is (`GetTransform`) and draws a mesh there.
- `Step(delta_seconds)` moves the world forward by one tick. Call it once per tick with the tick's length, never with measured time.

## Bodies

- A **static** body never moves (ground, trees, walls). A **dynamic** body (`BodySettings::dynamic = true`) has a `mass`, falls, and is pushed around.
- Shapes: `AddBox(half_size)`, `AddSphere(radius)`, `AddCylinder(half_height, radius)` (upright), `AddCapsule(half_height, radius)`, `AddMesh(vertices, indices)` for any triangles, static only (ground), and `AddConvexHull` and `AddCompound` (below). Sizes are half extents; `BodySettings::position` is the center of the shape.
- `friction`: 0 is ice, 1 is rubber. `bounciness`: 0 does not bounce, 1 bounces back as fast as it came; of two bodies that meet, the bouncier one decides.
- Each `Add...` returns a `BodyHandle`. Handles are numbered 1, 2, 3... in the order bodies are added, and a number is never reused. `GetLastBodyId()` and `IsBody(handle)` let a tool visit every body.
- Reading: `GetPosition`, `GetRotation`, `GetVelocity`, `GetAngularVelocity`, `GetTransform`, `GetBounds`, `IsAsleep`, `IsDynamic`. A body that has come to rest falls asleep and costs nothing until something touches it.
- Changing: `SetPosition` (at once, through anything), `SetVelocity`, `AddImpulse` (impulse = mass times the change of velocity wanted), `RemoveBody`.

## Convex hulls and compounds

A **convex hull** is the smallest convex shape around a set of points (think of cling film pulled over them). A **compound** is one body made of several shapes.

- `AddConvexHull(points, count, convex_radius, settings)`, or without the radius for the default. Static or dynamic. Points are relative to `settings.position`, as in `AddMesh`, and `GetPosition` stays the position given wherever the points' center lies. Points inside the hull may be given and are ignored. Made by `JPH::ConvexHullShape`.
- **Convex radius** (`kDefaultConvexRadius`, 5 cm, as in Jolt): Jolt rounds corners and edges with this radius, inside the points: the faces stay where the points put them, the shape does not grow, and only corners and edges lose up to about 5 cm. Collisions then run on the shape shrunk by the radius with a margin, which is cheaper and steadier than sharp corners. Jolt lowers the radius by itself on thin or sharp shapes (to half the thinnest size, and so that no corner moves more than 5 cm). 0 keeps every corner sharp and collisions cost more.
- `AddCompound(parts, count, settings)`: one static body through `JPH::StaticCompoundShape`; `settings.dynamic` true is a fatal error, as in `AddMesh`. A `CompoundPart` is a plain structure: `kind` (`ShapeKind::Box`, `Sphere`, `Capsule`, `Cylinder`, `ConvexHull`), `position` and `rotation` relative to the body, and the sizes of its kind. The parts' points are read only during the call.
- `MakeCapsulePart(a, b, radius)` and `MakeCylinderPart(a, b, radius)` take two end points in any position and work out position, rotation and half height. A capsule's `a` and `b` are the centers of its round ends; a cylinder's are the centers of its flat ends.
- Rays give the whole body in `RayHit::body`, not the part. A part cannot be removed by itself; `RemoveBody` takes the whole body.
- Different radii at the two ends: Jolt has `TaperedCylinderShape` (static and dynamic), and it is not used, as nothing needs it yet.

### Bad data

`AddConvexHull` and `AddCompound` never end the program on bad shape data, since a game loading 1125 shapes from foreign files cannot check them all first. The call returns an invalid `BodyHandle` (`id` 0), adds nothing, and `GetLastShapeError()` gives `problem`, `part` (for a compound, from 0) and a `message`; a success clears it. Nothing is ever replaced by another shape: what to do with a refused shape is the game's choice, in its own code and visible there. A compound with one bad part is refused whole; the game may leave the part out and call again.

| Data | What Jolt does alone | What we do |
|---|---|---|
| null, fewer than 3 points, no parts | error | `NoPoints` |
| NaN or infinity | no check: garbage or a hang | `NotFinite` (points, sizes, position, rotation) |
| all points on one spot or line | error | `Flat` |
| all points on one plane, or 3 points | accepts, volume 0: no inside, no mass | `Flat` |
| thinner than 2 mm (`kMinConvexHullThickness`), by the distance from the center to the nearest face | accepts | `Flat` |
| a hull needing more than 256 corners | keeps 256, drops the rest, no error: a smaller hull than asked | `TooManyCorners` |
| more than 256 points, 256 corners or fewer | fine, inner points are ignored | taken (5008 points in the test) |
| negative convex radius, sizes at or under 0, capsule or cylinder ends that coincide, a zero rotation | error, or asserts | `BadSize` |
| anything else Jolt refuses (a hull it cannot close, a compound too deep) | error | `Refused`, with Jolt's words |

`settings.dynamic` on a compound stays fatal: that is a mistake in the code, not in the data. The world being full (`max_bodies`) stays fatal too.

### What it costs

Measured on 2026-11-02 in the `release` preset, on the GTX 980 machine's processor (6 cores). Points on a sphere, so every point is a corner, which is the dearest case:

| Points in a hull | 8 | 16 | 24 | 32 | 64 | 128 | 255 |
|---|---|---|---|---|---|---|---|
| Building and adding, µs | 17 | 41 | 68 | 103 | 251 | 654 | 1759 |

A patch of hulls of 24 points, added one after another: 100 in 6.7 ms, 300 in 20 ms, 1125 in 76 ms; compounds of 5 parts, one of them a hull of 24 points: 7.3, 21, 82 ms. Removing them: 0.9 ms for 1125. The Debug build is about 15 times slower (a hull of 24 points about 800 µs).

An Immediate source does all of this on the calling thread just before a tick, and `Load` too, so a patch of 300 hulls is a visible hitch of one or two frames; three patches can arrive in one tick when the window moves. Nothing in the engine softens this yet. Two ways out, neither built:

- **One shape for many bodies** (a cache by model): build each distinct shape once and share it; a body then costs about 0.7 µs (measured with a sphere). The cost is a small handle type in the interface (`PhysicsShape`, `MakeConvexHull`, `AddBody(shape, settings)`). It helps exactly as much as models repeat.
- **Building ahead on the loading thread**: an Immediate source's `Load` runs on the calling thread, so moving the work into `Load` gains nothing by itself; a Background source would have to build the shapes before the Immediate one needs them. Building a shape touches no world, and `ConvexHullBuilder` has no shared state and depends only on the points, so the result is the same on any thread (read in Jolt's code, not tested, as this is not built). It removes the hitch for shapes that do not repeat, and costs the same handle type plus the second source.

### Determinism

Hulls and compounds are ordinary bodies: `convex_shapes_test` compares `HashState()` on all 300 ticks of two runs. Whichever source brings them in, what a game's simulation stands on must be an Immediate source (see [streaming.md](streaming.md)).

## Characters

- A character is the player or anything else that walks: an upright capsule that is not pushed around like a body but told where it wants to go.
- `AddCharacter(settings)`: `position` is where the feet are; `height`, `radius`; `max_slope_degrees` (steeper slopes cannot be walked up); `step_height` (ledges this high are stepped onto without jumping); `jump_speed`.
- Every tick: `SetCharacterInput(character, walk_velocity, jump)`, then `Step`. The world keeps the character on the ground, out of walls, and falling when there is nothing below.
- `GetCharacterPosition` (feet), `GetCharacterVelocity`, `IsCharacterOnGround`, `SetCharacterPosition`.
- A character standing on a slope does not creep down it. Bodies do not feel a character: it cannot push a crate yet.

## Rays

- `CastRay(origin, direction, max_distance)` returns the first body along the ray: `hit`, `distance`, `position`, `normal` (which way the surface faces) and `body`. Characters and bone shapes are not hit (bone shapes: with a `RayFilter`, below).
- Uses: what a shot hits, how high the ground is under a point, whether something stands between two points.

## Bone shapes: hitting an animal

A shot must know which part of an animal it struck. Shapes on the joints of a skinned character follow its pose and rays hit them:

```cpp
// Once per character: capsules (or boxes, spheres) where they lie on the model in the pose its
// mesh was modeled in (the model's own space), each on the joint whose vertices it follows.
const std::vector<poligon::BoneShape> shapes = {
    poligon::MakeBoneCapsule(skeleton.FindJoint("Spine"), {0, 0.9f, -0.6f}, {0, 0.9f, 0.6f}, 0.3f),
    poligon::MakeBoneCapsule(skeleton.FindJoint("FrontLeg"), {0, 0.8f, 0.5f}, {0, 0.1f, 0.5f}, 0.06f)};
const poligon::BoneShapesHandle deer = world.AddBoneShapes(shapes.data(), 2, skeleton_joint_count);
// Every tick, after the animation has moved on, with the same place DrawModel gets:
world.SetBoneShapesPose(deer, origin, local, player.GetJointMatrices().data(), skeleton_joint_count);
// The shot (the hunter's own shapes left out):
poligon::RayFilter filter;
filter.ignore_bone_shapes = hunter;
const poligon::RayHit hit = world.CastRay(muzzle, direction, 800.0f, filter);
// hit.bone_shapes == deer, hit.joint: which joint; hit.position, hit.normal as for bodies.
```

- A shape moves as the vertices of its joint do: by the model's place (`origin`, `local`) times the joint's matrix from `AnimationPlayer::GetJointMatrices`, so it is described once, in the model's own space, and needs no bind matrices. Only the turn and move of those matrices are used (the axes made square and of length 1), not a scale: sizes are as given.
- Each shape is a kinematic Jolt body in a layer of its own that collides with nothing, so bone shapes neither push nor are pushed, and characters walk through them. `SetBoneShapesPose` places them (Jolt's `SetPositionAndRotation`, not activated); they are in `HashState`.
- `CastRay` without a filter hits no bone shape, as before; `CastRay(..., RayFilter)` hits them too, unless `hit_bone_shapes` is false, and leaves out one character's shapes (`ignore_bone_shapes`) and one body (`ignore_body`). A hit on a bone shape gives `bone_shapes`, `bone_shape` (the index in the array given to `AddBoneShapes`) and `joint`; `body` is then invalid.
- `FindNearestSkinVertex(model, joint_matrices, joint, point)` (`poligon/assets/model.h`) gives, among the vertices whose strongest joint is the one hit, the one nearest a point, bent as the renderer bends it (`LoadedModel::model` keeps the vertices and their joints): where exactly a shot struck the skin.
- A ragdoll (the same shapes as dynamic bodies with joints between them, Jolt's `Ragdoll`) is not done.
- Test: `tests/physics/bone_shapes_test.cpp` (two joints, a body and an arm moved a meter sideways by a clip: a ray down where the arm starts hits its capsule's top at 1.750, joint 1; at the clip's end the same ray hits the body's at 0.950, joint 0, and a meter aside the arm again; no hit without a filter, with the character left out or with `hit_bone_shapes` false; the shapes follow the model's turn; removed shapes are hit no more; the nearest skin vertex comes out at (1, 1.6, 0) where the pose took it; two worlds agree to the bit). Example: `examples/physics/bone_shapes` (a walking animal shot at the legs and the body).

## Determinism

- A `PhysicsWorld` that receives the same calls in the same order with the same step length gives bit-identical results, on the same machine with the same program. Jolt promises this under those conditions, and we check it: `physics_test` runs a script twice and compares `HashState()` on every tick, and the toy game's replay tests compare the whole state dump.
- What keeps it so: the fixed tick; one thread (`JobSystemSingleThreaded`); bodies added and removed in an order that depends only on the game state. In an ECS system, create a body at once and not from a deferred callback whose order might vary.
- `HashState()` is a hash of every body's and character's position, rotation and velocities.
- `SaveState()` and `LoadState()` keep a world for a save game: readable values of each body and character and Jolt's own state of all of it; into a world made the same way it goes on exactly ([save_games.md](save_games.md)).
- Not promised: the same results from a Debug and a Release build, from another compiler, or on another processor family. Jolt has an option for that (about 8% slower) which our build does not turn on.

## In a game with flecs

`game/src/toy_world.cpp` is the pattern:

- The `PhysicsWorld` is not a component. Systems reach it through the flecs world's context pointer (`world.set_ctx(&physics)`).
- An entity with a body has a `Body { handle }` component.
- One system steps the world (`flecs::OnValidate`, after the game's own `OnUpdate` systems); the next copies position, rotation and velocity of moving bodies into components. The state dump of the flecs world then shows the whole state of the game, physics included.
- The system that deletes an entity removes its body first.

## Known limits

- No joints (hinges, ropes), no ragdolls, no vehicles, no soft bodies yet; Jolt has them all.
- `PhysicsConfig::max_bodies` (16 384 by default) is fixed when the world is made; the scratch memory of a step grows with it (1 KB per body, at least 16 MB). A streamed world's collisions (poligon/world/streaming.h) can need more: `forest_scene` uses 65 536.
- No contact events ("this touched that"); a game asks with rays and positions, or uses the scene's triggers, which notice characters and dynamic bodies by their middles ([scene.md](scene.md)).
- A dynamic body cannot have a triangle mesh or a compound as its shape.
- Hulls are not shared between bodies: every `AddConvexHull` builds its own, see "What it costs".
- The physics world draws nothing itself. The editor shows the colliders of a level's entities (View, colliders, [editor.md](editor.md)); `forest_scene` (key B) draws each body's bounding box as a solid colored box.
- The renderer has cube, plane and sphere meshes (`CreateSphereMesh`) but no cylinder or capsule; the physics examples draw round bodies as boxes.
