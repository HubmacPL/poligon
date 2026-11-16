// Checks layers of AnimationPlayer (AddLayer, PlayOnLayer, joint weights, additive layers) on a
// skeleton with two branches under the pelvis: a leg below, a spine with an arm above.
// - legs walk on layer 0 while the upper body waves on layer 1 masked from the spine up: the
//   leg's joints are posed as in the walk, the spine's and arm's as in the wave;
// - a fade on layer 1 leaves the leg exactly as it was;
// - an additive layer at weight 0.5 adds half the clip's movement;
// - a layer fading in from nothing is halfway at half its fade, and a stopped layer leaves layer
//   0's pose;
// - two players fed the same calls give the same matrices to the bit, and a fresh player given
//   the states (GetState, GetLayersState) gives the same matrices too; the layers' state as an
//   ECS component reaches the state hash.
// Usage: animation_layers_test
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include <flecs.h>

#include "poligon/animation/animation.h"
#include "poligon/animation/animation_build.h"
#include "poligon/ecs/ecs.h"
#include "poligon/ecs/state_dump.h"
#include "test_support.h"

namespace {

const glm::vec3 kX{1.0f, 0.0f, 0.0f};
const glm::vec3 kZ{0.0f, 0.0f, 1.0f};

enum Joints { kRoot, kPelvis, kLeg, kSpine, kArm };

poligon::Skeleton MakeSkeleton() {
    poligon::Skeleton skeleton;
    skeleton.joints.resize(5);
    const char* names[5] = {"root", "pelvis", "leg", "spine", "arm"};
    const int parents[5] = {-1, 0, 1, 1, 3};
    const glm::vec3 offsets[5] = {{0, 0, 0}, {0, 1, 0}, {0, -0.5f, 0}, {0, 0.5f, 0}, {0.3f, 0.3f, 0}};
    for (int i = 0; i < 5; ++i) {
        skeleton.joints[static_cast<size_t>(i)].name = names[i];
        skeleton.joints[static_cast<size_t>(i)].parent = parents[i];
        skeleton.joints[static_cast<size_t>(i)].rest.translation = offsets[i];
    }
    return skeleton;
}

poligon::AnimationChannel Turning(int joint, glm::vec3 axis, float degrees_at_half) {
    poligon::AnimationChannel channel;
    channel.joint = joint;
    channel.rotation_times = {0.0f, 0.5f, 1.0f};
    channel.rotations = {glm::quat(1, 0, 0, 0), glm::angleAxis(glm::radians(degrees_at_half), axis), glm::quat(1, 0, 0, 0)};
    return channel;
}

// "walk": pelvis, leg and arm swing; "wave": spine leans and the arm waves; "wave2": the arm
// waves the other way; "recoil": the spine is pushed back 0.2 and turned 20 degrees by its end;
// "idle": nothing moves.
std::vector<poligon::AnimationClip> MakeClips() {
    poligon::AnimationClip walk{"walk", 1.0f, {Turning(kPelvis, kZ, 10.0f), Turning(kLeg, kX, 30.0f), Turning(kArm, kX, -25.0f)}, {}};
    poligon::AnimationClip wave{"wave", 1.0f, {Turning(kSpine, kZ, 15.0f), Turning(kArm, kZ, 60.0f)}, {}};
    poligon::AnimationClip wave2{"wave2", 1.0f, {Turning(kArm, kZ, -60.0f)}, {}};
    poligon::AnimationClip recoil{"recoil", 1.0f, {}, {}};
    poligon::AnimationChannel push;
    push.joint = kSpine;
    push.translation_times = {0.0f, 1.0f};
    push.translations = {{0.0f, 0.5f, 0.0f}, {0.0f, 0.5f, -0.2f}};
    push.rotation_times = {0.0f, 1.0f};
    push.rotations = {glm::quat(1, 0, 0, 0), glm::angleAxis(glm::radians(20.0f), kX)};
    recoil.channels.push_back(push);
    poligon::AnimationClip idle{"idle", 1.0f, {Turning(kRoot, kX, 0.0f)}, {}};
    return {walk, wave, wave2, recoil, idle};
}

// The pose a clip of MakeClips gives at time 0.5 (where every key is exact), joint by joint.
glm::quat HalfwayTurn(const poligon::AnimationClip& clip, int joint) {
    for (const poligon::AnimationChannel& channel : clip.channels) {
        if (channel.joint == joint && !channel.rotations.empty()) {
            return channel.rotations[1];
        }
    }
    return glm::quat(1, 0, 0, 0);
}

bool NearMatrix(const glm::mat4& a, const glm::mat4& b, float tolerance) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::fabs(a[c][r] - b[c][r]) > tolerance) {
                return false;
            }
        }
    }
    return true;
}

bool SameBits(const std::vector<glm::mat4>& a, const std::vector<glm::mat4>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(glm::mat4)) == 0;
}

} // namespace

int main() {
    using test::Expect;
    const poligon::Skeleton skeleton = MakeSkeleton();
    const std::vector<poligon::AnimationClip> clips = MakeClips();
    const std::unique_ptr<poligon::AnimationSet> set = poligon::BuildAnimationSet(skeleton, clips);
    const int walk = set->FindClip("walk");
    const int wave = set->FindClip("wave");
    const int wave2 = set->FindClip("wave2");
    const int recoil = set->FindClip("recoil");
    const int idle = set->FindClip("idle");
    const std::vector<float> upper_mask = poligon::MakeJointMask(skeleton, kSpine);
    Expect(upper_mask == std::vector<float>({0, 0, 0, 1, 1}), "MakeJointMask takes the joint and everything under it");

    // Walk below, wave above, at 0.5 s.
    {
        poligon::AnimationPlayer player(*set);
        const int upper = player.AddLayer(poligon::AnimationLayerBlend::Override, upper_mask);
        Expect(upper == 1 && player.GetLayerCount() == 2, "the first layer added is layer 1");
        player.Play(walk, 0.0f);
        player.PlayOnLayer(upper, wave, 0.0f);
        player.Update(0.5f);
        std::vector<poligon::JointTransform> expected = poligon::GetRestPose(skeleton);
        expected[kPelvis].rotation = HalfwayTurn(clips[0], kPelvis);
        expected[kLeg].rotation = HalfwayTurn(clips[0], kLeg);
        expected[kSpine].rotation = HalfwayTurn(clips[1], kSpine);
        expected[kArm].rotation = HalfwayTurn(clips[1], kArm);
        const std::vector<glm::mat4> want = poligon::ComputeJointMatrices(skeleton, expected);
        const std::vector<glm::mat4>& got = player.GetJointMatrices();
        Expect(NearMatrix(got[kLeg], want[kLeg], 2e-3f), "the leg is posed as in the walk");
        Expect(NearMatrix(got[kArm], want[kArm], 2e-3f), "the arm is posed as in the wave, on the walking pelvis");
        Expect(NearMatrix(got[kSpine], want[kSpine], 2e-3f), "the spine is posed as in the wave");
    }

    // A fade on the upper layer does not touch the leg.
    {
        poligon::AnimationPlayer steady(*set);
        poligon::AnimationPlayer changing(*set);
        for (poligon::AnimationPlayer* player : {&steady, &changing}) {
            const int upper = player->AddLayer(poligon::AnimationLayerBlend::Override, upper_mask);
            player->Play(walk, 0.0f);
            player->PlayOnLayer(upper, wave, 0.0f);
            player->Update(0.3f);
        }
        changing.PlayOnLayer(1, wave2, 0.4f);
        steady.Update(0.2f);
        changing.Update(0.2f);
        const std::vector<glm::mat4> a = steady.GetJointMatrices();
        const std::vector<glm::mat4> b = changing.GetJointMatrices();
        Expect(std::memcmp(&a[kLeg], &b[kLeg], sizeof(glm::mat4)) == 0 && std::memcmp(&a[kPelvis], &b[kPelvis], sizeof(glm::mat4)) == 0,
               "a fade on layer 1 leaves the leg and pelvis to the bit");
        Expect(!NearMatrix(a[kArm], b[kArm], 1e-3f), "...while the arm changes");
    }

    // An additive recoil at weight 0.5 over standing still: half the push and half the turn.
    {
        poligon::AnimationPlayer player(*set);
        const int add = player.AddLayer(poligon::AnimationLayerBlend::Additive);
        player.SetLayerWeight(add, 0.5f);
        player.Play(idle, 0.0f);
        player.PlayOnLayer(add, recoil, 0.0f, false);
        player.Update(1.0f);
        const std::vector<glm::mat4>& got = player.GetJointMatrices();
        const glm::vec3 spine(got[kSpine][3]);
        const glm::vec3 spine_up(got[kSpine][1]);
        const float angle = glm::degrees(std::atan2(spine_up.z, spine_up.y));
        std::printf("  additive at 0.5: spine at (%.4f %.4f %.4f), leaning %.2f degrees\n", spine.x, spine.y, spine.z, angle);
        Expect(std::fabs(spine.z + 0.1f) < 1e-3f && std::fabs(spine.y - 1.5f) < 1e-3f, "half the push");
        Expect(std::fabs(angle - 10.0f) < 0.2f, "half the turn");
        Expect(player.IsLayerFinished(add), "a layer's clip that does not loop finishes");
    }

    // Fading in from nothing, and stopping.
    {
        poligon::AnimationPlayer player(*set);
        poligon::AnimationPlayer walking(*set);
        walking.Play(walk, 0.0f);
        const int upper = player.AddLayer(poligon::AnimationLayerBlend::Override, upper_mask);
        player.Play(walk, 0.0f);
        player.PlayOnLayer(upper, wave, 0.5f);
        player.Update(0.25f);
        walking.Update(0.25f);
        poligon::AnimationPlayer waving(*set);
        waving.Play(wave, 0.0f);
        waving.Update(0.25f);
        // The arm halfway between the walk's and the wave's turn (in the parent's frame, on the
        // shared spine path the comparison holds only for the arm's own turn).
        const std::vector<glm::mat4> mixed = player.GetJointMatrices();
        const std::vector<glm::mat4> walk_pose = walking.GetJointMatrices();
        const std::vector<glm::mat4> wave_pose = waving.GetJointMatrices();
        const glm::quat arm_mixed = glm::quat_cast(glm::mat3(glm::inverse(mixed[kSpine]) * mixed[kArm]));
        const glm::quat arm_walk = glm::quat_cast(glm::mat3(glm::inverse(walk_pose[kSpine]) * walk_pose[kArm]));
        const glm::quat arm_wave = glm::quat_cast(glm::mat3(glm::inverse(wave_pose[kSpine]) * wave_pose[kArm]));
        const glm::quat halfway = glm::slerp(arm_walk, arm_wave, 0.5f);
        Expect(std::fabs(std::fabs(glm::dot(arm_mixed, halfway)) - 1.0f) < 1e-4f, "half way through its fade a layer is half in");
        player.StopLayer(upper, 0.2f);
        player.Update(0.3f);
        walking.Update(0.3f);
        Expect(player.GetLayerClip(upper) == -1, "a stopped layer plays nothing");
        const std::vector<glm::mat4> after = player.GetJointMatrices();
        const std::vector<glm::mat4> only_walk = walking.GetJointMatrices();
        bool same = true;
        for (size_t j = 0; j < after.size(); ++j) {
            same = same && NearMatrix(after[j], only_walk[j], 1e-5f);
        }
        Expect(same, "after the stop's fade, layer 0's pose");
    }

    // Repeatable, and the state carries it.
    {
        poligon::AnimationPlayer a(*set);
        poligon::AnimationPlayer b(*set);
        poligon::AnimationPlayer fresh(*set);
        for (poligon::AnimationPlayer* player : {&a, &b, &fresh}) {
            player->AddLayer(poligon::AnimationLayerBlend::Override, upper_mask);
            player->AddLayer(poligon::AnimationLayerBlend::Additive, upper_mask);
        }
        for (poligon::AnimationPlayer* player : {&a, &b}) {
            player->Play(walk, 0.0f);
            player->PlayOnLayer(1, wave, 0.2f);
            player->PlayOnLayer(2, recoil, 0.1f, false);
            player->SetLayerWeight(2, 0.7f);
            for (int tick = 0; tick < 17; ++tick) {
                player->Update(1.0f / 60.0f);
                if (tick == 9) {
                    player->PlayOnLayer(1, wave2, 0.3f);
                }
            }
        }
        Expect(SameBits(a.GetJointMatrices(), b.GetJointMatrices()), "two players fed the same calls agree to the bit");
        fresh.SetState(a.GetState());
        fresh.SetLayersState(a.GetLayersState());
        Expect(SameBits(a.GetJointMatrices(), fresh.GetJointMatrices()), "a fresh player given both states agrees to the bit");
        a.Update(1.0f / 60.0f);
        fresh.Update(1.0f / 60.0f);
        Expect(SameBits(a.GetJointMatrices(), fresh.GetJointMatrices()), "...and plays on alike");

        flecs::world world;
        poligon::RegisterEngineTypes(world);
        world.component<poligon::AnimationLayerState>()
            .member<int>("clip")
            .member<float>("time")
            .member<float>("speed")
            .member<bool>("loop")
            .member<int>("fading_clip")
            .member<float>("fading_time")
            .member<float>("fading_speed")
            .member<bool>("fading_loop")
            .member<float>("fade_seconds")
            .member<float>("fade_elapsed")
            .member<float>("weight");
        world.component<poligon::AnimationLayersState>()
            .member<int>("count")
            .member<poligon::AnimationLayerState>("layers", poligon::kMaxAnimationLayers - 1);
        const flecs::entity hunter = world.entity("hunter").set<poligon::AnimationLayersState>(a.GetLayersState());
        const std::uint64_t before = poligon::HashWorldState(world);
        a.Update(1.0f / 60.0f);
        hunter.set<poligon::AnimationLayersState>(a.GetLayersState());
        Expect(poligon::HashWorldState(world) != before, "the state hash sees a layer's time move on");
    }
    return test::ExitCode();
}
