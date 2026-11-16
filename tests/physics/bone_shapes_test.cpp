// Checks bone shapes (PhysicsWorld::AddBoneShapes, SetBoneShapesPose, CastRay with a RayFilter)
// on a skinned model with two joints, a body and an arm on it, that plays a clip moving the arm
// a meter sideways:
// - a ray down onto where the arm is at the clip's start hits the arm's capsule, joint 1, and the
//   same ray at the clip's end, the arm gone, hits the body's, joint 0;
// - the ray without a filter, and with the character left out, hits no bone shape;
// - shapes follow the model's place (origin and local turn);
// - two worlds fed the same calls give the same hits and state hash to the bit;
// - FindNearestSkinVertex gives the arm's vertex nearest the hit, where the pose puts it.
// Usage: bone_shapes_test
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "poligon/animation/animation.h"
#include "poligon/animation/animation_build.h"
#include "poligon/assets/model.h"
#include "poligon/physics/physics.h"
#include "test_support.h"

namespace {

poligon::Skeleton MakeSkeleton() {
    poligon::Skeleton skeleton;
    skeleton.joints.resize(2);
    skeleton.joints[0].name = "body";
    skeleton.joints[1].name = "arm";
    skeleton.joints[1].parent = 0;
    skeleton.joints[1].rest.translation = {0.0f, 1.0f, 0.0f};
    skeleton.joints[1].inverse_bind = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.0f, 0.0f));
    return skeleton;
}

struct Character {
    std::unique_ptr<poligon::AnimationSet> set;
    std::unique_ptr<poligon::AnimationPlayer> player;
};

Character MakeCharacter(const poligon::Skeleton& skeleton) {
    poligon::AnimationClip swing;
    swing.name = "swing";
    swing.duration_seconds = 1.0f;
    swing.channels.resize(1);
    swing.channels[0].joint = 1;
    swing.channels[0].translation_times = {0.0f, 1.0f};
    swing.channels[0].translations = {{0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}};
    Character character;
    character.set = poligon::BuildAnimationSet(skeleton, {swing});
    character.player = std::make_unique<poligon::AnimationPlayer>(*character.set);
    character.player->Play(0, 0.0f, false);
    return character;
}

// Body: a capsule from the feet to 0.8 m; arm: one from 1 m to 1.6 m (the model's own space).
std::vector<poligon::BoneShape> MakeShapes() {
    return {poligon::MakeBoneCapsule(0, {0.0f, 0.0f, 0.0f}, {0.0f, 0.8f, 0.0f}, 0.15f),
            poligon::MakeBoneCapsule(1, {0.0f, 1.0f, 0.0f}, {0.0f, 1.6f, 0.0f}, 0.15f)};
}

const glm::dvec3 kPlace{100.0, 0.0, 50.0};

} // namespace

int main() {
    using test::Expect;
    const poligon::Skeleton skeleton = MakeSkeleton();
    const std::vector<poligon::BoneShape> shapes = MakeShapes();

    std::uint64_t hashes[2] = {0, 0};
    poligon::RayHit late_hits[2];
    for (int run = 0; run < 2; ++run) {
        poligon::PhysicsWorld world;
        Character character = MakeCharacter(skeleton);
        const poligon::BoneShapesHandle bones = world.AddBoneShapes(shapes.data(), static_cast<int>(shapes.size()), 2);
        const glm::mat4 local(1.0f);
        world.SetBoneShapesPose(bones, kPlace, local, character.player->GetJointMatrices().data(), 2);
        poligon::RayFilter filter;
        const glm::dvec3 above = kPlace + glm::dvec3(0.0, 3.0, 0.0);
        const glm::vec3 down(0.0f, -1.0f, 0.0f);
        const poligon::RayHit early = world.CastRay(above, down, 10.0f, filter);
        if (run == 0) {
            std::printf("  at the start: hit %d, joint %d, shape %d, at height %.3f\n", early.hit ? 1 : 0, early.joint, early.bone_shape,
                        early.position.y);
            Expect(early.hit && early.joint == 1 && early.bone_shape == 1 && early.bone_shapes.id == bones.id && early.body.id == 0 &&
                       std::fabs(early.position.y - 1.75) < 0.01,
                   "at the clip's start the ray hits the top of the arm's capsule, joint 1");
        }
        for (int tick = 0; tick < 60; ++tick) {
            character.player->Update(1.0f / 60.0f);
            world.SetBoneShapesPose(bones, kPlace, local, character.player->GetJointMatrices().data(), 2);
            world.Step(1.0f / 60.0f);
        }
        late_hits[run] = world.CastRay(above, down, 10.0f, filter);
        hashes[run] = world.HashState();
        if (run == 0) {
            const poligon::RayHit& late = late_hits[0];
            std::printf("  at the end: hit %d, joint %d, at height %.3f\n", late.hit ? 1 : 0, late.joint, late.position.y);
            Expect(late.hit && late.joint == 0, "the arm moved away: the same ray hits the body");
            const poligon::RayHit beside = world.CastRay(above + glm::dvec3(1.0, 0.0, 0.0), down, 10.0f, filter);
            Expect(beside.hit && beside.joint == 1 && std::fabs(beside.position.y - 1.75) < 0.01,
                   "a meter to the side, where the arm went, the ray hits the arm's top");
            Expect(!world.CastRay(above, down, 10.0f).hit, "a ray without a filter hits no bone shape");
            poligon::RayFilter not_mine;
            not_mine.ignore_bone_shapes = bones;
            Expect(!world.CastRay(above, down, 10.0f, not_mine).hit, "a ray leaving the character out hits nothing of it");
            poligon::RayFilter no_bones;
            no_bones.hit_bone_shapes = false;
            Expect(!world.CastRay(above, down, 10.0f, no_bones).hit, "hit_bone_shapes false leaves them out");

            // The skin: one vertex on the arm's front and one on the body, both modeled in the
            // bind pose; the arm's comes out where the pose took it.
            poligon::Model model;
            model.skeleton = skeleton;
            poligon::ModelMesh mesh;
            mesh.vertices.resize(3);
            mesh.vertices[0].position = {0.0f, 1.3f, 0.15f};
            mesh.vertices[1].position = {0.0f, 1.6f, 0.0f};
            mesh.vertices[2].position = {0.0f, 0.5f, 0.15f};
            mesh.skin.resize(3);
            mesh.skin[0].joints[0] = 1;
            mesh.skin[0].weights[0] = 1.0f;
            mesh.skin[1].joints[0] = 1;
            mesh.skin[1].weights[0] = 1.0f;
            mesh.skin[2].joints[0] = 0;
            mesh.skin[2].weights[0] = 1.0f;
            model.meshes.push_back(mesh);
            const glm::vec3 hit_in_model = glm::vec3(beside.position - kPlace);
            const poligon::NearestSkinVertex nearest =
                poligon::FindNearestSkinVertex(model, character.player->GetJointMatrices(), beside.joint, hit_in_model);
            std::printf("  nearest skin vertex: %d at (%.3f %.3f %.3f)\n", nearest.vertex, nearest.position.x, nearest.position.y,
                        nearest.position.z);
            Expect(nearest.found && nearest.vertex == 1 && glm::length(nearest.position - glm::vec3(1.0f, 1.6f, 0.0f)) < 0.01f,
                   "the arm's vertex nearest the hit, where the pose puts it");

            // Turned a quarter about y, the arm's sideways move goes along -z.
            const glm::mat4 turned = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            world.SetBoneShapesPose(bones, kPlace, turned, character.player->GetJointMatrices().data(), 2);
            const poligon::RayHit turned_hit = world.CastRay(above + glm::dvec3(0.0, 0.0, -1.0), down, 10.0f, filter);
            Expect(turned_hit.hit && turned_hit.joint == 1, "the shapes follow the model's turn");
            world.RemoveBoneShapes(bones);
            Expect(!world.CastRay(above + glm::dvec3(0.0, 0.0, -1.0), down, 10.0f, filter).hit, "removed shapes are hit no more");
        }
    }
    Expect(hashes[0] == hashes[1] && late_hits[0].position == late_hits[1].position && late_hits[0].joint == late_hits[1].joint,
           "two worlds fed the same calls agree to the bit");
    return test::ExitCode();
}
