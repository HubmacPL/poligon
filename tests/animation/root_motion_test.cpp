// Checks root motion (the character's movement over the ground that clips carry) and the
// player's state: root motion taken out of a joint's movement leaves the clip in place and
// comes back from AnimationPlayer::Update step by step, across the end of a looping clip,
// turned with the character, mixed during a fade and in the model's space when the joint's
// parent is turned and scaled; keys given in code are kept; the archive keeps all of it; a
// player given another's state (AnimationPlayer::SetState) plays on exactly as that one, and the
// state as an ECS component reaches the state hash; the asset list reads root_motion.
// Usage: root_motion_test
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <flecs.h>

#include "poligon/animation/animation.h"
#include "poligon/animation/animation_build.h"
#include "poligon/assets/cooking.h"
#include "poligon/ecs/ecs.h"
#include "poligon/ecs/state_dump.h"
#include "test_support.h"

namespace {

const glm::vec3 kUp{0.0f, 1.0f, 0.0f};

// "armature" (turned by `armature_turn` about y, scaled by `armature_scale`), "root" under it
// (the joint that moves with the character) and "hip" 1 m above the root.
poligon::Skeleton MakeSkeleton(float armature_turn, float armature_scale) {
    poligon::Skeleton skeleton;
    skeleton.joints.resize(3);
    skeleton.joints[0].name = "armature";
    skeleton.joints[0].rest.rotation = glm::angleAxis(armature_turn, kUp);
    skeleton.joints[0].rest.scale = glm::vec3(armature_scale);
    skeleton.joints[1].name = "root";
    skeleton.joints[1].parent = 0;
    skeleton.joints[2].name = "hip";
    skeleton.joints[2].parent = 1;
    skeleton.joints[2].rest.translation = {0.0f, 1.0f, 0.0f};
    return skeleton;
}

// "walk": the root 2 units along z in 1 s, bobbing up and down; "turn": a quarter turn left
// while stepping 1 unit along z in 1 s; "idle": the root stays; "keyed": in place, with root
// motion of its own (3 units along x in 2 s).
std::vector<poligon::AnimationClip> MakeClips(float length) {
    poligon::AnimationClip walk;
    walk.name = "walk";
    walk.duration_seconds = 1.0f;
    walk.channels.resize(1);
    walk.channels[0].joint = 1;
    walk.channels[0].translation_times = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    walk.channels[0].translations = {
        {0.0f, 0.0f, 0.0f}, {0.0f, 0.1f, 0.5f * length}, {0.0f, 0.0f, length}, {0.0f, 0.1f, 1.5f * length}, {0.0f, 0.0f, 2.0f * length}};
    poligon::AnimationClip turn;
    turn.name = "turn";
    turn.duration_seconds = 1.0f;
    turn.channels.resize(1);
    turn.channels[0].joint = 1;
    turn.channels[0].translation_times = {0.0f, 1.0f};
    turn.channels[0].translations = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, length}};
    turn.channels[0].rotation_times = {0.0f, 0.5f, 1.0f};
    turn.channels[0].rotations = {glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::angleAxis(glm::radians(45.0f), kUp),
                                  glm::angleAxis(glm::radians(90.0f), kUp)};
    poligon::AnimationClip idle;
    idle.name = "idle";
    idle.duration_seconds = 1.0f;
    idle.channels.resize(1);
    idle.channels[0].joint = 2;
    idle.channels[0].translation_times = {0.0f, 1.0f};
    idle.channels[0].translations = {{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    poligon::AnimationClip keyed = idle;
    keyed.name = "keyed";
    keyed.duration_seconds = 2.0f;
    keyed.root_motion.times = {0.0f, 2.0f};
    keyed.root_motion.translations = {{0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}};
    return {walk, turn, idle, keyed};
}

bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-4f) {
    return glm::length(a - b) <= tolerance;
}

// Where the root joint is in the model's space in the player's pose (the joint matrices of
// this skeleton have identity inverse binds).
glm::vec3 RootPlace(poligon::AnimationPlayer& player) {
    return glm::vec3(player.GetJointMatrices()[1][3]);
}

struct Mover {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    void Apply(const poligon::RootMotion& motion) {
        position += rotation * motion.translation;
        rotation = glm::normalize(rotation * motion.rotation);
    }
};

} // namespace

int main() {
    using test::Expect;

    poligon::RootMotionSettings settings;
    settings.joint = "root";
    const poligon::Skeleton skeleton = MakeSkeleton(0.0f, 1.0f);
    const auto set_pointer = poligon::BuildAnimationSet(skeleton, MakeClips(1.0f), &settings);
    const poligon::AnimationSet& set = *set_pointer;
    const int walk = set.FindClip("walk");
    const int turn = set.FindClip("turn");
    const int idle = set.FindClip("idle");
    const int keyed = set.FindClip("keyed");

    // --- What the clips carry ---
    Expect(set.HasRootMotion(walk) && Near(set.GetClipRootMotion(walk).translation, {0.0f, 0.0f, 2.0f}),
           "walk carries 2 m along z (its bobbing up and down stays in the clip)");
    Expect(Near(set.GetClipRootMotion(idle).translation, glm::vec3(0.0f)), "idle carries no movement");
    Expect(set.HasRootMotion(keyed) && Near(set.GetClipRootMotion(keyed).translation, {3.0f, 0.0f, 0.0f}),
           "keys given in code are the clip's root motion");
    const float turned = glm::degrees(glm::angle(set.GetClipRootMotion(turn).rotation));
    Expect(std::abs(turned - 90.0f) < 0.1f, "turn carries a quarter turn");
    const auto plain = poligon::BuildAnimationSet(skeleton, MakeClips(1.0f));
    Expect(!plain->HasRootMotion(walk) && plain->HasRootMotion(keyed), "without settings only keyed clips have root motion");

    // --- Step by step, and across the end of the clip ---
    {
        poligon::AnimationPlayer player(set);
        player.Play(walk, 0.0f);
        const glm::vec3 start = RootPlace(player);
        Mover mover;
        float bob = 0.0f;
        for (int tick = 0; tick < 10; ++tick) {
            mover.Apply(player.Update(0.3f));
            bob = std::max(bob, std::abs(RootPlace(player).y - start.y));
            Expect(Near(glm::vec3(RootPlace(player).x, 0.0f, RootPlace(player).z), glm::vec3(start.x, 0.0f, start.z)),
                   "the walk plays in place: the root keeps its spot on the ground");
        }
        std::printf("  walk over 3 s (ticks of 0.3 s): %.4f %.4f %.4f, bobbing kept %.3f\n", mover.position.x, mover.position.y,
                    mover.position.z, bob);
        Expect(Near(mover.position, {0.0f, 0.0f, 6.0f}, 1e-3f), "3 s of a 1 s walk of 2 m moves 6 m, across its ends");
        Expect(bob > 0.05f, "up and down stays in the clip without root_motion_vertical");
    }
    {
        poligon::AnimationPlayer player(set);
        player.Play(turn, 0.0f);
        Mover mover;
        for (int tick = 0; tick < 40; ++tick) {
            mover.Apply(player.Update(0.1f));
        }
        std::printf("  four turns: %.4f %.4f %.4f, facing turned %.2f degrees\n", mover.position.x, mover.position.y, mover.position.z,
                    glm::degrees(glm::angle(mover.rotation)));
        // q and -q are the same turn.
        Expect(Near(mover.position, glm::vec3(0.0f), 0.05f) && std::abs(mover.rotation.w) > 0.99999f,
               "four quarter turns walk a closed path and face the start again");
    }

    // --- A fade mixes both clips' movement ---
    {
        poligon::AnimationPlayer player(set);
        player.Play(walk, 0.0f);
        player.Update(0.2f);
        player.Play(idle, 0.5f);
        float last = 1e9f;
        bool falling = true;
        float total = 0.0f;
        for (int tick = 0; tick < 6; ++tick) {
            const float step = player.Update(0.1f).translation.z;
            falling = falling && step <= last + 1e-6f;
            last = step;
            total += step;
        }
        std::printf("  walk fading into idle over 0.5 s: %.4f m, last step %.5f\n", total, last);
        Expect(falling && total > 0.05f && total < 0.6f && std::abs(last) < 1e-5f,
               "fading from walk into idle slows the character smoothly to a stop");
    }

    // --- The joint's parent turned and scaled: root motion in the model's space ---
    {
        const poligon::Skeleton turned_skeleton = MakeSkeleton(glm::radians(90.0f), 0.01f);
        const auto turned_set = poligon::BuildAnimationSet(turned_skeleton, MakeClips(100.0f), &settings);
        const glm::vec3 moved = turned_set->GetClipRootMotion(walk).translation;
        std::printf("  under a turned armature at scale 0.01, walk of 200 units: %.4f %.4f %.4f\n", moved.x, moved.y, moved.z);
        Expect(Near(moved, {2.0f, 0.0f, 0.0f}, 1e-3f), "root motion comes in the model's space, turned and scaled as the armature");
    }

    // --- The archive keeps root motion; older archives load without it ---
    {
        std::string error;
        const std::vector<std::uint8_t> archive = set.SaveArchive();
        const auto loaded = poligon::AnimationSet::LoadArchive(skeleton, archive, error);
        Expect(loaded != nullptr && loaded->HasRootMotion(walk) && loaded->HasRootMotion(keyed), "the archive keeps root motion");
        poligon::AnimationPlayer a(set);
        poligon::AnimationPlayer b(*loaded);
        a.Play(turn, 0.0f);
        b.Play(turn, 0.0f);
        bool same = true;
        for (int tick = 0; tick < 15; ++tick) {
            const poligon::RootMotion x = a.Update(0.1f);
            const poligon::RootMotion y = b.Update(0.1f);
            same = same && x.translation == y.translation && x.rotation == y.rotation;
        }
        Expect(same, "a set loaded from the archive gives exactly the same root motion");
        const auto without = poligon::AnimationSet::LoadArchive(skeleton, plain->SaveArchive(), error);
        Expect(without != nullptr && !without->HasRootMotion(walk), "an archive without root motion loads without it");
    }

    // --- The player's state ---
    {
        poligon::AnimationPlayer a(set);
        a.Play(walk, 0.0f);
        for (int tick = 0; tick < 7; ++tick) {
            a.Update(1.0f / 60.0f);
        }
        a.Play(turn, 0.4f, false);
        a.SetSpeed(1.5f);
        for (int tick = 0; tick < 5; ++tick) {
            a.Update(1.0f / 60.0f);
        }
        const poligon::AnimationPlayerState state = a.GetState();
        Expect(state.clip == turn && state.fading_clip == walk && !state.loop && state.speed == 1.5f && state.fade_seconds == 0.4f,
               "the state holds both clips, the speed, looping and the fade");
        poligon::AnimationPlayer b(set);
        b.SetState(state);
        bool same = true;
        for (int tick = 0; tick < 60; ++tick) {
            const poligon::RootMotion x = a.Update(1.0f / 60.0f);
            const poligon::RootMotion y = b.Update(1.0f / 60.0f);
            same = same && x.translation == y.translation && x.rotation == y.rotation;
            const std::vector<glm::mat4> pose_a = a.GetJointMatrices();
            const std::vector<glm::mat4>& pose_b = b.GetJointMatrices();
            for (size_t j = 0; j < pose_a.size(); ++j) {
                same = same && pose_a[j] == pose_b[j];
            }
        }
        Expect(same, "a player given another's state plays on exactly as that one, pose and root motion");

        // As an ECS component whose members are registered, it is part of the state hash.
        flecs::world world;
        poligon::RegisterEngineTypes(world);
        world.component<poligon::AnimationPlayerState>()
            .member<int>("clip")
            .member<float>("time")
            .member<float>("speed")
            .member<bool>("loop")
            .member<int>("fading_clip")
            .member<float>("fading_time")
            .member<float>("fading_speed")
            .member<bool>("fading_loop")
            .member<float>("fade_seconds")
            .member<float>("fade_elapsed");
        const flecs::entity hog = world.entity("hog").set<poligon::AnimationPlayerState>(a.GetState());
        const std::uint64_t before = poligon::HashWorldState(world);
        // (The turn, which does not loop, has ended by now: its state no longer changes.)
        a.Play(walk, 0.0f);
        a.Update(1.0f / 60.0f);
        hog.set<poligon::AnimationPlayerState>(a.GetState());
        if (poligon::HashWorldState(world) == before) {
            std::printf("%s\n", poligon::DumpWorldStateToJson(world).c_str());
        }
        Expect(poligon::HashWorldState(world) != before, "the state hash sees the player's time move on");
    }

    // --- The asset list ---
    {
        poligon::AssetList list;
        std::string error;
        const bool read = poligon::ParseAssetList("poligon-assets 1\nmodel animals/hog\nsource hog.gltf\nroot_motion Reference Frame\n"
                                                  "root_motion_vertical 1\nroot_motion_turn 0\n",
                                                  list, error);
        const poligon::AssetEntry* hog = list.Find("animals/hog");
        Expect(read && hog != nullptr && hog->root_motion_joint == "Reference Frame" && hog->root_motion_vertical &&
                   !hog->root_motion_turn,
               "the asset list reads root_motion (a joint name with a space), root_motion_vertical and root_motion_turn");
    }
    return test::ExitCode();
}
