#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "poligon/core/math.h"

namespace poligon {

// Skeletal animation data.
//
// A skeleton is a tree of joints (bones). Each vertex of a skinned mesh follows up to four
// joints (see SkinVertex in renderer.h); when the joints move, the mesh bends with them.
// An animation clip stores how the joints move over time.

// Where a joint is relative to its parent: first scaled, then rotated, then moved.
struct JointTransform {
    glm::vec3 translation{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};  // w, x, y, z: no rotation
    glm::vec3 scale{1.0f};

    glm::mat4 ToMatrix() const;
};

struct Joint {
    std::string name;
    // Index of the parent joint, -1 for a root. A parent always comes before its children.
    int parent = -1;
    // The joint's place relative to its parent when no animation plays.
    JointTransform rest;
    // Takes a vertex from the mesh's space into this joint's space in the pose the mesh
    // was modeled in ("bind pose"). Identity for joints no vertex follows.
    glm::mat4 inverse_bind{1.0f};
};

struct Skeleton {
    std::vector<Joint> joints;

    // Index of the joint with this name, or -1.
    int FindJoint(const char* name) const;
};

// The movement of one joint in one clip. Each of the three parts has its own list of keys
// (a time in seconds and a value); a part without keys keeps the joint's rest value.
struct AnimationChannel {
    int joint = 0;
    std::vector<float> translation_times;
    std::vector<glm::vec3> translations;
    std::vector<float> rotation_times;
    std::vector<glm::quat> rotations;
    std::vector<float> scale_times;
    std::vector<glm::vec3> scales;
};

// How a character moves over the ground ("root motion"): a step forward and a turn, in the
// model's own space, from where it stood and where it faced. A game moves the character by it:
//     position += character_rotation * motion.translation;
//     character_rotation = character_rotation * motion.rotation;
struct RootMotion {
    glm::vec3 translation{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
};

// A clip's root motion given as keys (by a tool that has it apart from the joints): times in
// seconds, and where the character is and how it is turned at each, in the model's space.
// Translations and rotations share the times; either may be left empty (no step, no turn).
struct RootMotionKeys {
    std::vector<float> times;
    std::vector<glm::vec3> translations;
    std::vector<glm::quat> rotations;
};

struct AnimationClip {
    std::string name;
    float duration_seconds = 0.0f;
    std::vector<AnimationChannel> channels;
    // Root motion of its own; when empty, BuildAnimationSet takes it from a joint if asked to
    // (RootMotionSettings), else the clip has none (it plays in place).
    RootMotionKeys root_motion;
};

// A pose is one JointTransform per joint of a skeleton, each relative to the joint's parent.

// The pose in which no animation plays.
std::vector<JointTransform> GetRestPose(const Skeleton& skeleton);

// Turns a pose into the matrices the renderer bends a skinned mesh with: for every joint,
// the matrix that takes a vertex from where it was modeled to where the posed joint puts it.
// `pose` must have one entry per joint. Pass the result to Renderer::DrawSkinnedMesh.
std::vector<glm::mat4> ComputeJointMatrices(const Skeleton& skeleton, const std::vector<JointTransform>& pose);

struct RootMotionSettings;  // poligon/animation/animation_build.h

// A skeleton and its clips prepared for playing, shared by every character that uses the
// model. It comes from a cooked model (LoadedModel::animations, read from an archive by
// LoadArchive) or is built from clips by BuildAnimationSet (poligon/animation/animation_build.h,
// a tool-side library). Playing is done by the ozz-animation library; this class and
// AnimationPlayer are all of it that shows.
class AnimationSet {
public:
    ~AnimationSet();
    AnimationSet(const AnimationSet&) = delete;
    AnimationSet& operator=(const AnimationSet&) = delete;

    int GetJointCount() const;
    int GetClipCount() const;
    const char* GetClipName(int clip) const;
    float GetClipDuration(int clip) const;
    // Whether the clip carries root motion, and how far it moves the character from its start
    // to its end (identity without root motion).
    bool HasRootMotion(int clip) const;
    RootMotion GetClipRootMotion(int clip) const;
    // Index of the clip with this name, or -1.
    int FindClip(const char* name) const;

    // The skeleton and every clip, built, in ozz-animation's own archive format (its file
    // format for built skeletons and animations). The asset cooker stores this, so that a
    // game loads clips ready to play instead of building them (LoadArchive).
    std::vector<std::uint8_t> SaveArchive() const;
    // A set from SaveArchive's bytes, without building anything. `skeleton` must be the one
    // the archive was made from (the same joints in the same order); it gives the bind
    // matrices. nullptr and `error` when the bytes are not such an archive or do not fit.
    static std::unique_ptr<AnimationSet> LoadArchive(const Skeleton& skeleton, const std::vector<std::uint8_t>& archive,
                                                     std::string& error);

private:
    AnimationSet();
    friend class AnimationPlayer;
    friend std::unique_ptr<AnimationSet> BuildAnimationSet(const Skeleton& skeleton, const std::vector<AnimationClip>& clips,
                                                           const RootMotionSettings* root_motion);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Everything an AnimationPlayer remembers, as plain values, so that a game can keep it in its
// state (an ECS component: the state dump and hash then cover it) and put it back
// (AnimationPlayer::SetState): a player given the same state plays on exactly as the one it was
// taken from. `clip` is the clip the last Play started (-1: none), `fading_clip` the one fading
// out (-1: none); fade_elapsed of fade_seconds of the fade are done.
struct AnimationPlayerState {
    int clip = -1;
    float time = 0.0f;
    float speed = 1.0f;
    bool loop = true;
    int fading_clip = -1;
    float fading_time = 0.0f;
    float fading_speed = 1.0f;
    bool fading_loop = true;
    float fade_seconds = 0.0f;
    float fade_elapsed = 0.0f;
};

// The most layers an AnimationPlayer plays at once, layer 0 (the whole body, Play) included.
constexpr int kMaxAnimationLayers = 8;

// How a layer above layer 0 joins the pose below it (AnimationPlayer::AddLayer).
enum class AnimationLayerBlend {
    // Its clip takes the place of what is below, joint by joint by the layer's joint weights:
    // an upper body holding a rifle over legs that walk.
    Override,
    // Its clip's movement from the clip's first moment is added to the pose below, times the
    // layer's weight and joint weights: a recoil, breathing, a sway.
    Additive,
};

// One layer above layer 0, as plain values (fields as in AnimationPlayerState), and its weight.
struct AnimationLayerState {
    int clip = -1;
    float time = 0.0f;
    float speed = 1.0f;
    bool loop = true;
    int fading_clip = -1;
    float fading_time = 0.0f;
    float fading_speed = 1.0f;
    bool fading_loop = true;
    float fade_seconds = 0.0f;
    float fade_elapsed = 0.0f;
    float weight = 1.0f;
};

// The layers above layer 0 (AnimationPlayer::GetLayersState), to keep beside
// AnimationPlayerState in a game's state: layers[i] is layer i + 1; `count` of them are in use.
struct AnimationLayersState {
    int count = 0;
    AnimationLayerState layers[kMaxAnimationLayers - 1];
};

// Joint weights for a layer (AnimationPlayer::AddLayer): `weight` for `joint` and every joint
// under it, 0 for the rest. Masks can be added or scaled joint by joint.
std::vector<float> MakeJointMask(const Skeleton& skeleton, int joint, float weight = 1.0f);

// Plays the clips of an AnimationSet for one character: keeps the time, fades from one
// clip into the next, and gives the joint matrices for the current moment.
//
// Layers: layer 0 plays over the whole body (Play). AddLayer adds layers above it, each with
// its own clip, time and fade, a weight, and a weight per joint, mixed in order: legs walking
// on layer 0, the upper body aiming on layer 1 with a mask from the spine up, a recoil added on
// layer 2. Root motion comes from layer 0 only.
//
//     const int upper = player.AddLayer(poligon::AnimationLayerBlend::Override,
//                                       poligon::MakeJointMask(skeleton, skeleton.FindJoint("Spine")));
//     player.Play(walk);
//     player.PlayOnLayer(upper, aim);
//
// Time only moves in Update, by the amount given, so a run with a fixed time step plays
// the same every time. The AnimationSet must outlive the player.
//
//     const poligon::AnimationSet& animations = *loaded_model->animations;  // a cooked model
//     poligon::AnimationPlayer player(animations);
//     player.Play(animations.FindClip("Walk"));
//     // every tick:
//     player.Update(tick.delta_seconds);
//     // every frame:
//     poligon::DrawModel(renderer, render_model, transform, player.GetJointMatrices());
class AnimationPlayer {
public:
    explicit AnimationPlayer(const AnimationSet& set);
    ~AnimationPlayer();
    AnimationPlayer(const AnimationPlayer&) = delete;
    AnimationPlayer& operator=(const AnimationPlayer&) = delete;

    // Starts `clip` from its beginning. What was playing fades out over `fade_seconds`
    // while the new clip fades in (0 switches at once). A looping clip starts over when
    // it ends; a clip that does not loop stops on its last moment.
    void Play(int clip, float fade_seconds = 0.25f, bool loop = true);
    // 1 = as recorded, 2 = twice as fast, 0 = frozen. Applies to the clip that Play started last.
    void SetSpeed(float speed);
    // Moves time forward. Call once per tick with the tick's length. Returns how the clips
    // moved the character over that time (their root motion; while one clip fades into the
    // next, both, mixed by their weights; across the end of a looping clip, its whole
    // movement once more). Identity for clips without root motion.
    RootMotion Update(float delta_seconds);

    // The clip started by the last Play, -1 before the first one.
    int GetClip() const;
    // Seconds into that clip.
    float GetTime() const;
    // True when a clip that does not loop has reached its end.
    bool IsFinished() const;

    // The player's state, and putting one back (clips must exist in the set).
    AnimationPlayerState GetState() const;
    void SetState(const AnimationPlayerState& state);

    // Adds a layer above the others and returns its index (1, 2, ...; at most
    // kMaxAnimationLayers - 1 of them). `joint_weights`: one per joint, 0 to 1 (MakeJointMask);
    // empty = every joint fully. A new layer plays nothing until PlayOnLayer. Layers are part of
    // the player's setup: add them before GetLayersState and SetLayersState.
    int AddLayer(AnimationLayerBlend blend, std::vector<float> joint_weights = {});
    void SetLayerJointWeights(int layer, std::vector<float> joint_weights);
    // The layer's share, 0 to 1, times its joint weights (1 by default).
    void SetLayerWeight(int layer, float weight);
    // As Play, on one layer (0 is Play itself). On a layer that played nothing, the clip fades
    // in over the pose below.
    void PlayOnLayer(int layer, int clip, float fade_seconds = 0.25f, bool loop = true);
    // Fades a layer above 0 out until it plays nothing.
    void StopLayer(int layer, float fade_seconds = 0.25f);
    void SetLayerSpeed(int layer, float speed);
    int GetLayerClip(int layer) const;
    float GetLayerTime(int layer) const;
    bool IsLayerFinished(int layer) const;
    int GetLayerCount() const;  // 1 + the layers added
    // The layers above 0 as values, and putting them back (the same number of layers).
    AnimationLayersState GetLayersState() const;
    void SetLayersState(const AnimationLayersState& state);

    // One matrix per joint for the current moment, for Renderer::DrawSkinnedMesh and
    // DrawModel. Before the first Play: the rest pose.
    const std::vector<glm::mat4>& GetJointMatrices();
    // Where each joint is at the current moment in the model's own space (without its inverse bind
    // matrix): for hanging something on a joint (a weapon on a hand: model place * this) or
    // putting the camera at a joint, whatever bind pose the file gave it.
    const std::vector<glm::mat4>& GetJointModelMatrices();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon
