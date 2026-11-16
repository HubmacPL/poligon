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
#include <ozz/base/maths/soa_float.h>
#include <ozz/base/maths/soa_quaternion.h>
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


std::vector<float> MakeJointMask(const Skeleton& skeleton, int joint, float weight) {
    if (joint < 0 || joint >= static_cast<int>(skeleton.joints.size())) {
        FatalError("MakeJointMask: no such joint");
    }
    // Parents come before their children, so one pass finds everything under the joint.
    std::vector<bool> under(skeleton.joints.size(), false);
    std::vector<float> mask(skeleton.joints.size(), 0.0f);
    for (size_t i = static_cast<size_t>(joint); i < skeleton.joints.size(); ++i) {
        const int parent = skeleton.joints[i].parent;
        under[i] = static_cast<int>(i) == joint || (parent >= 0 && under[static_cast<size_t>(parent)]);
        mask[i] = under[i] ? weight : 0.0f;
    }
    return mask;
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

    // A layer above layer 0 (AddLayer): its two clips as layer 0 has them, and how it mixes in.
    struct BodyLayer {
        Layer current;
        Layer previous;
        float fade_seconds = 0.0f;
        float fade_elapsed = 0.0f;
        float weight = 1.0f;
        AnimationLayerBlend blend = AnimationLayerBlend::Override;
        std::vector<float> joint_weights;  // empty: every joint fully
        // Additive layers: a clip's first moment, and the movement from it.
        Layer reference;
        std::vector<ozz::math::SoaTransform> delta_current;
        std::vector<ozz::math::SoaTransform> delta_previous;
        std::vector<ozz::math::SimdFloat4> packed_mask;
    };

    const AnimationSet::Impl* set = nullptr;
    Layer current;
    Layer previous;
    float fade_seconds = 0.0f;
    float fade_elapsed = 0.0f;
    std::vector<BodyLayer> layers;  // layer i + 1
    // Per-joint shares of every pose mixed when layers play, four joints to a value.
    std::vector<std::vector<ozz::math::SimdFloat4>> shares;
    std::vector<ozz::math::SoaTransform> blended;
    std::vector<ozz::math::Float4x4> models;
    std::vector<glm::mat4> matrices;
    std::vector<glm::mat4> model_matrices;  // GetJointModelMatrices: matrices without the inverse binds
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

    void MakeLayer(Layer& layer) const {
        const ozz::animation::Skeleton& skeleton = *set->skeleton;
        layer.context = std::make_unique<ozz::animation::SamplingJob::Context>(skeleton.num_joints());
        layer.locals.resize(static_cast<size_t>(skeleton.num_soa_joints()));
    }

    BodyLayer& Extra(int layer, const char* what) {
        if (layer < 1 || layer > static_cast<int>(layers.size())) {
            FatalError((std::string("AnimationPlayer::") + what + ": no such layer").c_str());
        }
        return layers[static_cast<size_t>(layer - 1)];
    }
    const BodyLayer& Extra(int layer, const char* what) const {
        return const_cast<Impl*>(this)->Extra(layer, what);
    }

    // The share of the clip started last in a layer's mix of its two clips.
    static float FadeAmount(float elapsed, float seconds) {
        return elapsed < seconds ? elapsed / seconds : 1.0f;
    }

    // The movement of `layer`'s clip from its first moment to its current one (additive layers),
    // as ozz-animation's additive builder makes it: rotation conj(first) * now.
    void SampleDelta(Layer& layer, Layer& reference, std::vector<ozz::math::SoaTransform>& delta) const {
        Sample(layer);
        reference.clip = layer.clip;
        reference.time = 0.0f;
        Sample(reference);
        delta.resize(layer.locals.size());
        for (size_t i = 0; i < layer.locals.size(); ++i) {
            const ozz::math::SoaTransform& now = layer.locals[i];
            const ozz::math::SoaTransform& first = reference.locals[i];
            delta[i].translation = now.translation - first.translation;
            delta[i].rotation = ozz::math::Conjugate(first.rotation) * now.rotation;
            delta[i].scale = now.scale / first.scale;
        }
    }

    // Weights per joint, four to a value, as the blending job takes them.
    static void Pack(const std::vector<float>& weights, std::vector<ozz::math::SimdFloat4>& packed) {
        packed.resize((weights.size() + 3) / 4);
        for (size_t i = 0; i < packed.size(); ++i) {
            float four[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (size_t k = 0; k < 4 && i * 4 + k < weights.size(); ++k) {
                four[k] = weights[i * 4 + k];
            }
            packed[i] = ozz::math::simd_float4::Load(four[0], four[1], four[2], four[3]);
        }
    }

    // Every layer mixed: override layers from the top down, each taking its share of what the
    // layers below would show, joint by joint, layer 0 (or the rest pose) the rest; then the
    // additive layers on top.
    const std::vector<ozz::math::SoaTransform>& BlendLayers() {
        const ozz::animation::Skeleton& skeleton = *set->skeleton;
        const size_t joint_count = static_cast<size_t>(skeleton.num_joints());
        struct Source {
            const std::vector<ozz::math::SoaTransform>* pose;  // nullptr: the rest pose
            std::vector<float> weights;
        };
        std::vector<Source> sources;
        std::vector<float> remaining(joint_count, 1.0f);
        for (size_t l = layers.size(); l-- > 0;) {
            BodyLayer& layer = layers[l];
            if (layer.blend != AnimationLayerBlend::Override) {
                continue;
            }
            const float amount = FadeAmount(layer.fade_elapsed, layer.fade_seconds);
            const bool fading = layer.fade_elapsed < layer.fade_seconds && layer.previous.clip >= 0;
            const float base = glm::clamp(layer.weight, 0.0f, 1.0f);
            Source now{&layer.current.locals, std::vector<float>(joint_count, 0.0f)};
            Source before{&layer.previous.locals, std::vector<float>(joint_count, 0.0f)};
            for (size_t j = 0; j < joint_count; ++j) {
                const float mask = layer.joint_weights.empty() ? 1.0f : glm::clamp(layer.joint_weights[j], 0.0f, 1.0f);
                const float take_now = layer.current.clip >= 0 ? base * mask * amount : 0.0f;
                const float take_before = fading ? base * mask * (1.0f - amount) : 0.0f;
                now.weights[j] = remaining[j] * take_now;
                before.weights[j] = remaining[j] * take_before;
                remaining[j] *= 1.0f - take_now - take_before;
            }
            if (layer.current.clip >= 0) {
                Sample(layer.current);
                sources.push_back(std::move(now));
            }
            if (fading) {
                Sample(layer.previous);
                sources.push_back(std::move(before));
            }
        }
        const bool fading = fade_elapsed < fade_seconds && previous.clip >= 0;
        const float amount = fading ? fade_elapsed / fade_seconds : 1.0f;
        if (current.clip >= 0) {
            Sample(current);
            Source now{&current.locals, remaining};
            for (float& weight : now.weights) {
                weight *= amount;
            }
            sources.push_back(std::move(now));
            if (fading) {
                Sample(previous);
                Source before{&previous.locals, remaining};
                for (float& weight : before.weights) {
                    weight *= 1.0f - amount;
                }
                sources.push_back(std::move(before));
            }
        } else {
            sources.push_back(Source{nullptr, remaining});
        }
        shares.resize(sources.size());
        std::vector<ozz::animation::BlendingJob::Layer> job_layers(sources.size());
        for (size_t i = 0; i < sources.size(); ++i) {
            Pack(sources[i].weights, shares[i]);
            job_layers[i].transform = sources[i].pose != nullptr ? ozz::make_span(*sources[i].pose) : skeleton.joint_rest_poses();
            job_layers[i].weight = 1.0f;
            job_layers[i].joint_weights = ozz::make_span(shares[i]);
        }
        std::vector<ozz::animation::BlendingJob::Layer> additive;
        for (BodyLayer& layer : layers) {
            if (layer.blend != AnimationLayerBlend::Additive || (layer.current.clip < 0 && layer.previous.clip < 0)) {
                continue;
            }
            const float amount_here = FadeAmount(layer.fade_elapsed, layer.fade_seconds);
            const bool fading_here = layer.fade_elapsed < layer.fade_seconds && layer.previous.clip >= 0;
            Pack(layer.joint_weights, layer.packed_mask);
            const float base = glm::clamp(layer.weight, 0.0f, 1.0f);
            if (layer.current.clip >= 0) {
                SampleDelta(layer.current, layer.reference, layer.delta_current);
                ozz::animation::BlendingJob::Layer entry;
                entry.transform = ozz::make_span(layer.delta_current);
                entry.weight = base * amount_here;
                entry.joint_weights = ozz::make_span(layer.packed_mask);
                additive.push_back(entry);
            }
            if (fading_here) {
                SampleDelta(layer.previous, layer.reference, layer.delta_previous);
                ozz::animation::BlendingJob::Layer entry;
                entry.transform = ozz::make_span(layer.delta_previous);
                entry.weight = base * (1.0f - amount_here);
                entry.joint_weights = ozz::make_span(layer.packed_mask);
                additive.push_back(entry);
            }
        }
        ozz::animation::BlendingJob blend;
        blend.layers = ozz::make_span(job_layers);
        blend.additive_layers = ozz::make_span(additive);
        blend.rest_pose = skeleton.joint_rest_poses();
        blend.output = ozz::make_span(blended);
        if (!blend.Run()) {
            FatalError("AnimationPlayer: blending layers failed");
        }
        return blended;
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
    // Layers above 0 move on too; their root motion is not used.
    for (Impl::BodyLayer& layer : impl.layers) {
        impl.Advance(layer.current, delta_seconds);
        if (layer.fade_elapsed < layer.fade_seconds) {
            impl.Advance(layer.previous, delta_seconds);
            layer.fade_elapsed += delta_seconds;
            if (layer.fade_elapsed >= layer.fade_seconds) {
                layer.previous.clip = -1;  // the fade is over: only the current clip (or nothing) is left
            }
        }
    }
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
    bool layers_play = false;
    for (const Impl::BodyLayer& layer : impl.layers) {
        layers_play = layers_play || layer.current.clip >= 0 || layer.previous.clip >= 0;
    }
    if (impl.matrices_are_current || (impl.current.clip < 0 && !layers_play)) {
        if (!impl.matrices_are_current) {
            impl.matrices = impl.set->rest_matrices;
            impl.matrices_are_current = true;
        }
        return impl.matrices;
    }
    const ozz::animation::Skeleton& skeleton = *impl.set->skeleton;

    // Where every joint is relative to its parent: from the current clip alone, or mixed
    // with the clip that is fading out; while layers above 0 play, every layer (BlendLayers).
    const std::vector<ozz::math::SoaTransform>* locals = &impl.current.locals;
    if (layers_play) {
        locals = &impl.BlendLayers();
    } else {
        impl.Sample(impl.current);
    }
    if (!layers_play && impl.fade_elapsed < impl.fade_seconds) {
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

int AnimationPlayer::AddLayer(AnimationLayerBlend blend, std::vector<float> joint_weights) {
    Impl& impl = *impl_;
    if (static_cast<int>(impl.layers.size()) + 1 >= kMaxAnimationLayers) {
        FatalError("AnimationPlayer::AddLayer: at most kMaxAnimationLayers layers, layer 0 included");
    }
    impl.layers.emplace_back();
    Impl::BodyLayer& layer = impl.layers.back();
    impl.MakeLayer(layer.current);
    impl.MakeLayer(layer.previous);
    impl.MakeLayer(layer.reference);
    layer.blend = blend;
    const int index = static_cast<int>(impl.layers.size());
    SetLayerJointWeights(index, std::move(joint_weights));
    return index;
}

void AnimationPlayer::SetLayerJointWeights(int layer, std::vector<float> joint_weights) {
    Impl::BodyLayer& body = impl_->Extra(layer, "SetLayerJointWeights");
    if (!joint_weights.empty() && joint_weights.size() != static_cast<size_t>(impl_->set->skeleton->num_joints())) {
        FatalError("AnimationPlayer::SetLayerJointWeights: needs one weight per joint of the skeleton, or none");
    }
    body.joint_weights = std::move(joint_weights);
    impl_->matrices_are_current = false;
}

void AnimationPlayer::SetLayerWeight(int layer, float weight) {
    impl_->Extra(layer, "SetLayerWeight").weight = weight;
    impl_->matrices_are_current = false;
}

void AnimationPlayer::PlayOnLayer(int layer, int clip, float fade_seconds, bool loop) {
    if (layer == 0) {
        Play(clip, fade_seconds, loop);
        return;
    }
    Impl& impl = *impl_;
    Impl::BodyLayer& body = impl.Extra(layer, "PlayOnLayer");
    if (clip < 0 || clip >= static_cast<int>(impl.set->clips.size())) {
        FatalError("AnimationPlayer::PlayOnLayer: no such clip");
    }
    std::swap(body.current, body.previous);
    body.current.clip = clip;
    body.current.time = 0.0f;
    body.current.speed = 1.0f;
    body.current.loop = loop;
    body.current.context->Invalidate();
    // On a layer that played nothing the clip fades in over the pose below.
    body.fade_seconds = fade_seconds > 0.0f ? fade_seconds : 0.0f;
    body.fade_elapsed = 0.0f;
    if (body.fade_seconds == 0.0f) {
        body.previous.clip = -1;
    }
    impl.matrices_are_current = false;
}

void AnimationPlayer::StopLayer(int layer, float fade_seconds) {
    Impl& impl = *impl_;
    Impl::BodyLayer& body = impl.Extra(layer, "StopLayer");
    std::swap(body.current, body.previous);
    body.current.clip = -1;
    body.fade_seconds = body.previous.clip >= 0 && fade_seconds > 0.0f ? fade_seconds : 0.0f;
    body.fade_elapsed = 0.0f;
    if (body.fade_seconds == 0.0f) {
        body.previous.clip = -1;
    }
    impl.matrices_are_current = false;
}

void AnimationPlayer::SetLayerSpeed(int layer, float speed) {
    if (layer == 0) {
        SetSpeed(speed);
        return;
    }
    impl_->Extra(layer, "SetLayerSpeed").current.speed = speed;
}

int AnimationPlayer::GetLayerClip(int layer) const {
    return layer == 0 ? GetClip() : impl_->Extra(layer, "GetLayerClip").current.clip;
}

float AnimationPlayer::GetLayerTime(int layer) const {
    return layer == 0 ? GetTime() : impl_->Extra(layer, "GetLayerTime").current.time;
}

bool AnimationPlayer::IsLayerFinished(int layer) const {
    if (layer == 0) {
        return IsFinished();
    }
    const Impl::Layer& current = impl_->Extra(layer, "IsLayerFinished").current;
    return current.clip >= 0 && !current.loop && current.time >= impl_->set->clips[static_cast<size_t>(current.clip)]->duration();
}

int AnimationPlayer::GetLayerCount() const {
    return 1 + static_cast<int>(impl_->layers.size());
}

AnimationLayersState AnimationPlayer::GetLayersState() const {
    AnimationLayersState state;
    state.count = static_cast<int>(impl_->layers.size());
    for (size_t i = 0; i < impl_->layers.size(); ++i) {
        const Impl::BodyLayer& layer = impl_->layers[i];
        AnimationLayerState& out = state.layers[i];
        out.clip = layer.current.clip;
        out.time = layer.current.time;
        out.speed = layer.current.speed;
        out.loop = layer.current.loop;
        out.fading_clip = layer.previous.clip;
        out.fading_time = layer.previous.time;
        out.fading_speed = layer.previous.speed;
        out.fading_loop = layer.previous.loop;
        out.fade_seconds = layer.fade_seconds;
        out.fade_elapsed = layer.fade_elapsed;
        out.weight = layer.weight;
    }
    return state;
}

void AnimationPlayer::SetLayersState(const AnimationLayersState& state) {
    Impl& impl = *impl_;
    if (state.count != static_cast<int>(impl.layers.size())) {
        FatalError("AnimationPlayer::SetLayersState: the state has another number of layers than the player");
    }
    const int clips = static_cast<int>(impl.set->clips.size());
    for (size_t i = 0; i < impl.layers.size(); ++i) {
        const AnimationLayerState& in = state.layers[i];
        if (in.clip < -1 || in.clip >= clips || in.fading_clip < -1 || in.fading_clip >= clips) {
            FatalError("AnimationPlayer::SetLayersState: no such clip in the player's set");
        }
        Impl::BodyLayer& layer = impl.layers[i];
        layer.current.clip = in.clip;
        layer.current.time = in.time;
        layer.current.speed = in.speed;
        layer.current.loop = in.loop;
        layer.previous.clip = in.fading_clip;
        layer.previous.time = in.fading_time;
        layer.previous.speed = in.fading_speed;
        layer.previous.loop = in.fading_loop;
        layer.fade_seconds = in.fade_seconds;
        layer.fade_elapsed = in.fade_elapsed;
        layer.weight = in.weight;
        layer.current.context->Invalidate();
        layer.previous.context->Invalidate();
    }
    impl.matrices_are_current = false;
}

const std::vector<glm::mat4>& AnimationPlayer::GetJointModelMatrices() {
    const std::vector<glm::mat4>& skinning = GetJointMatrices();
    Impl& impl = *impl_;
    impl.model_matrices.resize(skinning.size());
    for (size_t i = 0; i < skinning.size(); ++i) {
        impl.model_matrices[i] = skinning[i] * glm::inverse(impl.set->inverse_binds[i]);
    }
    return impl.model_matrices;
}

} // namespace poligon
