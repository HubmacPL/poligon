// Checks convex hulls and static compounds: a character cannot walk through a hull or any
// part of a compound, rays hit rotated parts, bad data gives an invalid handle and a reason
// instead of ending the program, runs are repeatable bit for bit, and a patch of them from a
// PatchSource gives the same result in Background and Immediate mode and leaves when detached.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "poligon/physics/physics.h"
#include "poligon/world/streaming.h"
#include "test_support.h"

namespace {

constexpr float kTick = 1.0f / 60.0f;

bool Near(double value, double expected, double tolerance) {
    const bool near = std::fabs(value - expected) <= tolerance;
    if (!near) {
        std::printf("  got %.4f, expected %.4f +- %.4f\n", value, expected, tolerance);
    }
    return near;
}

void AddFloor(poligon::PhysicsWorld& world) {
    poligon::BodySettings floor;
    floor.position = {0.0, -0.5, 0.0};
    world.AddBox({50.0f, 0.5f, 50.0f}, floor);
}

// The corners of a box, plus points inside it that must be ignored.
std::vector<glm::vec3> BoxPoints(const glm::vec3& half) {
    std::vector<glm::vec3> points;
    for (int i = 0; i < 8; ++i) {
        points.push_back({(i & 1) != 0 ? half.x : -half.x, (i & 2) != 0 ? half.y : -half.y, (i & 4) != 0 ? half.z : -half.z});
    }
    points.push_back(half * 0.25f);
    points.push_back(half * -0.5f);
    return points;
}

// `count` points spread evenly over a sphere; each is a corner of the hull around them.
std::vector<glm::vec3> SpherePoints(int count, float radius) {
    std::vector<glm::vec3> points;
    for (int i = 0; i < count; ++i) {
        const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const float around = glm::sqrt(glm::max(0.0f, 1.0f - y * y));
        const float angle = 2.399963f * static_cast<float>(i);
        points.push_back(glm::vec3(around * std::cos(angle), y, around * std::sin(angle)) * radius);
    }
    return points;
}

// Walks a character along -z from z = 6 at 3 m/s for 4 s, past z = 0 if nothing is in the way.
// Returns where it ended.
glm::dvec3 WalkInto(poligon::PhysicsWorld& world, double x) {
    poligon::CharacterSettings settings;
    settings.position = {x, 0.0, 6.0};
    const poligon::CharacterHandle walker = world.AddCharacter(settings);
    for (int tick = 0; tick < 240; ++tick) {
        world.SetCharacterInput(walker, {0.0f, 0.0f, -3.0f}, false);
        world.Step(kTick);
    }
    const glm::dvec3 position = world.GetCharacterPosition(walker);
    world.RemoveCharacter(walker);
    return position;
}

// Every kind of part: a wall of five pieces across z = 0, spaced along x. A little turned, and
// wide enough that a character does not slide around the turned ones in the time of a walk.
constexpr float kPartTurn = 0.1f;

std::vector<poligon::CompoundPart> WallParts(const std::vector<glm::vec3>& hull) {
    std::vector<poligon::CompoundPart> parts;
    poligon::CompoundPart box;
    box.kind = poligon::ShapeKind::Box;
    box.position = {-16.0f, 1.0f, 0.0f};
    box.half_size = {2.5f, 1.0f, 0.5f};
    box.rotation = glm::angleAxis(kPartTurn, glm::vec3(0.0f, 1.0f, 0.0f));
    parts.push_back(box);
    poligon::CompoundPart sphere;
    sphere.kind = poligon::ShapeKind::Sphere;
    sphere.position = {-8.0f, 0.9f, 0.0f};
    sphere.radius = 1.0f;
    parts.push_back(sphere);
    parts.push_back(poligon::MakeCapsulePart({-1.2f, 0.6f, 0.2f}, {1.2f, 1.5f, -0.2f}, 0.5f));
    parts.push_back(poligon::MakeCylinderPart({8.0f, 0.0f, 0.0f}, {8.0f, 2.0f, 0.0f}, 0.8f));
    poligon::CompoundPart hull_part;
    hull_part.kind = poligon::ShapeKind::ConvexHull;
    hull_part.position = {16.0f, 1.0f, 0.0f};
    hull_part.rotation = glm::angleAxis(kPartTurn, glm::vec3(0.0f, 1.0f, 0.0f));
    hull_part.points = hull.data();
    hull_part.point_count = static_cast<int>(hull.size());
    parts.push_back(hull_part);
    return parts;
}

// Builds hulls and a compound, throws crates at them and walks a character; run twice.
std::vector<std::uint64_t> RunScript() {
    poligon::PhysicsWorld world;
    AddFloor(world);
    const std::vector<glm::vec3> hull = SpherePoints(48, 1.0f);
    poligon::BodySettings fixed;
    fixed.position = {0.0, 1.0, 0.0};
    world.AddConvexHull(hull.data(), static_cast<int>(hull.size()), fixed);
    const std::vector<poligon::CompoundPart> parts = WallParts(hull);
    fixed.position = {0.0, 0.0, -8.0};
    world.AddCompound(parts.data(), static_cast<int>(parts.size()), fixed);
    poligon::BodySettings thrown;
    thrown.dynamic = true;
    thrown.position = {0.2, 3.0, 6.0};
    thrown.velocity = {0.0f, 0.0f, -12.0f};
    const std::vector<glm::vec3> small = BoxPoints({0.4f, 0.3f, 0.5f});
    world.AddConvexHull(small.data(), static_cast<int>(small.size()), thrown);
    thrown.position = {0.5, 2.0, -3.0};
    world.AddBox({0.3f, 0.3f, 0.3f}, thrown);

    poligon::CharacterSettings settings;
    settings.position = {3.0, 0.0, 3.0};
    const poligon::CharacterHandle walker = world.AddCharacter(settings);
    std::vector<std::uint64_t> hashes;
    for (int tick = 0; tick < 300; ++tick) {
        world.SetCharacterInput(walker, {-1.0f, 0.0f, -2.5f}, false);
        world.Step(kTick);
        hashes.push_back(world.HashState());
    }
    return hashes;
}

// A patch of hulls, in the manner of a game's collision source: the points are worked out on
// the loading side, and only Attach touches the physics world.
struct HullPatchData : poligon::PatchData {
    std::vector<std::vector<glm::vec3>> hulls;
    std::vector<glm::dvec3> positions;
};

class HullPatchSource : public poligon::PatchSource {
public:
    HullPatchSource(const poligon::StreamingGrid& grid, poligon::PhysicsWorld& physics) : grid_(grid), physics_(physics) {}
    std::unique_ptr<poligon::PatchData> Load(poligon::PatchCoord patch) override {
        auto data = std::make_unique<HullPatchData>();
        const glm::dvec2 corner = grid_.GetCorner(patch);
        for (int i = 0; i < 10; ++i) {
            data->hulls.push_back(SpherePoints(16 + i, 0.7f + 0.05f * static_cast<float>(i)));
            data->positions.push_back({corner.x + 5.0 + 3.0 * i, 1.0, corner.y + 10.0});
        }
        return data;
    }
    void Attach(poligon::PatchCoord patch, std::unique_ptr<poligon::PatchData> data) override {
        const HullPatchData& hulls = static_cast<HullPatchData&>(*data);
        std::vector<poligon::BodyHandle>& bodies = bodies_[patch];
        for (size_t i = 0; i < hulls.hulls.size(); ++i) {
            poligon::BodySettings settings;
            settings.position = hulls.positions[i];
            bodies.push_back(physics_.AddConvexHull(hulls.hulls[i].data(), static_cast<int>(hulls.hulls[i].size()), settings));
        }
    }
    void Detach(poligon::PatchCoord patch) override {
        for (const poligon::BodyHandle body : bodies_.at(patch)) {
            physics_.RemoveBody(body);
        }
        bodies_.erase(patch);
    }

private:
    const poligon::StreamingGrid& grid_;
    poligon::PhysicsWorld& physics_;
    std::map<poligon::PatchCoord, std::vector<poligon::BodyHandle>> bodies_;
};

struct PatchResult {
    std::vector<float> hits;
    double walked_to = 0.0;
    int bodies_held = 0;
    int bodies_after = 0;
};

// One 64 m patch of hulls brought in by a mode, asked with rays and a walk, then let go.
PatchResult RunPatch(poligon::StreamingMode mode) {
    poligon::StreamingGridSettings settings;
    settings.patch_size = 64.0;
    settings.patch_count_x = 4;
    settings.patch_count_z = 4;
    const poligon::StreamingGrid grid(settings);
    poligon::PhysicsWorld physics;
    AddFloor(physics);
    HullPatchSource source(grid, physics);
    poligon::WorldStreamer streamer(grid);
    streamer.AddSource(source, 0, mode);
    const glm::dvec3 place(10.0, 0.0, 10.0);
    if (mode == poligon::StreamingMode::Immediate) {
        streamer.RequirePatches({place});
    } else {
        streamer.Update(place);
        streamer.FinishLoading();
    }
    PatchResult result;
    result.bodies_held = physics.GetBodyCount();
    for (int i = 0; i < 300; ++i) {
        const poligon::RayHit hit = physics.CastRay({0.1 * i, 5.0, 10.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        result.hits.push_back(hit.distance);
    }
    poligon::CharacterSettings walker_settings;
    walker_settings.position = {8.0, 0.0, 4.0};  // straight towards the hull at x = 8
    const poligon::CharacterHandle walker = physics.AddCharacter(walker_settings);
    for (int tick = 0; tick < 200; ++tick) {
        physics.SetCharacterInput(walker, {0.0f, 0.0f, 3.0f}, false);
        physics.Step(kTick);
    }
    result.walked_to = physics.GetCharacterPosition(walker).z;
    physics.RemoveCharacter(walker);
    // Out of the world: no patch is wanted there.
    const glm::dvec3 far_away(10.0, 0.0, -500.0);
    if (mode == poligon::StreamingMode::Immediate) {
        streamer.RequirePatches({far_away});
    } else {
        streamer.Update(far_away);
        streamer.FinishLoading();
    }
    result.bodies_after = physics.GetBodyCount();
    streamer.DetachAll();
    return result;
}

// Time of building hulls and of attaching a patch of shapes, in the build at hand; printed,
// never compared. A patch here: hulls of 24 points, or compounds of 6 parts.
void PrintTimes() {
    using Clock = std::chrono::steady_clock;
    const auto microseconds = [](Clock::time_point from) { return std::chrono::duration<double, std::micro>(Clock::now() - from).count(); };
    poligon::PhysicsConfig config;
    config.max_bodies = 8192;
    poligon::PhysicsWorld world(config);
    for (const int count : {8, 16, 24, 32, 64, 128, 255}) {
        const std::vector<glm::vec3> points = SpherePoints(count, 1.5f);
        const int repeats = 200;
        std::vector<poligon::BodyHandle> bodies;
        const Clock::time_point start = Clock::now();
        for (int i = 0; i < repeats; ++i) {
            poligon::BodySettings settings;
            settings.position = {4.0 * i, 0.0, 0.0};
            bodies.push_back(world.AddConvexHull(points.data(), count, settings));
        }
        std::printf("  hull of %3d points: %8.1f us each, with adding the body\n", count, microseconds(start) / repeats);
        for (const poligon::BodyHandle body : bodies) {
            world.RemoveBody(body);
        }
    }
    {
        // What a body costs with no hull to build: what sharing shapes would leave.
        std::vector<poligon::BodyHandle> bodies;
        const Clock::time_point start = Clock::now();
        for (int i = 0; i < 1000; ++i) {
            poligon::BodySettings settings;
            settings.position = {4.0 * i, 0.0, 0.0};
            bodies.push_back(world.AddSphere(1.0f, settings));
        }
        std::printf("  a sphere: %.2f us each, with adding the body\n", microseconds(start) / 1000.0);
        for (const poligon::BodyHandle body : bodies) {
            world.RemoveBody(body);
        }
    }
    const std::vector<glm::vec3> hull = SpherePoints(24, 1.0f);
    const std::vector<poligon::CompoundPart> parts = WallParts(hull);
    for (const int count : {100, 300, 1125}) {
        std::vector<poligon::BodyHandle> bodies;
        Clock::time_point start = Clock::now();
        for (int i = 0; i < count; ++i) {
            poligon::BodySettings settings;
            settings.position = {4.0 * (i % 100), 0.0, 4.0 * (i / 100)};
            bodies.push_back(world.AddConvexHull(hull.data(), 24, settings));
        }
        const double hulls = microseconds(start);
        start = Clock::now();
        for (const poligon::BodyHandle body : bodies) {
            world.RemoveBody(body);
        }
        const double removed = microseconds(start);
        bodies.clear();
        start = Clock::now();
        for (int i = 0; i < count; ++i) {
            poligon::BodySettings settings;
            settings.position = {4.0 * (i % 100), 0.0, 4.0 * (i / 100)};
            bodies.push_back(world.AddCompound(parts.data(), static_cast<int>(parts.size()), settings));
        }
        const double compounds = microseconds(start);
        for (const poligon::BodyHandle body : bodies) {
            world.RemoveBody(body);
        }
        std::printf("  a patch of %4d: hulls %.2f ms, compounds of 5 parts %.2f ms, removing the hulls %.2f ms\n", count, hulls / 1000.0,
                    compounds / 1000.0, removed / 1000.0);
    }
}

} // namespace

int main() {
    using test::Expect;

    // --- A hull: solid, with the points relative to the body's position ---
    {
        poligon::PhysicsWorld world;
        AddFloor(world);
        // Not around its own center: the points are offset from the body's position, and
        // GetPosition must stay the position given, not the hull's center of mass.
        std::vector<glm::vec3> points = BoxPoints({2.0f, 1.0f, 0.5f});
        for (glm::vec3& point : points) {
            point += glm::vec3(0.5f, 1.0f, 0.0f);
        }
        poligon::BodySettings settings;
        settings.position = {-0.5, 0.0, 0.0};
        const poligon::BodyHandle hull = world.AddConvexHull(points.data(), static_cast<int>(points.size()), settings);
        Expect(hull.id != 0 && world.GetLastShapeError().problem == poligon::ShapeProblem::None, "a good hull gives a body and no error");
        Expect(world.GetPosition(hull) == settings.position, "the body stays at the position given, whatever the points' center");
        glm::dvec3 low;
        glm::dvec3 high;
        world.GetBounds(hull, low, high);
        Expect(Near(low.x, -2.0, 0.01) && Near(high.x, 2.0, 0.01) && Near(low.y, 0.0, 0.01) && Near(high.y, 2.0, 0.01),
               "the points are relative to the body's position");
        const poligon::RayHit down = world.CastRay({0.3, 5.0, 0.2}, {0.0f, -1.0f, 0.0f}, 10.0f);
        Expect(down.hit && down.body.id == hull.id && Near(down.position.y, 2.0, 0.001), "a ray down hits the top of the hull");
        Expect(Near(down.normal.y, 1.0, 0.001), "and gets its normal");
        const glm::dvec3 ended = WalkInto(world, 0.0);
        Expect(ended.z > 0.5, "a character does not walk through a hull");

        const poligon::RayHit gone = world.CastRay({3.0, 5.0, 0.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        Expect(gone.hit && gone.body.id != hull.id, "next to the hull a ray goes by");
    }

    // --- The convex radius does not grow a hull; 0 is allowed ---
    {
        poligon::PhysicsWorld world;
        const std::vector<glm::vec3> points = BoxPoints({1.0f, 1.0f, 1.0f});
        poligon::BodySettings settings;
        settings.position = {0.0, 0.0, 0.0};
        const poligon::BodyHandle rounded = world.AddConvexHull(points.data(), static_cast<int>(points.size()), 0.2f, settings);
        settings.position = {10.0, 0.0, 0.0};
        const poligon::BodyHandle sharp = world.AddConvexHull(points.data(), static_cast<int>(points.size()), 0.0f, settings);
        Expect(rounded.id != 0 && sharp.id != 0, "any convex radius from 0 is taken");
        const poligon::RayHit round_hit = world.CastRay({0.0, 5.0, 0.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        const poligon::RayHit sharp_hit = world.CastRay({10.0, 5.0, 0.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        Expect(Near(round_hit.position.y, 1.0, 0.001) && Near(sharp_hit.position.y, 1.0, 0.001), "the surface is where the points say, with either");
    }

    // --- A dynamic hull falls and rests, on its flat side ---
    {
        poligon::PhysicsWorld world;
        AddFloor(world);
        const std::vector<glm::vec3> points = BoxPoints({0.5f, 0.25f, 0.5f});
        poligon::BodySettings settings;
        settings.dynamic = true;
        settings.position = {0.0, 2.0, 0.0};
        const poligon::BodyHandle crate = world.AddConvexHull(points.data(), static_cast<int>(points.size()), settings);
        Expect(crate.id != 0 && world.IsDynamic(crate), "a hull may be dynamic");
        for (int tick = 0; tick < 240; ++tick) {
            world.Step(kTick);
        }
        // Jolt lets resting bodies sink up to 2 cm into each other (the penetration slop).
        Expect(Near(world.GetPosition(crate).y, 0.24, 0.015), "and comes to rest on the floor");
    }

    // --- A compound: every kind of part is solid and hit by rays ---
    {
        poligon::PhysicsWorld world;
        AddFloor(world);
        const std::vector<glm::vec3> hull = BoxPoints({2.5f, 1.0f, 0.6f});
        std::vector<poligon::CompoundPart> parts = WallParts(hull);
        poligon::BodySettings settings;
        settings.position = {0.0, 0.0, 0.0};
        const poligon::BodyHandle wall = world.AddCompound(parts.data(), static_cast<int>(parts.size()), settings);
        Expect(wall.id != 0 && !world.IsDynamic(wall), "a compound of a box, sphere, capsule, cylinder and hull gives one static body");
        Expect(world.GetBodyCount() == 2, "and it is one body");
        Expect(world.GetPosition(wall) == settings.position, "at the position given");

        const double places[] = {-16.0, -8.0, 0.0, 8.0, 16.0};
        const char* const names[] = {"the box", "the sphere", "the capsule", "the cylinder", "the hull"};
        for (int i = 0; i < 5; ++i) {
            const glm::dvec3 ended = WalkInto(world, places[i]);
            Expect(ended.z > 0.3, (std::string("a character does not walk through ") + names[i]).c_str());
        }
        const glm::dvec3 passed = WalkInto(world, -4.0);
        Expect(passed.z < -3.0, "between two parts it walks on");

        // Rays against the rotated parts. The box turned around Y: straight along -z
        // through its middle the near face is at 0.5 / cos(0.3), and the normal is turned too.
        const poligon::RayHit box_hit = world.CastRay({-16.0, 1.0, 5.0}, {0.0f, 0.0f, -1.0f}, 10.0f);
        Expect(box_hit.hit && box_hit.body.id == wall.id, "a ray hits the rotated box");
        Expect(Near(box_hit.position.z, 0.5 / std::cos(kPartTurn), 0.001), "where the turn puts its face");
        Expect(Near(box_hit.normal.x, std::sin(kPartTurn), 0.001) && Near(box_hit.normal.z, std::cos(kPartTurn), 0.001), "with the turned normal");
        // The capsule from (-1.2, 0.6, 0.2) to (1.2, 1.5, -0.2): over its middle, straight down.
        const poligon::RayHit capsule_hit = world.CastRay({0.0, 5.0, 0.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        const float slope = glm::length(glm::vec2(2.4f, 0.4f)) / 0.9f;
        const double expected = 1.05 + 0.5 * glm::length(glm::vec2(1.0f, 1.0f / slope));
        Expect(capsule_hit.body.id == wall.id && Near(capsule_hit.position.y, expected, 0.02), "a ray hits the capsule between two points, tilted");
        const poligon::RayHit cylinder_hit = world.CastRay({8.5, 5.0, 0.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        Expect(cylinder_hit.body.id == wall.id && Near(cylinder_hit.position.y, 2.0, 0.001), "the cylinder between two points ends at the top point");
        const poligon::RayHit hull_hit = world.CastRay({16.0, 5.0, 0.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        Expect(hull_hit.body.id == wall.id && Near(hull_hit.position.y, 2.0, 0.001), "a ray hits the rotated hull");
        // A body turned as a whole carries its parts along.
        settings.position = {0.0, 20.0, 0.0};
        settings.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        const poligon::BodyHandle turned = world.AddCompound(parts.data(), static_cast<int>(parts.size()), settings);
        const poligon::RayHit turned_hit = world.CastRay({0.0, 25.0, 8.5}, {0.0f, -1.0f, 0.0f}, 10.0f);
        Expect(turned_hit.body.id == turned.id, "parts follow the body's rotation");

        // Ends of a capsule or cylinder straight down, or nearly: the rotation must still work.
        const poligon::CompoundPart upside_down = poligon::MakeCylinderPart({0.0f, 3.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.5f);
        settings.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        settings.position = {30.0, 0.0, 0.0};
        const poligon::BodyHandle single = world.AddCompound(&upside_down, 1, settings);
        const poligon::RayHit single_hit = world.CastRay({30.0, 5.0, 0.0}, {0.0f, -1.0f, 0.0f}, 10.0f);
        Expect(single.id != 0 && single_hit.body.id == single.id && Near(single_hit.position.y, 3.0, 0.001), "one part is enough, and ends may point down");
    }

    // --- Bad data: an invalid handle and a reason, never the end of the program ---
    {
        poligon::PhysicsWorld world;
        const int bodies_before = world.GetBodyCount();
        poligon::BodySettings settings;
        const auto refused = [&world](poligon::BodyHandle body, poligon::ShapeProblem problem, const char* what) {
            const poligon::ShapeError& error = world.GetLastShapeError();
            std::printf("  %s: %s\n", what, error.message.c_str());
            Expect(body.id == 0 && error.problem == problem && !error.message.empty(), what);
        };

        refused(world.AddConvexHull(nullptr, 8, settings), poligon::ShapeProblem::NoPoints, "no points");
        const std::vector<glm::vec3> two = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}};
        refused(world.AddConvexHull(two.data(), 2, settings), poligon::ShapeProblem::NoPoints, "two points");
        const std::vector<glm::vec3> same(8, glm::vec3(1.0f, 2.0f, 3.0f));
        refused(world.AddConvexHull(same.data(), 8, settings), poligon::ShapeProblem::Flat, "all points on one spot");
        std::vector<glm::vec3> line;
        for (int i = 0; i < 8; ++i) {
            line.push_back(glm::vec3(1.0f, 2.0f, 0.5f) * static_cast<float>(i));
        }
        refused(world.AddConvexHull(line.data(), 8, settings), poligon::ShapeProblem::Flat, "all points on one line");
        const std::vector<glm::vec3> sheet = {{-1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 1.0f}, {0.2f, 0.0f, 0.1f}};
        refused(world.AddConvexHull(sheet.data(), 5, settings), poligon::ShapeProblem::Flat, "all points on one plane");
        const std::vector<glm::vec3> triangle = {{-1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 1.0f}};
        refused(world.AddConvexHull(triangle.data(), 3, settings), poligon::ShapeProblem::Flat, "three points");
        const std::vector<glm::vec3> thin = BoxPoints({1.0f, 0.0004f, 1.0f});
        refused(world.AddConvexHull(thin.data(), 8, settings), poligon::ShapeProblem::Flat, "a sheet under 2 mm thick");
        const std::vector<glm::vec3> tiny = BoxPoints(glm::vec3(0.0003f));
        refused(world.AddConvexHull(tiny.data(), 8, settings), poligon::ShapeProblem::Flat, "a hull under 2 mm across");
        const std::vector<glm::vec3> speck = BoxPoints(glm::vec3(0.00001f));
        refused(world.AddConvexHull(speck.data(), 8, settings), poligon::ShapeProblem::Flat, "a hull of 20 microns");
        std::vector<glm::vec3> nan_point = BoxPoints(glm::vec3(1.0f));
        nan_point[3].y = std::numeric_limits<float>::quiet_NaN();
        refused(world.AddConvexHull(nan_point.data(), 8, settings), poligon::ShapeProblem::NotFinite, "a NaN in the points");
        std::vector<glm::vec3> infinite = BoxPoints(glm::vec3(1.0f));
        infinite[0].x = std::numeric_limits<float>::infinity();
        refused(world.AddConvexHull(infinite.data(), 8, settings), poligon::ShapeProblem::NotFinite, "an infinity in the points");
        const std::vector<glm::vec3> box = BoxPoints(glm::vec3(1.0f));
        refused(world.AddConvexHull(box.data(), 8, -0.1f, settings), poligon::ShapeProblem::BadSize, "a negative convex radius");
        poligon::BodySettings nowhere;
        nowhere.position.x = std::numeric_limits<double>::quiet_NaN();
        refused(world.AddConvexHull(box.data(), 8, nowhere), poligon::ShapeProblem::NotFinite, "a NaN in the position");
        poligon::BodySettings flat_dynamic;
        flat_dynamic.dynamic = true;
        refused(world.AddConvexHull(sheet.data(), 5, flat_dynamic), poligon::ShapeProblem::Flat, "a flat dynamic hull has no mass");

        // Too many corners: Jolt alone would keep 256 and drop the rest with no word.
        const std::vector<glm::vec3> many = SpherePoints(2000, 2.0f);
        refused(world.AddConvexHull(many.data(), 2000, settings), poligon::ShapeProblem::TooManyCorners, "2000 points on a sphere");
        // Exactly at the limit is fine, and so are many points that are not corners.
        const std::vector<glm::vec3> full = SpherePoints(poligon::kMaxConvexHullCorners, 2.0f);
        Expect(world.AddConvexHull(full.data(), poligon::kMaxConvexHullCorners, settings).id != 0, "a hull of exactly 256 corners is taken");
        std::vector<glm::vec3> crowded = BoxPoints(glm::vec3(1.0f));
        for (int i = 0; i < 5000; ++i) {
            crowded.push_back(glm::vec3(0.9f) * glm::vec3(std::sin(1.0f * static_cast<float>(i)), std::sin(1.7f * static_cast<float>(i)), std::sin(2.3f * static_cast<float>(i))));
        }
        const poligon::BodyHandle crowded_body = world.AddConvexHull(crowded.data(), static_cast<int>(crowded.size()), settings);
        Expect(crowded_body.id != 0 && world.GetLastShapeError().problem == poligon::ShapeProblem::None,
               "5008 points of which 8 are corners are taken, and a success clears the last error");

        // A compound: the whole body is refused and the part is named.
        const std::vector<glm::vec3> hull_points = BoxPoints(glm::vec3(1.0f));
        std::vector<poligon::CompoundPart> parts = WallParts(hull_points);
        refused(world.AddCompound(nullptr, 3, settings), poligon::ShapeProblem::NoPoints, "a compound with no parts");
        const int good_count = world.GetBodyCount();
        parts[4].points = sheet.data();
        parts[4].point_count = 5;
        refused(world.AddCompound(parts.data(), 5, settings), poligon::ShapeProblem::Flat, "a compound with a flat hull");
        Expect(world.GetLastShapeError().part == 4 && world.GetLastShapeError().message.find("part 4") != std::string::npos, "the error names the part");
        parts = WallParts(hull_points);
        parts[1].radius = 0.0f;
        refused(world.AddCompound(parts.data(), 5, settings), poligon::ShapeProblem::BadSize, "a sphere of no radius");
        parts = WallParts(hull_points);
        parts[2] = poligon::MakeCapsulePart({1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, 0.5f);
        refused(world.AddCompound(parts.data(), 5, settings), poligon::ShapeProblem::BadSize, "a capsule whose ends coincide");
        parts = WallParts(hull_points);
        parts[0].half_size.y = -1.0f;
        refused(world.AddCompound(parts.data(), 5, settings), poligon::ShapeProblem::BadSize, "a box with a negative size");
        parts = WallParts(hull_points);
        parts[3].position.x = std::numeric_limits<float>::quiet_NaN();
        refused(world.AddCompound(parts.data(), 5, settings), poligon::ShapeProblem::NotFinite, "a NaN in a part's position");
        parts = WallParts(hull_points);
        parts[0].rotation = glm::quat(0.0f, 0.0f, 0.0f, 0.0f);
        refused(world.AddCompound(parts.data(), 5, settings), poligon::ShapeProblem::BadSize, "a rotation of zeros");
        Expect(world.GetBodyCount() == good_count, "a refused compound adds nothing");
        Expect(good_count == bodies_before + 2, "only the two good hulls were added");
        parts = WallParts(hull_points);
        Expect(world.AddCompound(parts.data(), 5, settings).id != 0, "the world goes on working after refusals");
        world.Step(kTick);
    }

    // --- 1125 shapes, the bad ones among them: all refused or added, and the world steps ---
    {
        poligon::PhysicsWorld world;
        AddFloor(world);
        const std::vector<glm::vec3> good = SpherePoints(24, 1.0f);
        const std::vector<glm::vec3> flat = {{-1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 1.0f}};
        int added = 0;
        int refused = 0;
        for (int i = 0; i < 1125; ++i) {
            poligon::BodySettings settings;
            settings.position = {static_cast<double>(i % 50) * 2.5, 1.0, static_cast<double>(i / 50) * 2.5};
            const bool bad = i % 7 == 3;
            const poligon::BodyHandle body = bad ? world.AddConvexHull(flat.data(), 4, settings) : world.AddConvexHull(good.data(), 24, settings);
            added += body.id != 0 ? 1 : 0;
            refused += body.id == 0 ? 1 : 0;
        }
        world.Step(kTick);
        std::printf("  1125 hulls: %d added, %d refused\n", added, refused);
        Expect(added == 964 && refused == 161 && world.GetBodyCount() == 965, "1125 shapes with bad ones among them load and step");
    }

    // --- Bit for bit ---
    {
        const std::vector<std::uint64_t> first = RunScript();
        const std::vector<std::uint64_t> second = RunScript();
        Expect(first == second, "two runs with hulls and compounds give the same state on every tick");
        Expect(first.size() == 300 && first.front() != first.back(), "and the state does change");
    }

    // --- A patch of hulls from a PatchSource ---
    {
        const PatchResult immediate = RunPatch(poligon::StreamingMode::Immediate);
        const PatchResult background = RunPatch(poligon::StreamingMode::Background);
        Expect(immediate.bodies_held == 11 && background.bodies_held == 11, "both modes attach the patch's ten hulls");
        Expect(immediate.hits == background.hits, "rays give the same distances to the bit in both modes");
        Expect(immediate.walked_to == background.walked_to, "the same walk ends in the same place to the bit");
        Expect(immediate.walked_to < 9.5, "a character stops at a hull from a patch");
        Expect(immediate.bodies_after == 1 && background.bodies_after == 1, "after the patch is let go its hulls are gone");
    }

    PrintTimes();
    return test::ExitCode();
}
