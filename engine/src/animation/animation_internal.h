#pragma once

// Private to the animation libraries: what poligon_animation (playing, archives) and
// poligon_animation_build (building sets from clips) share.

#include <string>
#include <vector>

#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/track.h>
#include <ozz/base/memory/unique_ptr.h>

#include "poligon/animation/animation.h"

namespace poligon {

// A clip's root motion: where the character is (translation) and how it is turned
// (rotation) over the clip, by ratio 0 to 1, in the space of the joint it was taken from's
// parent; `frame_rotation` and `frame_scale` take that space into the model's (that
// parent's rest place). Both tracks null: the clip has none.
struct AnimationClipMotion {
    ozz::unique_ptr<ozz::animation::Float3Track> translation;
    ozz::unique_ptr<ozz::animation::QuaternionTrack> rotation;
    glm::quat frame_rotation{1.0f, 0.0f, 0.0f, 0.0f};
    float frame_scale = 1.0f;
};

struct AnimationSet::Impl {
    ozz::unique_ptr<ozz::animation::Skeleton> skeleton;
    std::vector<ozz::unique_ptr<ozz::animation::Animation>> clips;
    std::vector<std::string> clip_names;
    std::vector<glm::mat4> inverse_binds;
    // Used by players before their first Play.
    std::vector<glm::mat4> rest_matrices;

    std::vector<AnimationClipMotion> motions;  // one per clip
};

// A clip's root motion at `ratio` (0 to 1), in its track's own space; identity without it.
RootMotion SampleClipMotion(const AnimationClipMotion& motion, float ratio);
// The rigid moves of root motion: `a` then `b` (b given from where a leaves), and the move back.
RootMotion Combine(const RootMotion& a, const RootMotion& b);
RootMotion Inverse(const RootMotion& a);

} // namespace poligon
