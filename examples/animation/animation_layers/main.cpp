// Example: layers of the animation player. A small biped's legs walk on layer 0 while its upper
// body holds a rifle on layer 1 (joint weights from the spine up, MakeJointMask) and a recoil is
// added on layer 2 when it shoots; then the upper body changes to reloading with a fade, which
// leaves the legs alone. Prints where the foot and the hand are every few ticks.
// Usage: example_animation_layers
#include <cstdio>
#include <memory>
#include <vector>

#include "poligon/animation/animation.h"
#include "poligon/animation/animation_build.h"

namespace {

poligon::AnimationChannel Swing(int joint, glm::vec3 axis, float degrees) {
    poligon::AnimationChannel channel;
    channel.joint = joint;
    channel.rotation_times = {0.0f, 0.5f, 1.0f};
    channel.rotations = {glm::angleAxis(glm::radians(-degrees), axis), glm::angleAxis(glm::radians(degrees), axis),
                         glm::angleAxis(glm::radians(-degrees), axis)};
    return channel;
}

} // namespace

int main() {
    // pelvis -> leg -> foot; pelvis -> spine -> arm -> hand.
    poligon::Skeleton skeleton;
    const char* names[] = {"pelvis", "leg", "foot", "spine", "arm", "hand"};
    const int parents[] = {-1, 0, 1, 0, 3, 4};
    const glm::vec3 offsets[] = {{0, 1, 0}, {0, -0.1f, 0}, {0, -0.9f, 0}, {0, 0.5f, 0}, {0.2f, 0.2f, 0}, {0, 0, 0.6f}};
    for (int i = 0; i < 6; ++i) {
        poligon::Joint joint;
        joint.name = names[i];
        joint.parent = parents[i];
        joint.rest.translation = offsets[i];
        skeleton.joints.push_back(joint);
    }
    const glm::vec3 x(1, 0, 0);
    std::vector<poligon::AnimationClip> clips(4);
    clips[0] = {"walk", 1.0f, {Swing(1, x, 25.0f), Swing(4, x, 20.0f)}, {}};       // legs swing (and arms, which layer 1 hides)
    clips[1] = {"hold_rifle", 1.0f, {Swing(4, x, 2.0f)}, {}};                      // the arm barely moves
    clips[2] = {"reload", 1.0f, {Swing(4, glm::vec3(0, 1, 0), 30.0f)}, {}};        // the arm works the bolt
    poligon::AnimationChannel kick;                                                // the spine kicked back
    kick.joint = 3;
    kick.rotation_times = {0.0f, 0.1f, 0.4f};
    kick.rotations = {glm::quat(1, 0, 0, 0), glm::angleAxis(glm::radians(-8.0f), x), glm::quat(1, 0, 0, 0)};
    clips[3] = {"recoil", 0.4f, {kick}, {}};
    const std::unique_ptr<poligon::AnimationSet> set = poligon::BuildAnimationSet(skeleton, clips);

    poligon::AnimationPlayer player(*set);
    const int upper = player.AddLayer(poligon::AnimationLayerBlend::Override,
                                      poligon::MakeJointMask(skeleton, skeleton.FindJoint("spine")));
    const int recoil = player.AddLayer(poligon::AnimationLayerBlend::Additive);
    player.Play(set->FindClip("walk"));
    player.PlayOnLayer(upper, set->FindClip("hold_rifle"), 0.0f);
    const int foot = skeleton.FindJoint("foot");
    const int hand = skeleton.FindJoint("hand");
    for (int tick = 0; tick <= 90; ++tick) {
        if (tick == 30) {
            player.PlayOnLayer(recoil, set->FindClip("recoil"), 0.0f, false);  // a shot
        }
        if (tick == 60) {
            player.PlayOnLayer(upper, set->FindClip("reload"), 0.2f);  // the legs walk on
        }
        player.Update(1.0f / 60.0f);
        if (tick % 15 == 0) {
            // Where the joints are in the model's own space: what a rifle hung on the hand (or
            // the camera at the eyes) follows, model place * this matrix. A model file's joints
            // that no vertex follows are kept for this by the asset list's "keep_joint NAME".
            const std::vector<glm::mat4>& joints = player.GetJointModelMatrices();
            const glm::vec3 foot_at(joints[static_cast<size_t>(foot)][3]);
            const glm::vec3 hand_at(joints[static_cast<size_t>(hand)][3]);
            std::printf("tick %2d: foot (%.2f %.2f %.2f), hand (%.2f %.2f %.2f)\n", tick, foot_at.x, foot_at.y, foot_at.z, hand_at.x, hand_at.y,
                        hand_at.z);
        }
    }
    return 0;
}
