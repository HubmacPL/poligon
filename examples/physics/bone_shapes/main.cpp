// Example: a shot that knows which part of an animal it hit. A four-legged "animal" (a body and
// two legs, each a joint of a skeleton) walks its legs back and forth; capsules on its joints
// (PhysicsWorld::AddBoneShapes) follow the pose every tick (SetBoneShapesPose), and a ray from
// the hunter (CastRay with a RayFilter) says which joint it struck, or that it missed.
// Usage: example_bone_shapes
#include <cstdio>
#include <string>
#include <memory>
#include <vector>

#include "poligon/animation/animation.h"
#include "poligon/animation/animation_build.h"
#include "poligon/physics/physics.h"

int main() {
    // body (its middle 0.8 m up) -> front leg, back leg (their tops at the body's ends).
    poligon::Skeleton skeleton;
    skeleton.joints.resize(3);
    skeleton.joints[0].name = "body";
    skeleton.joints[0].rest.translation = {0.0f, 0.8f, 0.0f};
    skeleton.joints[1].name = "front_leg";
    skeleton.joints[1].parent = 0;
    skeleton.joints[1].rest.translation = {0.0f, 0.0f, 0.5f};
    skeleton.joints[2].name = "back_leg";
    skeleton.joints[2].parent = 0;
    skeleton.joints[2].rest.translation = {0.0f, 0.0f, -0.5f};
    // Bind matrices: where each joint is in the rest pose, inverted.
    const std::vector<glm::mat4> rest = poligon::ComputeJointMatrices(skeleton, poligon::GetRestPose(skeleton));
    for (size_t i = 0; i < skeleton.joints.size(); ++i) {
        skeleton.joints[i].inverse_bind = glm::inverse(rest[i]);
    }
    poligon::AnimationClip walk;
    walk.name = "walk";
    walk.duration_seconds = 1.0f;
    for (int leg = 1; leg <= 2; ++leg) {
        poligon::AnimationChannel swing;
        swing.joint = leg;
        swing.rotation_times = {0.0f, 0.5f, 1.0f};
        const float sign = leg == 1 ? 1.0f : -1.0f;
        swing.rotations = {glm::angleAxis(glm::radians(30.0f * sign), glm::vec3(1, 0, 0)),
                           glm::angleAxis(glm::radians(-30.0f * sign), glm::vec3(1, 0, 0)),
                           glm::angleAxis(glm::radians(30.0f * sign), glm::vec3(1, 0, 0))};
        walk.channels.push_back(swing);
    }
    const std::unique_ptr<poligon::AnimationSet> set = poligon::BuildAnimationSet(skeleton, {walk});
    poligon::AnimationPlayer player(*set);
    player.Play(0, 0.0f);

    // The shapes where they lie on the model in its rest pose.
    const std::vector<poligon::BoneShape> shapes = {
        poligon::MakeBoneCapsule(0, {0.0f, 0.8f, -0.5f}, {0.0f, 0.8f, 0.5f}, 0.25f),   // body
        poligon::MakeBoneCapsule(1, {0.0f, 0.8f, 0.5f}, {0.0f, 0.1f, 0.5f}, 0.07f),    // front leg
        poligon::MakeBoneCapsule(2, {0.0f, 0.8f, -0.5f}, {0.0f, 0.1f, -0.5f}, 0.07f),  // back leg
    };
    poligon::PhysicsWorld world;
    const poligon::BoneShapesHandle animal = world.AddBoneShapes(shapes.data(), static_cast<int>(shapes.size()),
                                                                 static_cast<int>(skeleton.joints.size()));
    const glm::dvec3 place(20.0, 0.0, 0.0);  // 20 m east of the hunter

    // The hunter, at the origin, shoots east low at the front leg every 5 ticks (the leg swings
    // through the line of fire twice a second), and at the end once at the body.
    for (int tick = 1; tick <= 60; ++tick) {
        player.Update(1.0f / 60.0f);
        world.SetBoneShapesPose(animal, place, glm::mat4(1.0f), player.GetJointMatrices().data(),
                                static_cast<int>(skeleton.joints.size()));
        world.Step(1.0f / 60.0f);
        if (tick % 5 == 0) {
            const double height = tick == 60 ? 0.8 : 0.3;
            const poligon::RayHit hit = world.CastRay(glm::dvec3(0.0, height, 0.5), glm::vec3(1.0f, 0.0f, 0.0f), 100.0f, poligon::RayFilter{});
            std::printf("tick %2d: %s\n", tick,
                        hit.hit ? (std::string("hit ") + skeleton.joints[static_cast<size_t>(hit.joint)].name + " at " +
                                   std::to_string(hit.distance) + " m").c_str()
                                : "missed");
        }
    }
    return 0;
}
