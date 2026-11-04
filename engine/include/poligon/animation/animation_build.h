#pragma once

#include <memory>
#include <string>
#include <vector>

#include "poligon/animation/animation.h"

namespace poligon {

// Where clips carry the character's movement over the ground (root motion; see RootMotion).
// `joint` names the joint that moves with the character in the clips (a root, or a joint under
// roots that do not move). What it does over a clip is taken out of the clip (ozz-animation's
// MotionExtractor) and becomes the clip's root motion: its steps along x and z of its parent's
// space (that space's y must point up; for a root it is the model's), with `vertical` also
// along y, and with `turn` its turns about y; the clip then plays in place, as the joint was
// at the clip's start. Clips with RootMotionKeys of their own keep those.
struct RootMotionSettings {
    std::string joint;
    bool vertical = false;
    bool turn = true;
};

// Builds an AnimationSet from a skeleton and its clips (as LoadModelFromFile gives them),
// with ozz-animation's offline tools. Takes a moment; build once per model and share it. A
// clip may leave joints out; those stay in their rest pose. With `root_motion`, root motion is
// taken from that joint (a joint the skeleton does not have stops the program).
//
// Needs the library poligon_animation_build (a tool-side part, linked by poligon_engine): the
// asset cooker builds sets this way and stores them as archives, so a game that only loads
// cooked models gets its sets from AnimationSet::LoadArchive and can do without it.
std::unique_ptr<AnimationSet> BuildAnimationSet(const Skeleton& skeleton, const std::vector<AnimationClip>& clips,
                                                const RootMotionSettings* root_motion = nullptr);

} // namespace poligon
