#include "poligon/animation/animation.h"

#include <cmath>
#include <cstring>

#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/motion_blending_job.h>
#include <ozz/animation/runtime/track_sampling_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/maths/transform.h>
#include <ozz/base/memory/unique_ptr.h>

#include "poligon/core/fatal_error.h"
#include "../animation_internal.h"

namespace poligon {

glm::mat4 JointTransform::ToMatrix() const {
    glm::mat4 matrix = glm::mat4_cast(rotation);
    matrix[0] *= scale.x;
    matrix[1] *= scale.y;
    matrix[2] *= scale.z;
    matrix[3] = glm::vec4(translation, 1.0f);
    return matrix;
}

int Skeleton::FindJoint(const char* name) const {
    for (size_t i = 0; i < joints.size(); ++i) {
        if (joints[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::vector<JointTransform> GetRestPose(const Skeleton& skeleton) {
    std::vector<JointTransform> pose;
    pose.reserve(skeleton.joints.size());
    for (const Joint& joint : skeleton.joints) {
        pose.push_back(joint.rest);
    }
    return pose;
}

std::vector<glm::mat4> ComputeJointMatrices(const Skeleton& skeleton, const std::vector<JointTransform>& pose) {
    if (pose.size() != skeleton.joints.size()) {
        FatalError("ComputeJointMatrices: the pose must have one entry per joint of the skeleton");
    }
    // First where each joint is in the model's space (parents come before children, so one
    // pass is enough), then combined with the joint's inverse bind matrix.
    std::vector<glm::mat4> matrices(pose.size());
    for (size_t i = 0; i < pose.size(); ++i) {
        const glm::mat4 local = pose[i].ToMatrix();
        const int parent = skeleton.joints[i].parent;
        matrices[i] = parent >= 0 ? matrices[static_cast<size_t>(parent)] * local : local;
    }
    for (size_t i = 0; i < pose.size(); ++i) {
        matrices[i] = matrices[i] * skeleton.joints[i].inverse_bind;
    }
    return matrices;
}


RootMotion SampleClipMotion(const AnimationClipMotion& motion, float ratio) {
    RootMotion result;
    if (!motion.translation) {
        return result;
    }
    ozz::math::Float3 translation;
    ozz::animation::Float3TrackSamplingJob translation_job;
    translation_job.track = motion.translation.get();
    translation_job.ratio = ratio;
    translation_job.result = &translation;
    ozz::math::Quaternion rotation;
    ozz::animation::QuaternionTrackSamplingJob rotation_job;
    rotation_job.track = motion.rotation.get();
    rotation_job.ratio = ratio;
    rotation_job.result = &rotation;
    if (!translation_job.Run() || !rotation_job.Run()) {
        FatalError("AnimationPlayer: sampling root motion failed");
    }
    result.translation = {translation.x, translation.y, translation.z};
    result.rotation = glm::normalize(glm::quat(rotation.w, rotation.x, rotation.y, rotation.z));
    return result;
}

RootMotion Combine(const RootMotion& a, const RootMotion& b) {
    RootMotion result;
    result.translation = a.translation + a.rotation * b.translation;
    result.rotation = glm::normalize(a.rotation * b.rotation);
    return result;
}

RootMotion Inverse(const RootMotion& a) {
    RootMotion result;
    result.rotation = glm::conjugate(a.rotation);
    result.translation = -(result.rotation * a.translation);
    return result;
}

namespace {

// A move found in a motion track's space, in the model's space.
RootMotion ToModelSpace(const AnimationClipMotion& motion, const RootMotion& move) {
    RootMotion result;
    result.translation = motion.frame_rotation * (move.translation * motion.frame_scale);
    result.rotation = glm::normalize(motion.frame_rotation * move.rotation * glm::conjugate(motion.frame_rotation));
    return result;
}

// Root motion's section of an archive, after the clips (archives without it have no root motion).
constexpr std::uint32_t kRootMotionTag = 0x31544d52;  // "RMT1"

} // namespace

AnimationSet::AnimationSet() : impl_(std::make_unique<Impl>()) {}

AnimationSet::~AnimationSet() = default;

std::vector<std::uint8_t> AnimationSet::SaveArchive() const {
    ozz::io::MemoryStream stream;
    ozz::io::OArchive archive(&stream);
    archive << *impl_->skeleton;
    archive << static_cast<std::uint32_t>(impl_->clips.size());
    for (const ozz::unique_ptr<ozz::animation::Animation>& clip : impl_->clips) {
        archive << *clip;
    }
    std::uint32_t moving = 0;
    for (const AnimationClipMotion& motion : impl_->motions) {
        moving += motion.translation ? 1u : 0u;
    }
    if (moving > 0) {
        archive << kRootMotionTag;
        archive << moving;
        for (size_t i = 0; i < impl_->motions.size(); ++i) {
            const AnimationClipMotion& motion = impl_->motions[i];
            if (!motion.translation) {
                continue;
            }
            archive << static_cast<std::uint32_t>(i);
            archive << *motion.translation;
            archive << *motion.rotation;
            for (const float value : {motion.frame_rotation.x, motion.frame_rotation.y, motion.frame_rotation.z, motion.frame_rotation.w,
                                      motion.frame_scale}) {
                archive << value;
            }
        }
    }
    std::vector<std::uint8_t> bytes(stream.Size());
    stream.Seek(0, ozz::io::Stream::kSet);
    if (stream.Read(bytes.data(), bytes.size()) != bytes.size()) {
        FatalError("AnimationSet::SaveArchive: cannot read back the archive");
    }
    return bytes;
}

std::unique_ptr<AnimationSet> AnimationSet::LoadArchive(const Skeleton& skeleton, const std::vector<std::uint8_t>& bytes,
                                                        std::string& error) {
    ozz::io::MemoryStream stream;
    if (bytes.empty() || stream.Write(bytes.data(), bytes.size()) != bytes.size()) {
        error = "empty animation archive";
        return nullptr;
    }
    stream.Seek(0, ozz::io::Stream::kSet);
    ozz::io::IArchive archive(&stream);
    if (!archive.TestTag<ozz::animation::Skeleton>()) {
        error = "not an ozz-animation archive with a skeleton";
        return nullptr;
    }
    std::unique_ptr<AnimationSet> set(new AnimationSet());
    Impl& impl = *set->impl_;
    impl.skeleton = ozz::make_unique<ozz::animation::Skeleton>();
    archive >> *impl.skeleton;
    // The joints carry their index in their names (see AddChildren): they must be ours.
    const size_t joint_count = skeleton.joints.size();
    bool fits = impl.skeleton->num_joints() == static_cast<int>(joint_count);
    for (size_t i = 0; fits && i < joint_count; ++i) {
        fits = std::to_string(i) + ":" + skeleton.joints[i].name == impl.skeleton->joint_names()[i];
    }
    if (!fits) {
        error = "the animation archive was made for another skeleton";
        return nullptr;
    }
    std::uint32_t clip_count = 0;
    archive >> clip_count;
    for (std::uint32_t i = 0; i < clip_count; ++i) {
        if (!archive.TestTag<ozz::animation::Animation>()) {
            error = "the animation archive is cut short";
            return nullptr;
        }
        ozz::unique_ptr<ozz::animation::Animation> clip = ozz::make_unique<ozz::animation::Animation>();
        archive >> *clip;
        if (clip->num_tracks() != static_cast<int>(joint_count)) {
            error = "a clip in the animation archive does not fit the skeleton";
            return nullptr;
        }
        impl.clip_names.push_back(clip->name());
        impl.clips.push_back(std::move(clip));
    }
    impl.motions.resize(impl.clips.size());
    if (stream.Tell() < static_cast<int>(stream.Size())) {
        std::uint32_t tag = 0;
        std::uint32_t moving = 0;
        archive >> tag;
        archive >> moving;
        if (tag != kRootMotionTag || moving > clip_count) {
            error = "the animation archive's root motion is damaged";
            return nullptr;
        }
        for (std::uint32_t k = 0; k < moving; ++k) {
            std::uint32_t index = 0;
            archive >> index;
            if (index >= clip_count || !archive.TestTag<ozz::animation::Float3Track>()) {
                error = "the animation archive's root motion is damaged";
                return nullptr;
            }
            AnimationClipMotion& motion = impl.motions[index];
            motion.translation = ozz::make_unique<ozz::animation::Float3Track>();
            archive >> *motion.translation;
            if (!archive.TestTag<ozz::animation::QuaternionTrack>()) {
                error = "the animation archive's root motion is damaged";
                return nullptr;
            }
            motion.rotation = ozz::make_unique<ozz::animation::QuaternionTrack>();
            archive >> *motion.rotation;
            for (float* value : {&motion.frame_rotation.x, &motion.frame_rotation.y, &motion.frame_rotation.z, &motion.frame_rotation.w,
                                 &motion.frame_scale}) {
                archive >> *value;
            }
        }
    }
    for (const Joint& joint : skeleton.joints) {
        impl.inverse_binds.push_back(joint.inverse_bind);
    }
    impl.rest_matrices = ComputeJointMatrices(skeleton, GetRestPose(skeleton));
    return set;
}

int AnimationSet::GetJointCount() const {
    return impl_->skeleton->num_joints();
}

int AnimationSet::GetClipCount() const {
    return static_cast<int>(impl_->clips.size());
}

const char* AnimationSet::GetClipName(int clip) const {
    if (clip < 0 || clip >= GetClipCount()) {
        FatalError("AnimationSet::GetClipName: no such clip");
    }
    return impl_->clip_names[static_cast<size_t>(clip)].c_str();
}

float AnimationSet::GetClipDuration(int clip) const {
    if (clip < 0 || clip >= GetClipCount()) {
        FatalError("AnimationSet::GetClipDuration: no such clip");
    }
    return impl_->clips[static_cast<size_t>(clip)]->duration();
}

bool AnimationSet::HasRootMotion(int clip) const {
    if (clip < 0 || clip >= GetClipCount()) {
        FatalError("AnimationSet::HasRootMotion: no such clip");
    }
    return impl_->motions[static_cast<size_t>(clip)].translation != nullptr;
}

RootMotion AnimationSet::GetClipRootMotion(int clip) const {
    if (clip < 0 || clip >= GetClipCount()) {
        FatalError("AnimationSet::GetClipRootMotion: no such clip");
    }
    const AnimationClipMotion& motion = impl_->motions[static_cast<size_t>(clip)];
    return ToModelSpace(motion, Combine(Inverse(SampleClipMotion(motion, 0.0f)), SampleClipMotion(motion, 1.0f)));
}

int AnimationSet::FindClip(const char* name) const {
    for (size_t i = 0; i < impl_->clip_names.size(); ++i) {
        if (impl_->clip_names[i] == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

struct AnimationPlayer::Impl {
    // One clip being played: the current one, or the one fading out.
    struct Layer {
        int clip = -1;
        float time = 0.0f;
        float speed = 1.0f;
        bool loop = true;
        std::unique_ptr<ozz::animation::SamplingJob::Context> context;
        std::vector<ozz::math::SoaTransform> locals;
    };

    const AnimationSet::Impl* set = nullptr;
    Layer current;
    Layer previous;
    float fade_seconds = 0.0f;
    float fade_elapsed = 0.0f;
    std::vector<ozz::math::SoaTransform> blended;
    std::vector<ozz::math::Float4x4> models;
    std::vector<glm::mat4> matrices;
    bool matrices_are_current = false;

    // Moves the layer's time on and returns its clip's root motion over that time, in the
    // model's space (identity for a clip without it).
    RootMotion Advance(Layer& layer, float delta_seconds) const {
        if (layer.clip < 0) {
            return RootMotion{};
        }
        const float duration = set->clips[static_cast<size_t>(layer.clip)]->duration();
        const float start = layer.time;
        const float unwrapped = layer.time + delta_seconds * layer.speed;
        layer.time = unwrapped;
        int loops = 0;  // ends of the clip passed, forwards (+) or backwards (-)
        if (layer.loop) {
            layer.time = std::fmod(layer.time, duration);
            if (layer.time < 0.0f) {
                layer.time += duration;
            }
            loops = static_cast<int>(std::floor(unwrapped / duration));
        } else {
            layer.time = layer.time < 0.0f ? 0.0f : layer.time > duration ? duration : layer.time;
        }
        const AnimationClipMotion& motion = set->motions[static_cast<size_t>(layer.clip)];
        if (!motion.translation) {
            return RootMotion{};
        }
        // From where the clip had the character at the start to where it has it now, with the
        // clip's whole movement (from its first moment to its last) once per end passed.
        const RootMotion first_inverse = Inverse(SampleClipMotion(motion, 0.0f));
        const RootMotion whole = Combine(first_inverse, SampleClipMotion(motion, 1.0f));
        RootMotion move = Inverse(Combine(first_inverse, SampleClipMotion(motion, start / duration)));
        for (int i = 0; i < loops; ++i) {
            move = Combine(move, whole);
        }
        for (int i = 0; i > loops; --i) {
            move = Combine(move, Inverse(whole));
        }
        move = Combine(move, Combine(first_inverse, SampleClipMotion(motion, layer.time / duration)));
        return ToModelSpace(motion, move);
    }

    void Sample(Layer& layer) const {
        const ozz::animation::Animation& animation = *set->clips[static_cast<size_t>(layer.clip)];
        ozz::animation::SamplingJob job;
        job.animation = &animation;
        job.context = layer.context.get();
        job.ratio = layer.time / animation.duration();
        job.output = ozz::make_span(layer.locals);
        if (!job.Run()) {
            FatalError("AnimationPlayer: sampling a clip failed");
        }
    }
};

AnimationPlayer::AnimationPlayer(const AnimationSet& set) : impl_(std::make_unique<Impl>()) {
    impl_->set = set.impl_.get();
    const ozz::animation::Skeleton& skeleton = *impl_->set->skeleton;
    for (Impl::Layer* layer : {&impl_->current, &impl_->previous}) {
        layer->context = std::make_unique<ozz::animation::SamplingJob::Context>(skeleton.num_joints());
        layer->locals.resize(static_cast<size_t>(skeleton.num_soa_joints()));
    }
    impl_->blended.resize(static_cast<size_t>(skeleton.num_soa_joints()));
    impl_->models.resize(static_cast<size_t>(skeleton.num_joints()));
    impl_->matrices = impl_->set->rest_matrices;
    impl_->matrices_are_current = true;
}

AnimationPlayer::~AnimationPlayer() = default;

void AnimationPlayer::Play(int clip, float fade_seconds, bool loop) {
    if (clip < 0 || clip >= static_cast<int>(impl_->set->clips.size())) {
        FatalError("AnimationPlayer::Play: no such clip");
    }
    // What is playing now becomes the clip that fades out. If a fade was still under way,
    // its older clip is dropped; the change shows as a small jump only when clips are
    // switched faster than they fade.
    std::swap(impl_->current, impl_->previous);
    impl_->current.clip = clip;
    impl_->current.time = 0.0f;
    impl_->current.speed = 1.0f;
    impl_->current.loop = loop;
    impl_->current.context->Invalidate();
    impl_->fade_seconds = impl_->previous.clip >= 0 && fade_seconds > 0.0f ? fade_seconds : 0.0f;
    impl_->fade_elapsed = 0.0f;
    impl_->matrices_are_current = false;
}

void AnimationPlayer::SetSpeed(float speed) {
    impl_->current.speed = speed;
}

RootMotion AnimationPlayer::Update(float delta_seconds) {
    Impl& impl = *impl_;
    const RootMotion current = impl.Advance(impl.current, delta_seconds);
    impl.matrices_are_current = false;
    if (impl.fade_elapsed >= impl.fade_seconds) {
        return current;
    }
    const RootMotion previous = impl.Advance(impl.previous, delta_seconds);
    impl.fade_elapsed += delta_seconds;
    // Both clips' movement, mixed by their weights at the step's end (as the pose is).
    const float amount = impl.fade_elapsed < impl.fade_seconds ? impl.fade_elapsed / impl.fade_seconds : 1.0f;
    ozz::math::Transform deltas[2];
    const RootMotion* moves[2] = {&previous, &current};
    for (int i = 0; i < 2; ++i) {
        deltas[i].translation = ozz::math::Float3(moves[i]->translation.x, moves[i]->translation.y, moves[i]->translation.z);
        deltas[i].rotation =
            ozz::math::Quaternion(moves[i]->rotation.x, moves[i]->rotation.y, moves[i]->rotation.z, moves[i]->rotation.w);
        deltas[i].scale = ozz::math::Float3::one();
    }
    ozz::animation::MotionBlendingJob::Layer layers[2];
    layers[0].weight = 1.0f - amount;
    layers[0].delta = &deltas[0];
    layers[1].weight = amount;
    layers[1].delta = &deltas[1];
    ozz::math::Transform blended;
    ozz::animation::MotionBlendingJob blend;
    blend.layers = layers;
    blend.output = &blended;
    if (!blend.Run()) {
        FatalError("AnimationPlayer: mixing root motion failed");
    }
    RootMotion result;
    result.translation = {blended.translation.x, blended.translation.y, blended.translation.z};
    result.rotation = glm::normalize(glm::quat(blended.rotation.w, blended.rotation.x, blended.rotation.y, blended.rotation.z));
    return result;
}

AnimationPlayerState AnimationPlayer::GetState() const {
    const Impl& impl = *impl_;
    AnimationPlayerState state;
    state.clip = impl.current.clip;
    state.time = impl.current.time;
    state.speed = impl.current.speed;
    state.loop = impl.current.loop;
    state.fading_clip = impl.previous.clip;
    state.fading_time = impl.previous.time;
    state.fading_speed = impl.previous.speed;
    state.fading_loop = impl.previous.loop;
    state.fade_seconds = impl.fade_seconds;
    state.fade_elapsed = impl.fade_elapsed;
    return state;
}

void AnimationPlayer::SetState(const AnimationPlayerState& state) {
    Impl& impl = *impl_;
    const int count = static_cast<int>(impl.set->clips.size());
    if (state.clip < -1 || state.clip >= count || state.fading_clip < -1 || state.fading_clip >= count ||
        (state.clip < 0 && state.fading_clip >= 0)) {
        FatalError("AnimationPlayer::SetState: no such clip in the player's set");
    }
    impl.current.clip = state.clip;
    impl.current.time = state.time;
    impl.current.speed = state.speed;
    impl.current.loop = state.loop;
    impl.previous.clip = state.fading_clip;
    impl.previous.time = state.fading_time;
    impl.previous.speed = state.fading_speed;
    impl.previous.loop = state.fading_loop;
    impl.fade_seconds = state.fade_seconds;
    impl.fade_elapsed = state.fade_elapsed;
    impl.current.context->Invalidate();
    impl.previous.context->Invalidate();
    impl.matrices_are_current = false;
    if (state.clip < 0) {
        impl.matrices = impl.set->rest_matrices;
        impl.matrices_are_current = true;
    }
}

int AnimationPlayer::GetClip() const {
    return impl_->current.clip;
}

float AnimationPlayer::GetTime() const {
    return impl_->current.time;
}

bool AnimationPlayer::IsFinished() const {
    if (impl_->current.clip < 0 || impl_->current.loop) {
        return false;
    }
    return impl_->current.time >= impl_->set->clips[static_cast<size_t>(impl_->current.clip)]->duration();
}

const std::vector<glm::mat4>& AnimationPlayer::GetJointMatrices() {
    Impl& impl = *impl_;
    if (impl.matrices_are_current || impl.current.clip < 0) {
        return impl.matrices;
    }
    const ozz::animation::Skeleton& skeleton = *impl.set->skeleton;

    // Where every joint is relative to its parent: from the current clip alone, or mixed
    // with the clip that is fading out.
    impl.Sample(impl.current);
    const std::vector<ozz::math::SoaTransform>* locals = &impl.current.locals;
    if (impl.fade_elapsed < impl.fade_seconds) {
        impl.Sample(impl.previous);
        const float amount = impl.fade_elapsed / impl.fade_seconds;
        ozz::animation::BlendingJob::Layer layers[2];
        layers[0].transform = ozz::make_span(impl.previous.locals);
        layers[0].weight = 1.0f - amount;
        layers[1].transform = ozz::make_span(impl.current.locals);
        layers[1].weight = amount;
        ozz::animation::BlendingJob blend;
        blend.layers = layers;
        blend.rest_pose = skeleton.joint_rest_poses();
        blend.output = ozz::make_span(impl.blended);
        if (!blend.Run()) {
            FatalError("AnimationPlayer: blending two clips failed");
        }
        locals = &impl.blended;
    }

    // Then where every joint is in the model's space, and from that the matrix that moves
    // a vertex from where it was modeled.
    ozz::animation::LocalToModelJob to_model;
    to_model.skeleton = &skeleton;
    to_model.input = ozz::make_span(*locals);
    to_model.output = ozz::make_span(impl.models);
    if (!to_model.Run()) {
        FatalError("AnimationPlayer: computing joint positions failed");
    }
    for (size_t i = 0; i < impl.models.size(); ++i) {
        glm::mat4 model;
        for (int column = 0; column < 4; ++column) {
            ozz::math::StorePtrU(impl.models[i].cols[column], &model[column].x);
        }
        impl.matrices[i] = model * impl.set->inverse_binds[i];
    }
    impl.matrices_are_current = true;
    return impl.matrices;
}

} // namespace poligon
