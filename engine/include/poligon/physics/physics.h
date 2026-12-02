#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "poligon/core/math.h"

namespace poligon {

// Physics: bodies that fall, collide and come to rest, a character that walks on them, and
// rays for asking "what is in this direction". The work is done by the Jolt Physics
// library; this header is all of it that shows.
//
// Units: meters, kilograms, seconds. +Y is up. Positions in the world are double (Jolt is
// built with double precision: ports/joltphysics), so bodies tens of kilometers from the
// origin rest as still as near it; everything else (velocities, sizes, rotations, vertices
// relative to a body) is float.
//
// Determinism: a PhysicsWorld that receives the same calls in the same order, with the same
// step length, gives bit-identical results on the same machine with the same program. Call
// Step once per tick with the tick's length, never with measured time.

// Identifies a body in a PhysicsWorld. An id of 0 is never a valid body.
struct BodyHandle {
    std::uint32_t id = 0;
};

// Identifies a character in a PhysicsWorld. An id of 0 is never a valid character.
struct CharacterHandle {
    std::uint32_t id = 0;
};

struct PhysicsConfig {
    glm::vec3 gravity{0.0f, -9.81f, 0.0f};
    // The most bodies the world can ever hold at once.
    int max_bodies = 16384;
};

// Where a new body is and how it behaves.
struct BodySettings {
    // The center of the body's shape.
    glm::dvec3 position{0.0};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    // false: the body never moves (ground, trees, walls). true: it falls and is pushed around.
    bool dynamic = false;
    // Kilograms; dynamic bodies only.
    float mass = 10.0f;
    // 0 = ice, 1 = rubber on concrete.
    float friction = 0.5f;
    // 0 = does not bounce, 1 = bounces back as fast as it arrived. When two bodies meet,
    // the bouncier of the two decides.
    float bounciness = 0.0f;
    glm::vec3 velocity{0.0f};
};

struct CharacterSettings {
    // Where the character's feet are.
    glm::dvec3 position{0.0};
    // The character is a capsule (a cylinder with rounded ends) standing upright.
    float height = 1.8f;
    float radius = 0.3f;
    // Slopes steeper than this cannot be walked up; the character slides down them.
    float max_slope_degrees = 50.0f;
    // Ledges up to this height are stepped onto without jumping.
    float step_height = 0.4f;
    float jump_speed = 4.5f;
};

// The physics library rounds a convex shape's corners and edges with this radius (5 cm)
// without growing the shape: the shell lies inside the points given. Collisions run on the
// shape shrunk by the radius, which is cheaper and more stable than on sharp corners, so
// corners are slightly round. Thin or sharp shapes get a smaller radius by themselves; 0 keeps
// every corner sharp and costs the most.
inline constexpr float kDefaultConvexRadius = 0.05f;
// A convex hull has at most this many corners; points inside it do not count.
inline constexpr int kMaxConvexHullCorners = 256;
// A convex hull thinner than this along any direction is refused as flat (see ShapeProblem).
inline constexpr float kMinConvexHullThickness = 0.002f;

enum class ShapeKind { Box, Sphere, Capsule, Cylinder, ConvexHull };

// One part of a body made of several shapes (AddCompound). Fields for other kinds are ignored.
struct CompoundPart {
    ShapeKind kind = ShapeKind::Box;
    // Where the part is, relative to the body's position and rotation.
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 half_size{0.5f};  // Box
    float radius = 0.5f;        // Sphere, Capsule, Cylinder
    // Capsule, Cylinder, upright along the part's Y axis. A capsule's is that of its straight
    // middle part; the rounded ends add `radius` each.
    float half_height = 0.5f;
    // ConvexHull: the points, relative to the part's position; read only during AddCompound.
    const glm::vec3* points = nullptr;
    int point_count = 0;
    float convex_radius = kDefaultConvexRadius;  // Box, Cylinder, ConvexHull; lowered to fit
};

// The same parts given by what a model file holds. A capsule between two points: `a` and `b`
// are the centers of its round ends. A cylinder between two points: `a` and `b` are the centers
// of its flat ends. Any direction; both are relative to the body. Position, rotation and half
// height are worked out here.
CompoundPart MakeCapsulePart(const glm::vec3& a, const glm::vec3& b, float radius);
CompoundPart MakeCylinderPart(const glm::vec3& a, const glm::vec3& b, float radius);

// Why AddConvexHull or AddCompound gave back an invalid handle.
enum class ShapeProblem {
    None,
    NoPoints,        // fewer than 3 points, or a null pointer; a compound with no parts
    NotFinite,       // a NaN or an infinity in a point, position, rotation or size
    BadSize,         // a size, radius or convex radius out of range; capsule ends that coincide
    Flat,            // all points on a line or plane, or thinner than kMinConvexHullThickness
    TooManyCorners,  // the hull needs more than kMaxConvexHullCorners corners
    Refused,         // the physics library refused the shape; the message has its words
};

struct ShapeError {
    ShapeProblem problem = ShapeProblem::None;
    // The part of a compound at fault, from 0; -1 for a hull or the compound as a whole.
    int part = -1;
    // For a person: which call, which part, and what is wrong.
    std::string message;
};

// Identifies the bone shapes of one skinned character in a PhysicsWorld (AddBoneShapes). An id
// of 0 is never valid.
struct BoneShapesHandle {
    std::uint32_t id = 0;
};

// A shape on one joint of a skinned model, for rays to hit (a shot that must know which part of
// an animal it struck). It is given where it lies on the model in the pose the mesh was modeled
// in (the model's own space, before any animation), and then moves with the joint exactly as the
// joint's vertices do: by the joint's matrix from AnimationPlayer::GetJointMatrices.
struct BoneShape {
    int joint = 0;
    ShapeKind kind = ShapeKind::Capsule;  // Box, Sphere or Capsule
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 half_size{0.1f};  // Box
    float radius = 0.1f;        // Sphere, Capsule
    float half_height = 0.1f;   // Capsule, along the shape's Y axis (its straight part)
};

// A capsule on `joint` between the centers of its round ends, `a` and `b`, in the model's own space.
BoneShape MakeBoneCapsule(int joint, const glm::vec3& a, const glm::vec3& b, float radius);

// What CastRay may hit.
struct RayFilter {
    // Bone shapes (AddBoneShapes); the CastRay without a filter never hits them.
    bool hit_bone_shapes = true;
    // Left out: one character's bone shapes (the shooter's own) and one body (its weapon).
    BoneShapesHandle ignore_bone_shapes;
    BodyHandle ignore_body;
};

struct RayHit {
    bool hit = false;
    // From the ray's origin to the point that was hit.
    float distance = 0.0f;
    glm::dvec3 position{0.0};
    // Direction the hit surface faces.
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    BodyHandle body;
    // When a bone shape was hit: whose, which of its shapes (index in AddBoneShapes' array) and
    // which joint; body is then invalid.
    BoneShapesHandle bone_shapes;
    int bone_shape = -1;
    int joint = -1;
};

class PhysicsWorld {
public:
    explicit PhysicsWorld(const PhysicsConfig& config = PhysicsConfig{});
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // --- Bodies. Sizes are half extents: a box of 2 x 1 x 4 m has half_size (1, 0.5, 2). ---
    BodyHandle AddBox(const glm::vec3& half_size, const BodySettings& settings);
    BodyHandle AddSphere(float radius, const BodySettings& settings);
    // Upright along the body's Y axis.
    BodyHandle AddCylinder(float half_height, float radius, const BodySettings& settings);
    // half_height is that of the straight middle part; the rounded ends add `radius` each.
    BodyHandle AddCapsule(float half_height, float radius, const BodySettings& settings);
    // Any triangles, for ground and other things that never move (settings.dynamic must be
    // false). Vertices are relative to settings.position. Triangles are solid from the side
    // their corners appear counter-clockwise, like the meshes the renderer draws.
    BodyHandle AddMesh(const glm::vec3* vertices, int vertex_count, const std::uint32_t* indices, int index_count,
                       const BodySettings& settings);
    // The smallest convex shape around the points, relative to settings.position. Static or
    // dynamic. Points inside the shape may be given and are ignored. Bad data is not fatal: the
    // handle is invalid (id 0), nothing is added and GetLastShapeError says why.
    BodyHandle AddConvexHull(const glm::vec3* points, int point_count, float convex_radius, const BodySettings& settings);
    BodyHandle AddConvexHull(const glm::vec3* points, int point_count, const BodySettings& settings);
    // One static body of several shapes (settings.dynamic must be false). One bad part refuses
    // the whole body, as AddConvexHull does; GetLastShapeError names the part.
    BodyHandle AddCompound(const CompoundPart* parts, int part_count, const BodySettings& settings);
    // What the last AddConvexHull or AddCompound found wrong; ShapeProblem::None after success.
    const ShapeError& GetLastShapeError() const;
    // Land from a square grid of heights: `size` x `size` values, row by row, `spacing`
    // meters apart (see poligon/world/height_map.h). `origin` is the world position of the first
    // point; its y is added to every height. Never moves. `size` must be at least 4.
    BodyHandle AddHeightField(const float* heights, int size, float spacing, const glm::dvec3& origin, float friction = 0.5f);
    // The handle must not be used afterwards; its number is not given out again.
    void RemoveBody(BodyHandle body);
    // Bodies currently in the world.
    int GetBodyCount() const;
    // Handles are numbered 1, 2, 3... in the order bodies were added. To visit every body,
    // go from 1 to GetLastBodyId() and skip the ids for which IsBody is false (removed ones).
    std::uint32_t GetLastBodyId() const;
    bool IsBody(BodyHandle body) const;
    bool IsDynamic(BodyHandle body) const;
    // The box, aligned with the world's axes, that encloses the body where it is now.
    void GetBounds(BodyHandle body, glm::dvec3& bounds_min, glm::dvec3& bounds_max) const;

    glm::dvec3 GetPosition(BodyHandle body) const;
    glm::quat GetRotation(BodyHandle body) const;
    glm::vec3 GetVelocity(BodyHandle body) const;
    // Radians per second around each axis.
    glm::vec3 GetAngularVelocity(BodyHandle body) const;
    // Position and rotation (scale 1), ready for Renderer::DrawMesh.
    Transform GetTransform(BodyHandle body) const;
    // A body that has come to rest stops being simulated until something touches it.
    bool IsAsleep(BodyHandle body) const;

    // Moves a body at once, without regard to what is in the way.
    void SetPosition(BodyHandle body, const glm::dvec3& position, const glm::quat& rotation);
    void SetVelocity(BodyHandle body, const glm::vec3& velocity);
    // A sudden push through the body's center: impulse = mass times the change of velocity wanted.
    void AddImpulse(BodyHandle body, const glm::vec3& impulse);

    // --- Characters: the player and anything else that walks. A character is moved by
    // telling it where it wants to go; the world keeps it on the ground, out of walls and
    // off slopes that are too steep. Bodies do not feel a character pushing them. ---
    CharacterHandle AddCharacter(const CharacterSettings& settings);
    void RemoveCharacter(CharacterHandle character);
    // What the character tries to do during the next Step: move with this velocity along
    // the ground (y is ignored), and jump if it stands on something.
    void SetCharacterInput(CharacterHandle character, const glm::vec3& walk_velocity, bool jump);
    // Where the character's feet are.
    glm::dvec3 GetCharacterPosition(CharacterHandle character) const;
    glm::vec3 GetCharacterVelocity(CharacterHandle character) const;
    bool IsCharacterOnGround(CharacterHandle character) const;
    void SetCharacterPosition(CharacterHandle character, const glm::dvec3& position);

    // --- Bone shapes: shapes on the joints of a skinned character, which rays hit (they touch
    // nothing and nothing pushes them). Placed by SetBoneShapesPose, once per tick after the
    // character's animation has moved on. `joint_count` is the skeleton's. ---
    BoneShapesHandle AddBoneShapes(const BoneShape* shapes, int shape_count, int joint_count);
    void RemoveBoneShapes(BoneShapesHandle bone_shapes);
    // Puts the shapes where this pose has them: `origin` and `local` place the model as for
    // DrawModel (the world position, and turn and move relative to it), `joint_matrices` are the
    // pose's (AnimationPlayer::GetJointMatrices), `joint_count` of them. Only the turn and move of
    // `local` and of each joint matrix are used, not a scale: sizes are as given.
    void SetBoneShapesPose(BoneShapesHandle bone_shapes, const glm::dvec3& origin, const glm::mat4& local,
                           const glm::mat4* joint_matrices, int joint_count);

    // --- Time ---
    // Moves the world forward by one tick. delta_seconds must be the same on every call.
    void Step(float delta_seconds);

    // --- Questions ---
    // The first body along the ray. `direction` need not be normalized; characters are not hit.
    RayHit CastRay(const glm::dvec3& origin, const glm::vec3& direction, float max_distance) const;
    // The same with a filter: bone shapes too (RayHit says which), less what the filter leaves out.
    RayHit CastRay(const glm::dvec3& origin, const glm::vec3& direction, float max_distance, const RayFilter& filter) const;

    // A hash of where everything is and how it moves. Two worlds with equal hashes are in
    // the same state (up to hash collisions); used to check that a run is repeatable.
    std::uint64_t HashState() const;

    // --- State, for save games (poligon/core/save_file.h) ---
    //
    // SaveState gives text: a line per body (its handle, where it is, how it moves, whether it is asleep)
    // and per character (where, how fast, on the ground), as numbers that read back exactly, then Jolt's own
    // state of the whole world (bodies with their sleep timers, contacts, constraints) and of each character,
    // in base64. LoadState puts it back into a world made the same way (the same bodies added in the same
    // order, as loading the same level does): then all of Jolt's state comes back and the world goes on
    // exactly as the saved one would have. When the bodies differ (some made or removed since), Jolt's state
    // of the world is left out and each body that is there by its handle gets its line's values: where it
    // is, how it moves and whether it sleeps; contacts start anew. Characters always come back whole.
    // Handles the text names that the world does not have are passed over and listed in `skipped` ("body 7").
    std::string SaveState() const;
    bool LoadState(const std::string& text, std::string& error, std::vector<std::string>* skipped = nullptr);
    // Whether the last LoadState brought Jolt's state of the whole world back (else only the bodies' values).
    bool WasLastLoadExact() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon
