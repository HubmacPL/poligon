#include "poligon/physics/physics.h"

#include <algorithm>
#include <cmath>

#include <cstdarg>
#include <cstdio>
#include <charconv>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

// Jolt.h must come first; it sets up what the other Jolt headers rely on.
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/RegisterTypes.h>

#include "poligon/core/fatal_error.h"
#include "poligon/core/save_file.h"

namespace poligon {

namespace {

// Bodies are sorted into groups: those that never move and those that do (things that never
// move do not need to be tested against each other), and bone shapes, which touch nothing and
// only rays with a filter see (AddBoneShapes).
namespace Layers {
constexpr JPH::ObjectLayer kStatic = 0;
constexpr JPH::ObjectLayer kMoving = 1;
constexpr JPH::ObjectLayer kBones = 2;
constexpr JPH::ObjectLayer kCount = 3;
} // namespace Layers

namespace BroadPhaseLayers {
constexpr JPH::BroadPhaseLayer kStatic(0);
constexpr JPH::BroadPhaseLayer kMoving(1);
constexpr JPH::BroadPhaseLayer kBones(2);
constexpr JPH::uint kCount = 3;
} // namespace BroadPhaseLayers

class BroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::kCount; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return layer == Layers::kStatic ? BroadPhaseLayers::kStatic
               : layer == Layers::kBones ? BroadPhaseLayers::kBones
                                         : BroadPhaseLayers::kMoving;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return layer == BroadPhaseLayers::kStatic ? "static" : layer == BroadPhaseLayers::kBones ? "bones" : "moving";
    }
#endif
};

class ObjectVsBroadPhaseLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer other) const override {
        if (layer == Layers::kBones || other == BroadPhaseLayers::kBones) {
            return false;
        }
        return layer == Layers::kMoving || other == BroadPhaseLayers::kMoving;
    }
};

class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        if (a == Layers::kBones || b == Layers::kBones) {
            return false;
        }
        return a == Layers::kMoving || b == Layers::kMoving;
    }
};

void TraceToStdout(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    char buffer[1024];
    std::vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    std::printf("Jolt: %s\n", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool AssertFailed(const char* expression, const char* message, const char* file, JPH::uint line) {
    const std::string text = std::string("Jolt assertion failed: ") + expression + " (" + (message != nullptr ? message : "") +
                             ") at " + file + ":" + std::to_string(line);
    FatalError(text.c_str());
}
#endif

// Jolt keeps a few process-wide tables. They are set up with the first PhysicsWorld and
// taken down with the last one.
int g_world_count = 0;

void AcquireJolt() {
    if (g_world_count++ > 0) {
        return;
    }
    JPH::RegisterDefaultAllocator();
    JPH::Trace = TraceToStdout;
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = AssertFailed;
#endif
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
}

void ReleaseJolt() {
    if (--g_world_count > 0) {
        return;
    }
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
}

JPH::Vec3 ToJolt(const glm::vec3& v) {
    return JPH::Vec3(v.x, v.y, v.z);
}

JPH::Quat ToJolt(const glm::quat& q) {
    return JPH::Quat(q.x, q.y, q.z, q.w);
}

glm::vec3 ToGlm(JPH::Vec3Arg v) {
    return {v.GetX(), v.GetY(), v.GetZ()};
}

// World positions: Jolt's RVec3 is double (JPH_DOUBLE_PRECISION, see ports/joltphysics).
JPH::RVec3 ToJolt(const glm::dvec3& v) {
    return JPH::RVec3(v.x, v.y, v.z);
}

glm::dvec3 ToGlm(JPH::RVec3Arg v) {
    return {v.GetX(), v.GetY(), v.GetZ()};
}

glm::quat ToGlm(JPH::QuatArg q) {
    return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
}

void HashBytes(std::uint64_t& hash, const void* data, size_t size) {
    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;  // FNV-1a
    }
}

void HashVector(std::uint64_t& hash, const glm::vec3& v) {
    HashBytes(hash, &v.x, 3 * sizeof(float));
}

void HashVector(std::uint64_t& hash, const glm::dvec3& v) {
    HashBytes(hash, &v.x, 3 * sizeof(double));
}

static_assert(kDefaultConvexRadius == JPH::cDefaultConvexRadius);
static_assert(kMaxConvexHullCorners == JPH::ConvexHullShape::cMaxPointsInHull);

ShapeError MakeShapeError(ShapeProblem problem, std::string message) {
    ShapeError error;
    error.problem = problem;
    error.message = std::move(message);
    return error;
}

bool IsFinite(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool IsFinite(const glm::quat& q) {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

bool IsPlacementFinite(const BodySettings& settings) {
    return std::isfinite(settings.position.x) && std::isfinite(settings.position.y) && std::isfinite(settings.position.z) &&
           IsFinite(settings.rotation) && glm::dot(settings.rotation, settings.rotation) >= 1e-6f;
}

// The hull around the points, or nullptr and the reason. The checks here cover what Jolt does
// not treat as an error: NaN (asserts, or a hull of garbage), flat hulls (accepted with zero
// volume, so with no inside and no mass) and hulls past its corner limit (it stops adding
// corners and returns a smaller hull, with no error).
JPH::Ref<JPH::Shape> MakeConvexHull(const glm::vec3* points, int point_count, float convex_radius, ShapeError& error) {
    if (points == nullptr || point_count < 3) {
        error = MakeShapeError(ShapeProblem::NoPoints, "a convex hull needs at least 3 points, and 4 outside one plane");
        return nullptr;
    }
    if (!std::isfinite(convex_radius) || convex_radius < 0.0f) {
        error = MakeShapeError(ShapeProblem::BadSize, "the convex radius must not be negative");
        return nullptr;
    }
    JPH::Array<JPH::Vec3> jolt_points;
    jolt_points.reserve(static_cast<size_t>(point_count));
    for (int i = 0; i < point_count; ++i) {
        if (!IsFinite(points[i])) {
            error = MakeShapeError(ShapeProblem::NotFinite, "point " + std::to_string(i) + " is not a finite number");
            return nullptr;
        }
        jolt_points.push_back(ToJolt(points[i]));
    }
    const JPH::ConvexHullShapeSettings settings(jolt_points, convex_radius);
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) {
        // Jolt's own words for points on one spot or one line, or a hull it could not close.
        const std::string words = result.GetError().c_str();
        const bool flat = words.find("initial triangle") != std::string::npos;
        error = MakeShapeError(flat ? ShapeProblem::Flat : ShapeProblem::Refused, words);
        return nullptr;
    }
    const JPH::ConvexHullShape& hull = static_cast<const JPH::ConvexHullShape&>(*result.Get());
    // The inner radius is how far the nearest face is from the center of mass.
    if (hull.GetVolume() <= 0.0f || hull.GetInnerRadius() * 2.0f < kMinConvexHullThickness) {
        error = MakeShapeError(ShapeProblem::Flat, "the points lie on one plane, or the hull is thinner than " +
                                                       std::to_string(kMinConvexHullThickness) + " m");
        return nullptr;
    }
    if (static_cast<int>(hull.GetNumPoints()) >= kMaxConvexHullCorners) {
        // At the limit: the hull is whole if no point was left outside it.
        const JPH::Vec3 center = hull.GetCenterOfMass();
        constexpr float kTolerance = 0.001f;
        for (const JPH::Vec3& point : jolt_points) {
            for (JPH::uint face = 0; face < hull.GetNumFaces(); ++face) {
                if (hull.GetPlanes()[face].SignedDistance(point - center) > kTolerance) {
                    error = MakeShapeError(ShapeProblem::TooManyCorners, "the hull needs more than " +
                                                                             std::to_string(kMaxConvexHullCorners) + " corners");
                    return nullptr;
                }
            }
        }
    }
    return result.Get();
}

// One part of a compound as a shape, with nothing of its position; nullptr and the reason if
// it is bad. The convex radius follows AddBox and AddCylinder: it must fit inside the shape.
JPH::Ref<JPH::Shape> MakePartShape(const CompoundPart& part, ShapeError& error) {
    const auto bad_size = [&error](const char* text) {
        error = MakeShapeError(ShapeProblem::BadSize, text);
        return nullptr;
    };
    if (!std::isfinite(part.convex_radius) || !std::isfinite(part.radius) || !std::isfinite(part.half_height) ||
        !IsFinite(part.half_size)) {
        error = MakeShapeError(ShapeProblem::NotFinite, "a size is not a finite number");
        return nullptr;
    }
    JPH::ShapeSettings::ShapeResult result;
    switch (part.kind) {
    case ShapeKind::Box: {
        if (part.half_size.x <= 0.0f || part.half_size.y <= 0.0f || part.half_size.z <= 0.0f || part.convex_radius < 0.0f) {
            return bad_size("every half size must be above zero and the convex radius not negative");
        }
        const float smallest = glm::min(part.half_size.x, glm::min(part.half_size.y, part.half_size.z));
        result = JPH::BoxShapeSettings(ToJolt(part.half_size), glm::min(part.convex_radius, smallest * 0.5f)).Create();
        break;
    }
    case ShapeKind::Sphere:
        if (part.radius <= 0.0f) {
            return bad_size("the radius must be above zero");
        }
        result = JPH::SphereShapeSettings(part.radius).Create();
        break;
    case ShapeKind::Capsule:
        if (part.radius <= 0.0f || part.half_height <= 0.0f) {
            return bad_size("half height and radius must be above zero");
        }
        result = JPH::CapsuleShapeSettings(part.half_height, part.radius).Create();
        break;
    case ShapeKind::Cylinder: {
        if (part.radius <= 0.0f || part.half_height <= 0.0f || part.convex_radius < 0.0f) {
            return bad_size("half height and radius must be above zero and the convex radius not negative");
        }
        const float smallest = glm::min(part.half_height, part.radius);
        result = JPH::CylinderShapeSettings(part.half_height, part.radius, glm::min(part.convex_radius, smallest * 0.5f)).Create();
        break;
    }
    case ShapeKind::ConvexHull:
        return MakeConvexHull(part.points, part.point_count, part.convex_radius, error);
    }
    if (result.HasError()) {
        error = MakeShapeError(ShapeProblem::Refused, result.GetError().c_str());
        return nullptr;
    }
    return result.Get();
}

// Rotation from the part's Y axis to the direction from a to b, the shorter way around.
glm::quat RotationFromYTo(const glm::vec3& direction) {
    const float length = glm::length(direction);
    if (length <= 0.0f) {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    const glm::vec3 unit = direction / length;
    if (unit.y < -0.9999f) {
        return glm::quat(0.0f, 1.0f, 0.0f, 0.0f);  // half a turn around X
    }
    // The half-way quaternion: w = 1 + cos, xyz = sin times the axis, normalized.
    return glm::normalize(glm::quat(1.0f + unit.y, unit.z, 0.0f, -unit.x));
}

CompoundPart MakePartBetween(ShapeKind kind, const glm::vec3& a, const glm::vec3& b, float radius) {
    CompoundPart part;
    part.kind = kind;
    part.position = (a + b) * 0.5f;
    part.rotation = RotationFromYTo(b - a);
    part.half_height = glm::length(b - a) * 0.5f;
    part.radius = radius;
    return part;
}

struct Character {
    JPH::Ref<JPH::CharacterVirtual> character;
    glm::vec3 walk_velocity{0.0f};
    bool jump = false;
    float step_height = 0.4f;
    float jump_speed = 4.5f;
};

} // namespace

CompoundPart MakeCapsulePart(const glm::vec3& a, const glm::vec3& b, float radius) {
    return MakePartBetween(ShapeKind::Capsule, a, b, radius);
}

CompoundPart MakeCylinderPart(const glm::vec3& a, const glm::vec3& b, float radius) {
    return MakePartBetween(ShapeKind::Cylinder, a, b, radius);
}

BoneShape MakeBoneCapsule(int joint, const glm::vec3& a, const glm::vec3& b, float radius) {
    const CompoundPart part = MakePartBetween(ShapeKind::Capsule, a, b, radius);
    BoneShape shape;
    shape.joint = joint;
    shape.kind = ShapeKind::Capsule;
    shape.position = part.position;
    shape.rotation = part.rotation;
    shape.radius = part.radius;
    shape.half_height = part.half_height;
    return shape;
}

namespace {

// A bone shape body carries which set and which shape it is: (set index + 1) << 32 | shape.
constexpr JPH::uint64 kBoneUserDataShift = 32;

// Which bodies a ray may hit (RayFilter).
class RayBodyFilter final : public JPH::BodyFilter {
public:
    RayBodyFilter(const std::vector<JPH::BodyID>* ignored_bones, JPH::BodyID ignored_body)
        : ignored_bones_(ignored_bones), ignored_body_(ignored_body) {}
    bool ShouldCollide(const JPH::BodyID& id) const override {
        if (id == ignored_body_) {
            return false;
        }
        if (ignored_bones_ != nullptr) {
            for (const JPH::BodyID& bone : *ignored_bones_) {
                if (bone == id) {
                    return false;
                }
            }
        }
        return true;
    }

private:
    const std::vector<JPH::BodyID>* ignored_bones_;
    JPH::BodyID ignored_body_;
};

class RayObjectLayerFilter final : public JPH::ObjectLayerFilter {
public:
    explicit RayObjectLayerFilter(bool bones) : bones_(bones) {}
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return bones_ || layer != Layers::kBones; }

private:
    bool bones_;
};

class RayBroadPhaseLayerFilter final : public JPH::BroadPhaseLayerFilter {
public:
    explicit RayBroadPhaseLayerFilter(bool bones) : bones_(bones) {}
    bool ShouldCollide(JPH::BroadPhaseLayer layer) const override { return bones_ || layer != BroadPhaseLayers::kBones; }

private:
    bool bones_;
};

} // namespace

struct PhysicsWorld::Impl {
    PhysicsConfig config;
    BroadPhaseLayerInterface broad_phase_layers;
    ObjectVsBroadPhaseLayerFilter object_vs_broad_phase;
    ObjectLayerPairFilter object_pairs;
    std::unique_ptr<JPH::TempAllocatorImpl> temp_allocator;
    // One thread: results do not depend on which thread finishes first, and callbacks
    // arrive in a fixed order.
    std::unique_ptr<JPH::JobSystemSingleThreaded> jobs;
    std::unique_ptr<JPH::PhysicsSystem> system;

    // Indexed by handle id - 1. Removed entries stay, marked invalid, so that handle
    // numbers are never reused.
    std::vector<JPH::BodyID> bodies;
    std::vector<Character> characters;
    // Bone shapes, indexed by handle id - 1 (removed sets stay, empty).
    struct BoneShapeSet {
        std::vector<BoneShape> shapes;
        std::vector<JPH::BodyID> bodies;  // one per shape
        int joint_count = 0;
        bool alive = false;
    };
    std::vector<BoneShapeSet> bone_sets;

    BoneShapeSet& GetBoneShapes(BoneShapesHandle handle, const char* caller) {
        if (handle.id == 0 || handle.id > bone_sets.size() || !bone_sets[handle.id - 1].alive) {
            const std::string message = std::string("PhysicsWorld::") + caller + ": invalid or removed bone shapes handle";
            FatalError(message.c_str());
        }
        return bone_sets[handle.id - 1];
    }
    int body_count = 0;
    ShapeError last_shape_error;
    bool last_load_exact = false;

    JPH::BodyID GetBody(BodyHandle handle, const char* caller) const {
        if (handle.id == 0 || handle.id > bodies.size() || bodies[handle.id - 1].IsInvalid()) {
            const std::string message = std::string("PhysicsWorld::") + caller + ": invalid or removed body handle";
            FatalError(message.c_str());
        }
        return bodies[handle.id - 1];
    }

    Character& GetCharacter(CharacterHandle handle, const char* caller) {
        if (handle.id == 0 || handle.id > characters.size() || characters[handle.id - 1].character == nullptr) {
            const std::string message = std::string("PhysicsWorld::") + caller + ": invalid or removed character handle";
            FatalError(message.c_str());
        }
        return characters[handle.id - 1];
    }

    BodyHandle AddBody(const JPH::ShapeSettings& shape_settings, const BodySettings& settings, const char* caller) {
        const JPH::ShapeSettings::ShapeResult result = shape_settings.Create();
        if (result.HasError()) {
            const std::string message = std::string("PhysicsWorld::") + caller + ": " + result.GetError().c_str();
            FatalError(message.c_str());
        }
        return AddBody(result.Get(), settings);
    }

    BodyHandle AddBody(const JPH::Shape* shape, const BodySettings& settings) {
        JPH::BodyCreationSettings creation(shape, ToJolt(settings.position), ToJolt(glm::normalize(settings.rotation)),
                                           settings.dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static,
                                           settings.dynamic ? Layers::kMoving : Layers::kStatic);
        creation.mFriction = settings.friction;
        creation.mRestitution = settings.bounciness;
        if (settings.dynamic) {
            if (settings.mass <= 0.0f) {
                FatalError("PhysicsWorld: a dynamic body needs a mass above zero");
            }
            // Take the given mass and work out from the shape how hard the body is to spin.
            creation.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            creation.mMassPropertiesOverride.mMass = settings.mass;
            creation.mLinearVelocity = ToJolt(settings.velocity);
        }
        const JPH::BodyID id = system->GetBodyInterface().CreateAndAddBody(
            creation, settings.dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (id.IsInvalid()) {
            FatalError("PhysicsWorld: the world is full (see PhysicsConfig::max_bodies)");
        }
        bodies.push_back(id);
        ++body_count;
        BodyHandle handle;
        handle.id = static_cast<std::uint32_t>(bodies.size());
        return handle;
    }
};

PhysicsWorld::PhysicsWorld(const PhysicsConfig& config) : impl_(std::make_unique<Impl>()) {
    if (config.max_bodies < 1) {
        FatalError("PhysicsWorld: max_bodies must be at least 1");
    }
    AcquireJolt();
    impl_->config = config;
    // Scratch memory for one step; contact buffers grow with the number of bodies (16 MB for
    // the default 16384, as many kilobytes as bodies beyond that).
    impl_->temp_allocator =
        std::make_unique<JPH::TempAllocatorImpl>(static_cast<JPH::uint>(std::max(config.max_bodies, 16384)) * 1024u);
    impl_->jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
    impl_->system = std::make_unique<JPH::PhysicsSystem>();
    const JPH::uint max_bodies = static_cast<JPH::uint>(config.max_bodies);
    impl_->system->Init(max_bodies, 0, max_bodies * 4, max_bodies * 2, impl_->broad_phase_layers,
                        impl_->object_vs_broad_phase, impl_->object_pairs);
    impl_->system->SetGravity(ToJolt(config.gravity));
}

PhysicsWorld::~PhysicsWorld() {
    impl_->characters.clear();
    JPH::BodyInterface& bodies = impl_->system->GetBodyInterface();
    for (const JPH::BodyID id : impl_->bodies) {
        if (!id.IsInvalid()) {
            bodies.RemoveBody(id);
            bodies.DestroyBody(id);
        }
    }
    impl_->system.reset();
    impl_->jobs.reset();
    impl_->temp_allocator.reset();
    ReleaseJolt();
}

BodyHandle PhysicsWorld::AddBox(const glm::vec3& half_size, const BodySettings& settings) {
    if (half_size.x <= 0.0f || half_size.y <= 0.0f || half_size.z <= 0.0f) {
        FatalError("PhysicsWorld::AddBox: every half size must be above zero");
    }
    // Jolt rounds the edges of a box slightly; the rounding must fit inside the box.
    const float smallest = glm::min(half_size.x, glm::min(half_size.y, half_size.z));
    const JPH::BoxShapeSettings shape(ToJolt(half_size), glm::min(JPH::cDefaultConvexRadius, smallest * 0.5f));
    return impl_->AddBody(shape, settings, "AddBox");
}

BodyHandle PhysicsWorld::AddSphere(float radius, const BodySettings& settings) {
    if (radius <= 0.0f) {
        FatalError("PhysicsWorld::AddSphere: the radius must be above zero");
    }
    const JPH::SphereShapeSettings shape(radius);
    return impl_->AddBody(shape, settings, "AddSphere");
}

BodyHandle PhysicsWorld::AddCylinder(float half_height, float radius, const BodySettings& settings) {
    if (half_height <= 0.0f || radius <= 0.0f) {
        FatalError("PhysicsWorld::AddCylinder: half height and radius must be above zero");
    }
    const float smallest = glm::min(half_height, radius);
    const JPH::CylinderShapeSettings shape(half_height, radius, glm::min(JPH::cDefaultConvexRadius, smallest * 0.5f));
    return impl_->AddBody(shape, settings, "AddCylinder");
}

BodyHandle PhysicsWorld::AddCapsule(float half_height, float radius, const BodySettings& settings) {
    if (half_height <= 0.0f || radius <= 0.0f) {
        FatalError("PhysicsWorld::AddCapsule: half height and radius must be above zero");
    }
    const JPH::CapsuleShapeSettings shape(half_height, radius);
    return impl_->AddBody(shape, settings, "AddCapsule");
}

BodyHandle PhysicsWorld::AddMesh(const glm::vec3* vertices, int vertex_count, const std::uint32_t* indices, int index_count,
                                 const BodySettings& settings) {
    if (vertices == nullptr || indices == nullptr || vertex_count < 3 || index_count < 3 || index_count % 3 != 0) {
        FatalError("PhysicsWorld::AddMesh: needs at least one triangle and an index count divisible by 3");
    }
    if (settings.dynamic) {
        FatalError("PhysicsWorld::AddMesh: a triangle mesh cannot be dynamic; use boxes, spheres, cylinders or capsules");
    }
    JPH::VertexList vertex_list;
    vertex_list.reserve(static_cast<size_t>(vertex_count));
    for (int i = 0; i < vertex_count; ++i) {
        vertex_list.push_back(JPH::Float3(vertices[i].x, vertices[i].y, vertices[i].z));
    }
    JPH::IndexedTriangleList triangles;
    triangles.reserve(static_cast<size_t>(index_count / 3));
    for (int i = 0; i < index_count; i += 3) {
        if (indices[i] >= static_cast<std::uint32_t>(vertex_count) || indices[i + 1] >= static_cast<std::uint32_t>(vertex_count) ||
            indices[i + 2] >= static_cast<std::uint32_t>(vertex_count)) {
            FatalError("PhysicsWorld::AddMesh: an index points past the last vertex");
        }
        triangles.push_back(JPH::IndexedTriangle(indices[i], indices[i + 1], indices[i + 2]));
    }
    const JPH::MeshShapeSettings shape(std::move(vertex_list), std::move(triangles));
    return impl_->AddBody(shape, settings, "AddMesh");
}

BodyHandle PhysicsWorld::AddConvexHull(const glm::vec3* points, int point_count, float convex_radius, const BodySettings& settings) {
    ShapeError error;
    JPH::Ref<JPH::Shape> shape;
    if (!IsPlacementFinite(settings)) {
        error = MakeShapeError(ShapeProblem::NotFinite, "the body's position or rotation is not a finite number");
    } else {
        shape = MakeConvexHull(points, point_count, convex_radius, error);
    }
    if (shape == nullptr) {
        error.message = "PhysicsWorld::AddConvexHull: " + error.message;
        impl_->last_shape_error = std::move(error);
        return BodyHandle{};
    }
    impl_->last_shape_error = ShapeError{};
    return impl_->AddBody(shape, settings);
}

BodyHandle PhysicsWorld::AddConvexHull(const glm::vec3* points, int point_count, const BodySettings& settings) {
    return AddConvexHull(points, point_count, kDefaultConvexRadius, settings);
}

BodyHandle PhysicsWorld::AddCompound(const CompoundPart* parts, int part_count, const BodySettings& settings) {
    if (settings.dynamic) {
        FatalError("PhysicsWorld::AddCompound: a compound cannot be dynamic");
    }
    const auto fail = [this](ShapeProblem problem, int part, const std::string& text) {
        ShapeError& error = impl_->last_shape_error;
        error.problem = problem;
        error.part = part;
        error.message = "PhysicsWorld::AddCompound: ";
        if (part >= 0) {
            error.message += "part " + std::to_string(part) + ": ";
        }
        error.message += text;
        return BodyHandle{};
    };
    if (parts == nullptr || part_count < 1) {
        return fail(ShapeProblem::NoPoints, -1, "a compound needs at least one part");
    }
    if (!IsPlacementFinite(settings)) {
        return fail(ShapeProblem::NotFinite, -1, "the body's position or rotation is not a finite number");
    }
    JPH::StaticCompoundShapeSettings compound;
    for (int i = 0; i < part_count; ++i) {
        const CompoundPart& part = parts[i];
        if (!IsFinite(part.position) || !IsFinite(part.rotation)) {
            return fail(ShapeProblem::NotFinite, i, "the position or rotation is not a finite number");
        }
        if (glm::dot(part.rotation, part.rotation) < 1e-6f) {
            return fail(ShapeProblem::BadSize, i, "the rotation is not a rotation (all zero)");
        }
        ShapeError error;
        const JPH::Ref<JPH::Shape> shape = MakePartShape(part, error);
        if (shape == nullptr) {
            return fail(error.problem, i, error.message);
        }
        compound.AddShape(ToJolt(part.position), ToJolt(glm::normalize(part.rotation)), shape.GetPtr());
    }
    const JPH::ShapeSettings::ShapeResult result = compound.Create(*impl_->temp_allocator);
    if (result.HasError()) {
        return fail(ShapeProblem::Refused, -1, result.GetError().c_str());
    }
    impl_->last_shape_error = ShapeError{};
    return impl_->AddBody(result.Get(), settings);
}

const ShapeError& PhysicsWorld::GetLastShapeError() const {
    return impl_->last_shape_error;
}

BodyHandle PhysicsWorld::AddHeightField(const float* heights, int size, float spacing, const glm::dvec3& origin, float friction) {
    if (heights == nullptr || size < 4 || spacing <= 0.0f) {
        FatalError("PhysicsWorld::AddHeightField: needs at least 4 x 4 heights and a spacing above zero");
    }
    // The shape's own coordinates count in grid points; the scale turns them into meters.
    JPH::HeightFieldShapeSettings shape(heights, JPH::Vec3::sZero(), JPH::Vec3(spacing, 1.0f, spacing),
                                        static_cast<JPH::uint32>(size));
    // Jolt stores the land in blocks and needs at least two of them along each edge.
    while (shape.mBlockSize > 2 && static_cast<JPH::uint32>(size) / shape.mBlockSize < 2) {
        shape.mBlockSize /= 2;
    }
    BodySettings settings;
    settings.position = origin;
    settings.friction = friction;
    return impl_->AddBody(shape, settings, "AddHeightField");
}

void PhysicsWorld::RemoveBody(BodyHandle body) {
    const JPH::BodyID id = impl_->GetBody(body, "RemoveBody");
    JPH::BodyInterface& bodies = impl_->system->GetBodyInterface();
    bodies.RemoveBody(id);
    bodies.DestroyBody(id);
    impl_->bodies[body.id - 1] = JPH::BodyID();
    --impl_->body_count;
}

int PhysicsWorld::GetBodyCount() const {
    return impl_->body_count;
}

std::uint32_t PhysicsWorld::GetLastBodyId() const {
    return static_cast<std::uint32_t>(impl_->bodies.size());
}

bool PhysicsWorld::IsBody(BodyHandle body) const {
    return body.id != 0 && body.id <= impl_->bodies.size() && !impl_->bodies[body.id - 1].IsInvalid();
}

bool PhysicsWorld::IsDynamic(BodyHandle body) const {
    return impl_->system->GetBodyInterface().GetMotionType(impl_->GetBody(body, "IsDynamic")) == JPH::EMotionType::Dynamic;
}

void PhysicsWorld::GetBounds(BodyHandle body, glm::dvec3& bounds_min, glm::dvec3& bounds_max) const {
    const JPH::AABox box =
        impl_->system->GetBodyInterface().GetTransformedShape(impl_->GetBody(body, "GetBounds")).GetWorldSpaceBounds();
    bounds_min = ToGlm(box.mMin);
    bounds_max = ToGlm(box.mMax);
}

glm::dvec3 PhysicsWorld::GetPosition(BodyHandle body) const {
    return ToGlm(impl_->system->GetBodyInterface().GetPosition(impl_->GetBody(body, "GetPosition")));
}

glm::quat PhysicsWorld::GetRotation(BodyHandle body) const {
    return ToGlm(impl_->system->GetBodyInterface().GetRotation(impl_->GetBody(body, "GetRotation")));
}

glm::vec3 PhysicsWorld::GetVelocity(BodyHandle body) const {
    return ToGlm(impl_->system->GetBodyInterface().GetLinearVelocity(impl_->GetBody(body, "GetVelocity")));
}

glm::vec3 PhysicsWorld::GetAngularVelocity(BodyHandle body) const {
    return ToGlm(impl_->system->GetBodyInterface().GetAngularVelocity(impl_->GetBody(body, "GetAngularVelocity")));
}

Transform PhysicsWorld::GetTransform(BodyHandle body) const {
    const JPH::BodyID id = impl_->GetBody(body, "GetTransform");
    JPH::RVec3 position;
    JPH::Quat rotation;
    impl_->system->GetBodyInterface().GetPositionAndRotation(id, position, rotation);
    return Transform(ToGlm(position), ToGlm(rotation));
}

bool PhysicsWorld::IsAsleep(BodyHandle body) const {
    return !impl_->system->GetBodyInterface().IsActive(impl_->GetBody(body, "IsAsleep"));
}

void PhysicsWorld::SetPosition(BodyHandle body, const glm::dvec3& position, const glm::quat& rotation) {
    impl_->system->GetBodyInterface().SetPositionAndRotation(impl_->GetBody(body, "SetPosition"), ToJolt(position),
                                                            ToJolt(glm::normalize(rotation)), JPH::EActivation::Activate);
}

void PhysicsWorld::SetVelocity(BodyHandle body, const glm::vec3& velocity) {
    impl_->system->GetBodyInterface().SetLinearVelocity(impl_->GetBody(body, "SetVelocity"), ToJolt(velocity));
}

void PhysicsWorld::AddImpulse(BodyHandle body, const glm::vec3& impulse) {
    impl_->system->GetBodyInterface().AddImpulse(impl_->GetBody(body, "AddImpulse"), ToJolt(impulse));
}

CharacterHandle PhysicsWorld::AddCharacter(const CharacterSettings& settings) {
    if (settings.radius <= 0.0f || settings.height <= settings.radius * 2.0f) {
        FatalError("PhysicsWorld::AddCharacter: the height must be more than twice the radius");
    }
    // A capsule whose lowest point is the character's position (its feet).
    const float half_height = settings.height * 0.5f - settings.radius;
    const JPH::RotatedTranslatedShapeSettings shape(JPH::Vec3(0.0f, half_height + settings.radius, 0.0f),
                                                    JPH::Quat::sIdentity(),
                                                    new JPH::CapsuleShape(half_height, settings.radius));
    const JPH::ShapeSettings::ShapeResult result = shape.Create();
    if (result.HasError()) {
        FatalError("PhysicsWorld::AddCharacter: cannot create the character's shape");
    }
    JPH::Ref<JPH::CharacterVirtualSettings> character_settings = new JPH::CharacterVirtualSettings();
    character_settings->mShape = result.Get();
    character_settings->mMaxSlopeAngle = glm::radians(settings.max_slope_degrees);
    // Only what touches the rounded bottom of the capsule counts as ground to stand on.
    character_settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -settings.radius);

    Character character;
    character.character = new JPH::CharacterVirtual(character_settings, ToJolt(settings.position), JPH::Quat::sIdentity(), 0,
                                                    impl_->system.get());
    character.step_height = settings.step_height;
    character.jump_speed = settings.jump_speed;
    impl_->characters.push_back(std::move(character));
    CharacterHandle handle;
    handle.id = static_cast<std::uint32_t>(impl_->characters.size());
    return handle;
}

void PhysicsWorld::RemoveCharacter(CharacterHandle character) {
    impl_->GetCharacter(character, "RemoveCharacter").character = nullptr;
}

void PhysicsWorld::SetCharacterInput(CharacterHandle character, const glm::vec3& walk_velocity, bool jump) {
    Character& entry = impl_->GetCharacter(character, "SetCharacterInput");
    entry.walk_velocity = {walk_velocity.x, 0.0f, walk_velocity.z};
    entry.jump = jump;
}

glm::dvec3 PhysicsWorld::GetCharacterPosition(CharacterHandle character) const {
    return ToGlm(impl_->GetCharacter(character, "GetCharacterPosition").character->GetPosition());
}

glm::vec3 PhysicsWorld::GetCharacterVelocity(CharacterHandle character) const {
    return ToGlm(impl_->GetCharacter(character, "GetCharacterVelocity").character->GetLinearVelocity());
}

bool PhysicsWorld::IsCharacterOnGround(CharacterHandle character) const {
    return impl_->GetCharacter(character, "IsCharacterOnGround").character->GetGroundState() ==
           JPH::CharacterVirtual::EGroundState::OnGround;
}

void PhysicsWorld::SetCharacterPosition(CharacterHandle character, const glm::dvec3& position) {
    impl_->GetCharacter(character, "SetCharacterPosition").character->SetPosition(ToJolt(position));
}

void PhysicsWorld::Step(float delta_seconds) {
    if (delta_seconds <= 0.0f) {
        FatalError("PhysicsWorld::Step: the step length must be above zero");
    }
    JPH::PhysicsSystem& system = *impl_->system;
    const JPH::Vec3 gravity = system.GetGravity();

    // Characters first, in the order they were added, then the bodies.
    for (Character& entry : impl_->characters) {
        if (entry.character == nullptr) {
            continue;
        }
        JPH::CharacterVirtual& character = *entry.character;
        // Keep the vertical speed the character has (falling, rising in a jump); standing
        // on something, take that thing's vertical speed instead.
        character.UpdateGroundVelocity();
        const bool on_ground = character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        float vertical = character.GetLinearVelocity().GetY();
        if (on_ground) {
            vertical = character.GetGroundVelocity().GetY();
            if (entry.jump) {
                vertical += entry.jump_speed;
            }
        }
        // Standing on something, gravity is left out: it would make the character creep
        // down every slope. Walking downhill, the "stick to floor" step keeps it on the ground.
        if (!on_ground || entry.jump) {
            vertical += gravity.GetY() * delta_seconds;
        }
        character.SetLinearVelocity(JPH::Vec3(entry.walk_velocity.x, vertical, entry.walk_velocity.z));

        JPH::CharacterVirtual::ExtendedUpdateSettings update;
        update.mWalkStairsStepUp = JPH::Vec3(0.0f, entry.step_height, 0.0f);
        update.mStickToFloorStepDown = JPH::Vec3(0.0f, -entry.step_height, 0.0f);
        character.ExtendedUpdate(delta_seconds, gravity, update, system.GetDefaultBroadPhaseLayerFilter(Layers::kMoving),
                                 system.GetDefaultLayerFilter(Layers::kMoving), JPH::BodyFilter(), JPH::ShapeFilter(),
                                 *impl_->temp_allocator);
        entry.jump = false;
    }

    const JPH::EPhysicsUpdateError error = system.Update(delta_seconds, 1, impl_->temp_allocator.get(), impl_->jobs.get());
    if (error != JPH::EPhysicsUpdateError::None) {
        FatalError("PhysicsWorld::Step: the world ran out of room for contacts (too many bodies touching at once)");
    }
}

RayHit PhysicsWorld::CastRay(const glm::dvec3& origin, const glm::vec3& direction, float max_distance) const {
    RayFilter filter;
    filter.hit_bone_shapes = false;
    return CastRay(origin, direction, max_distance, filter);
}

RayHit PhysicsWorld::CastRay(const glm::dvec3& origin, const glm::vec3& direction, float max_distance, const RayFilter& filter) const {
    RayHit hit;
    const float length = glm::length(direction);
    if (length <= 0.0f || max_distance <= 0.0f) {
        return hit;
    }
    const glm::vec3 unit = direction / length;
    const JPH::RRayCast ray(ToJolt(origin), ToJolt(unit * max_distance));
    JPH::RayCastResult result;
    const std::vector<JPH::BodyID>* ignored_bones = nullptr;
    if (filter.ignore_bone_shapes.id != 0) {
        ignored_bones = &impl_->GetBoneShapes(filter.ignore_bone_shapes, "CastRay").bodies;
    }
    const JPH::BodyID ignored_body = filter.ignore_body.id != 0 ? impl_->GetBody(filter.ignore_body, "CastRay") : JPH::BodyID();
    const RayBroadPhaseLayerFilter broad_phase(filter.hit_bone_shapes);
    const RayObjectLayerFilter layers(filter.hit_bone_shapes);
    const RayBodyFilter bodies(ignored_bones, ignored_body);
    if (!impl_->system->GetNarrowPhaseQuery().CastRay(ray, result, broad_phase, layers, bodies)) {
        return hit;
    }
    hit.hit = true;
    hit.distance = result.mFraction * max_distance;
    hit.position = origin + glm::dvec3(unit) * static_cast<double>(hit.distance);
    {
        const JPH::BodyLockRead lock(impl_->system->GetBodyLockInterface(), result.mBodyID);
        if (lock.Succeeded()) {
            hit.normal = ToGlm(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, ToJolt(hit.position)));
            const JPH::uint64 bone = lock.GetBody().GetUserData();
            if (bone != 0) {
                const std::size_t set = static_cast<std::size_t>(bone >> kBoneUserDataShift) - 1;
                hit.bone_shapes.id = static_cast<std::uint32_t>(set + 1);
                hit.bone_shape = static_cast<int>(bone & 0xffffffffu);
                hit.joint = impl_->bone_sets[set].shapes[static_cast<std::size_t>(hit.bone_shape)].joint;
                return hit;
            }
        }
    }
    for (size_t i = 0; i < impl_->bodies.size(); ++i) {
        if (impl_->bodies[i] == result.mBodyID) {
            hit.body.id = static_cast<std::uint32_t>(i + 1);
            break;
        }
    }
    return hit;
}

BoneShapesHandle PhysicsWorld::AddBoneShapes(const BoneShape* shapes, int shape_count, int joint_count) {
    if (shapes == nullptr || shape_count < 1 || joint_count < 1) {
        FatalError("PhysicsWorld::AddBoneShapes: needs at least one shape and a skeleton with joints");
    }
    Impl& impl = *impl_;
    impl.bone_sets.emplace_back();
    Impl::BoneShapeSet& set = impl.bone_sets.back();
    set.alive = true;
    set.joint_count = joint_count;
    set.shapes.assign(shapes, shapes + shape_count);
    const JPH::uint64 set_bits = static_cast<JPH::uint64>(impl.bone_sets.size()) << kBoneUserDataShift;
    JPH::BodyInterface& body_interface = impl.system->GetBodyInterface();
    for (int i = 0; i < shape_count; ++i) {
        const BoneShape& shape = shapes[i];
        if (shape.joint < 0 || shape.joint >= joint_count) {
            FatalError("PhysicsWorld::AddBoneShapes: a shape's joint is not in the skeleton");
        }
        JPH::ShapeSettings::ShapeResult made;
        if (shape.kind == ShapeKind::Capsule && shape.radius > 0.0f && shape.half_height > 0.0f) {
            made = JPH::CapsuleShapeSettings(shape.half_height, shape.radius).Create();
        } else if (shape.kind == ShapeKind::Sphere && shape.radius > 0.0f) {
            made = JPH::SphereShapeSettings(shape.radius).Create();
        } else if (shape.kind == ShapeKind::Box && glm::all(glm::greaterThan(shape.half_size, glm::vec3(0.0f)))) {
            const float smallest = glm::min(shape.half_size.x, glm::min(shape.half_size.y, shape.half_size.z));
            made = JPH::BoxShapeSettings(ToJolt(shape.half_size), glm::min(kDefaultConvexRadius, smallest * 0.5f)).Create();
        } else {
            FatalError("PhysicsWorld::AddBoneShapes: a shape must be a box, sphere or capsule with sizes above zero");
        }
        if (made.HasError()) {
            const std::string message = std::string("PhysicsWorld::AddBoneShapes: ") + made.GetError().c_str();
            FatalError(message.c_str());
        }
        // Where the shape is in the model's own space until the first pose.
        JPH::BodyCreationSettings creation(made.Get(), ToJolt(glm::dvec3(shape.position)), ToJolt(glm::normalize(shape.rotation)),
                                           JPH::EMotionType::Kinematic, Layers::kBones);
        creation.mUserData = set_bits | static_cast<JPH::uint64>(i);
        const JPH::BodyID id = body_interface.CreateAndAddBody(creation, JPH::EActivation::DontActivate);
        if (id.IsInvalid()) {
            FatalError("PhysicsWorld: the world is full (see PhysicsConfig::max_bodies)");
        }
        set.bodies.push_back(id);
    }
    BoneShapesHandle handle;
    handle.id = static_cast<std::uint32_t>(impl.bone_sets.size());
    return handle;
}

void PhysicsWorld::RemoveBoneShapes(BoneShapesHandle bone_shapes) {
    Impl::BoneShapeSet& set = impl_->GetBoneShapes(bone_shapes, "RemoveBoneShapes");
    JPH::BodyInterface& body_interface = impl_->system->GetBodyInterface();
    for (const JPH::BodyID id : set.bodies) {
        body_interface.RemoveBody(id);
        body_interface.DestroyBody(id);
    }
    set.bodies.clear();
    set.shapes.clear();
    set.alive = false;
}

void PhysicsWorld::SetBoneShapesPose(BoneShapesHandle bone_shapes, const glm::dvec3& origin, const glm::mat4& local,
                                     const glm::mat4* joint_matrices, int joint_count) {
    Impl::BoneShapeSet& set = impl_->GetBoneShapes(bone_shapes, "SetBoneShapesPose");
    if (joint_matrices == nullptr || joint_count != set.joint_count) {
        FatalError("PhysicsWorld::SetBoneShapesPose: needs one joint matrix per joint of the skeleton the shapes were made for");
    }
    JPH::BodyInterface& body_interface = impl_->system->GetBodyInterface();
    for (std::size_t i = 0; i < set.shapes.size(); ++i) {
        const BoneShape& shape = set.shapes[i];
        // As the joint's vertices move: the model's place times the joint's matrix, then the shape.
        const glm::mat4 placed = local * joint_matrices[shape.joint];
        // Turn and move only: the axes made square and of length 1.
        glm::vec3 x = glm::normalize(glm::vec3(placed[0]));
        glm::vec3 y = glm::vec3(placed[1]);
        y = glm::normalize(y - x * glm::dot(x, y));
        const glm::vec3 z = glm::cross(x, y);
        const glm::quat turn = glm::normalize(glm::quat_cast(glm::mat3(x, y, z)));
        const glm::vec3 center = glm::vec3(placed * glm::vec4(shape.position, 1.0f));
        body_interface.SetPositionAndRotation(set.bodies[i], ToJolt(origin + glm::dvec3(center)), ToJolt(glm::normalize(turn * shape.rotation)),
                                              JPH::EActivation::DontActivate);
    }
}

std::uint64_t PhysicsWorld::HashState() const {
    std::uint64_t hash = 14695981039346656037ull;
    const JPH::BodyInterface& bodies = impl_->system->GetBodyInterface();
    for (const JPH::BodyID id : impl_->bodies) {
        if (id.IsInvalid()) {
            continue;
        }
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(id, position, rotation);
        HashVector(hash, ToGlm(position));
        const glm::quat q = ToGlm(rotation);
        HashBytes(hash, &q, sizeof(q));
        HashVector(hash, ToGlm(bodies.GetLinearVelocity(id)));
        HashVector(hash, ToGlm(bodies.GetAngularVelocity(id)));
    }
    for (const Character& entry : impl_->characters) {
        if (entry.character != nullptr) {
            HashVector(hash, ToGlm(entry.character->GetPosition()));
            HashVector(hash, ToGlm(entry.character->GetLinearVelocity()));
        }
    }
    for (const Impl::BoneShapeSet& set : impl_->bone_sets) {
        for (const JPH::BodyID id : set.bodies) {
            JPH::RVec3 position;
            JPH::Quat rotation;
            bodies.GetPositionAndRotation(id, position, rotation);
            HashVector(hash, ToGlm(position));
            const glm::quat q = ToGlm(rotation);
            HashBytes(hash, &q, sizeof(q));
        }
    }
    return hash;
}

namespace {

std::string FormatState(double value, int digits) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.*g", digits, value);
    return buffer;
}

std::string FormatVec(const glm::dvec3& v) {
    return FormatState(v.x, 17) + " " + FormatState(v.y, 17) + " " + FormatState(v.z, 17);
}

std::string FormatVec(const glm::vec3& v) {
    return FormatState(v.x, 9) + " " + FormatState(v.y, 9) + " " + FormatState(v.z, 9);
}

template <typename T>
bool ParseStateNumber(const std::string& text, T& value) {
    const std::from_chars_result parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && !text.empty();
}

// Reads `count` numbers after the word at words[at] ("position 1 2 3").
template <typename T>
bool ReadNumbers(const std::vector<std::string>& words, const char* key, int count, T* out) {
    for (size_t i = 0; i + static_cast<size_t>(count) < words.size(); ++i) {
        if (words[i] == key) {
            for (int k = 0; k < count; ++k) {
                if (!ParseStateNumber(words[i + 1 + static_cast<size_t>(k)], out[k])) {
                    return false;
                }
            }
            return true;
        }
    }
    return false;
}

std::string FindWordAfter(const std::vector<std::string>& words, const char* key) {
    for (size_t i = 0; i + 1 < words.size(); ++i) {
        if (words[i] == key) {
            return words[i + 1];
        }
    }
    return {};
}

std::string RecorderToBase64(const JPH::StateRecorderImpl& recorder) {
    const std::string data = recorder.GetData();
    return EncodeBase64(data.data(), data.size());
}

bool RecorderFromBase64(const std::string& text, JPH::StateRecorderImpl& recorder) {
    std::vector<std::uint8_t> bytes;
    if (!DecodeBase64(text, bytes)) {
        return false;
    }
    recorder.WriteBytes(bytes.data(), bytes.size());
    recorder.Rewind();
    return true;
}

} // namespace

std::string PhysicsWorld::SaveState() const {
    const Impl& impl = *impl_;
    const JPH::BodyInterface& bodies = impl.system->GetBodyInterface();
    std::string text = "poligon-physics 1\n";
    // Jolt's ids of the bodies by handle: LoadState restores Jolt's state of the world only into a world
    // whose ids are the same.
    std::string ids;
    for (std::uint32_t handle = 1; handle <= impl.bodies.size(); ++handle) {
        const JPH::BodyID id = impl.bodies[handle - 1];
        ids += (handle > 1 ? " " : "") + (id.IsInvalid() ? std::string("-") : std::to_string(id.GetIndexAndSequenceNumber()));
        if (id.IsInvalid()) {
            continue;
        }
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(id, position, rotation);
        const glm::quat q = ToGlm(rotation);
        text += "body " + std::to_string(handle) + " position " + FormatVec(ToGlm(position)) + " rotation " + FormatState(q.x, 9) + " " +
                FormatState(q.y, 9) + " " + FormatState(q.z, 9) + " " + FormatState(q.w, 9) + " velocity " + FormatVec(ToGlm(bodies.GetLinearVelocity(id))) +
                " spin " + FormatVec(ToGlm(bodies.GetAngularVelocity(id))) + " asleep " + (bodies.IsActive(id) ? "0" : "1") + "\n";
    }
    for (std::uint32_t handle = 1; handle <= impl.characters.size(); ++handle) {
        const Character& entry = impl.characters[handle - 1];
        if (entry.character == nullptr) {
            continue;
        }
        JPH::StateRecorderImpl recorder;
        entry.character->SaveState(recorder);
        const bool on_ground = entry.character->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        text += "character " + std::to_string(handle) + " position " + FormatVec(ToGlm(entry.character->GetPosition())) + " velocity " +
                FormatVec(ToGlm(entry.character->GetLinearVelocity())) + " on_ground " + (on_ground ? "1" : "0") + " jolt " +
                RecorderToBase64(recorder) + "\n";
    }
    JPH::StateRecorderImpl world;
    impl.system->SaveState(world, JPH::EStateRecorderState::All);
    text += "bodies " + ids + "\n";
    text += "jolt " + RecorderToBase64(world) + "\n";
    return text;
}

bool PhysicsWorld::LoadState(const std::string& text, std::string& error, std::vector<std::string>* skipped) {
    Impl& impl = *impl_;
    impl.last_load_exact = false;
    std::istringstream stream(text);
    std::string line;
    int number = 0;
    const auto fail = [&](const std::string& reason) {
        error = "physics state, line " + std::to_string(number) + ": " + reason;
        return false;
    };
    struct BodyLine {
        std::uint32_t handle = 0;
        double position[3] = {};
        float rotation[4] = {};
        float velocity[3] = {};
        float spin[3] = {};
        int asleep = 0;
    };
    std::vector<BodyLine> body_lines;
    std::vector<std::pair<std::uint32_t, std::string>> character_states;
    std::string ids;
    std::string world_state;
    bool header = false;
    while (std::getline(stream, line)) {
        ++number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream line_words(line);
        std::vector<std::string> words;
        for (std::string word; line_words >> word;) {
            words.push_back(word);
        }
        if (words.empty()) {
            continue;
        }
        if (!header) {
            if (line != "poligon-physics 1") {
                return fail("expected \"poligon-physics 1\"");
            }
            header = true;
            continue;
        }
        if (words[0] == "body") {
            BodyLine body;
            if (words.size() < 2 || !ParseStateNumber(words[1], body.handle) || !ReadNumbers(words, "position", 3, body.position) ||
                !ReadNumbers(words, "rotation", 4, body.rotation) || !ReadNumbers(words, "velocity", 3, body.velocity) ||
                !ReadNumbers(words, "spin", 3, body.spin) || !ReadNumbers(words, "asleep", 1, &body.asleep)) {
                return fail("expected \"body HANDLE position X Y Z rotation X Y Z W velocity X Y Z spin X Y Z asleep 0|1\"");
            }
            body_lines.push_back(body);
        } else if (words[0] == "character") {
            std::uint32_t handle = 0;
            const std::string state = FindWordAfter(words, "jolt");
            if (words.size() < 2 || !ParseStateNumber(words[1], handle) || state.empty()) {
                return fail("expected \"character HANDLE ... jolt BASE64\"");
            }
            character_states.emplace_back(handle, state);
        } else if (words[0] == "bodies") {
            ids = line.substr(std::min(line.size(), std::string("bodies ").size()));
        } else if (words[0] == "jolt" && words.size() == 2) {
            world_state = words[1];
        } else {
            return fail("unknown word \"" + words[0] + "\" (body, character, bodies, jolt)");
        }
    }
    if (!header) {
        number = 1;
        return fail("expected \"poligon-physics 1\"");
    }

    // Jolt's state of the whole world, when the world has the same bodies under the same ids.
    std::string current_ids;
    for (std::uint32_t handle = 1; handle <= impl.bodies.size(); ++handle) {
        const JPH::BodyID id = impl.bodies[handle - 1];
        current_ids += (handle > 1 ? " " : "") + (id.IsInvalid() ? std::string("-") : std::to_string(id.GetIndexAndSequenceNumber()));
    }
    bool exact = false;
    if (!world_state.empty() && ids == current_ids) {
        JPH::StateRecorderImpl recorder;
        exact = RecorderFromBase64(world_state, recorder) && impl.system->RestoreState(recorder);
    }
    if (!exact) {
        JPH::BodyInterface& bodies = impl.system->GetBodyInterface();
        for (const BodyLine& body : body_lines) {
            if (body.handle == 0 || body.handle > impl.bodies.size() || impl.bodies[body.handle - 1].IsInvalid()) {
                if (skipped != nullptr) {
                    skipped->push_back("body " + std::to_string(body.handle));
                }
                continue;
            }
            const JPH::BodyID id = impl.bodies[body.handle - 1];
            const glm::quat rotation(body.rotation[3], body.rotation[0], body.rotation[1], body.rotation[2]);
            bodies.SetPositionAndRotation(id, ToJolt(glm::dvec3(body.position[0], body.position[1], body.position[2])), ToJolt(glm::normalize(rotation)),
                                          JPH::EActivation::DontActivate);
            if (bodies.GetMotionType(id) == JPH::EMotionType::Static) {
                continue;
            }
            bodies.SetLinearAndAngularVelocity(id, JPH::Vec3(body.velocity[0], body.velocity[1], body.velocity[2]),
                                               JPH::Vec3(body.spin[0], body.spin[1], body.spin[2]));
            if (body.asleep != 0) {
                bodies.DeactivateBody(id);
            } else {
                bodies.ActivateBody(id);
            }
        }
    }
    for (const auto& [handle, state] : character_states) {
        if (handle == 0 || handle > impl.characters.size() || impl.characters[handle - 1].character == nullptr) {
            if (skipped != nullptr) {
                skipped->push_back("character " + std::to_string(handle));
            }
            continue;
        }
        JPH::StateRecorderImpl recorder;
        if (!RecorderFromBase64(state, recorder)) {
            error = "physics state: character " + std::to_string(handle) + ": the jolt state is no base64";
            return false;
        }
        impl.characters[handle - 1].character->RestoreState(recorder);
        if (recorder.IsFailed()) {
            error = "physics state: character " + std::to_string(handle) + ": the jolt state is cut short";
            return false;
        }
    }
    impl.last_load_exact = exact;
    return true;
}

bool PhysicsWorld::WasLastLoadExact() const {
    return impl_->last_load_exact;
}

} // namespace poligon
