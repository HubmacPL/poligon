// Example: root motion (a character moved over the ground by its clips) and the player's state.
//
// A walk clip moves the skeleton's "root" joint 1.6 m forward per second. Built with
// RootMotionSettings, that movement is taken out of the clip (which then plays in place) and
// AnimationPlayer::Update hands it back every tick, so the game moves the character by exactly
// what the feet do, also while one clip fades into another. A cooked model gets the same with
// "root_motion JOINT" in the asset list. The player's state is plain values
// (AnimationPlayerState), for a game to keep in an ECS component and put back.
// Usage: example_root_motion
#include <cstdio>
#include <vector>

#include "poligon/animation/animation.h"
#include "poligon/animation/animation_build.h"

int main() {
    // --- A skeleton: the root joint moves with the character, the hip sits above it. ---
    poligon::Skeleton skeleton;
    skeleton.joints.resize(2);
    skeleton.joints[0].name = "root";
    skeleton.joints[1].name = "hip";
    skeleton.joints[1].parent = 0;
    skeleton.joints[1].rest.translation = {0.0f, 0.9f, 0.0f};

    // --- Two clips: a walk that moves the root 1.6 m along z in 1 s, and an idle in place. ---
    poligon::AnimationClip walk;
    walk.name = "walk";
    walk.duration_seconds = 1.0f;
    walk.channels.resize(1);
    walk.channels[0].joint = skeleton.FindJoint("root");
    walk.channels[0].translation_times = {0.0f, 1.0f};
    walk.channels[0].translations = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.6f}};
    poligon::AnimationClip idle;
    idle.name = "idle";
    idle.duration_seconds = 2.0f;

    // --- Root motion taken from the root joint while the set is built. ---
    poligon::RootMotionSettings root_motion;
    root_motion.joint = "root";
    const std::unique_ptr<poligon::AnimationSet> built = poligon::BuildAnimationSet(skeleton, {walk, idle}, &root_motion);
    const poligon::AnimationSet& animations = *built;
    const poligon::RootMotion per_loop = animations.GetClipRootMotion(animations.FindClip("walk"));
    std::printf("walk moves %.2f m per loop\n", static_cast<double>(per_loop.translation.z));

    // --- The game moves the character by what Update returns: 2 s of walking, then a stop. ---
    glm::vec3 position(0.0f);
    glm::quat facing(1.0f, 0.0f, 0.0f, 0.0f);
    poligon::AnimationPlayer player(animations);
    player.Play(animations.FindClip("walk"), 0.0f);
    for (int tick = 0; tick < 180; ++tick) {
        if (tick == 120) {
            player.Play(animations.FindClip("idle"), 0.5f);  // the walk slows to a stop over half a second
        }
        const poligon::RootMotion motion = player.Update(1.0f / 60.0f);
        position += facing * motion.translation;
        facing = facing * motion.rotation;
    }
    std::printf("after 2 s of walking and a stop: %.3f m forward\n", static_cast<double>(position.z));

    // --- The state, as a game would keep it, and a second player put into it. ---
    const poligon::AnimationPlayerState state = player.GetState();
    poligon::AnimationPlayer copy(animations);
    copy.SetState(state);
    std::printf("state: clip \"%s\" at %.3f s, fading out \"%s\"\n", animations.GetClipName(state.clip), static_cast<double>(state.time),
                state.fading_clip >= 0 ? animations.GetClipName(state.fading_clip) : "nothing");
    return copy.GetClip() == player.GetClip() && copy.GetTime() == player.GetTime() ? 0 : 1;
}
