#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "poligon/animation/animation.h"
#include "poligon/core/image.h"
#include "poligon/core/math.h"
#include "poligon/render/renderer.h"

namespace poligon {

// A 3D model loaded from a file, held in ordinary memory. Loading needs no graphics card,
// so models can be inspected and tested without one; UploadModel hands the data to a Renderer.
//
// Files are read with the Assimp library, which understands glTF/GLB, FBX, OBJ, DAE and about
// forty other formats. Whatever the file used, the loaded data follows Poligon's conventions:
// right-handed, +Y up, counter-clockwise front faces, texture coordinate (0, 0) at the top-left.
// A file's skeleton and animation clips are loaded too (see poligon/animation/animation.h).

struct ModelMaterial {
    std::string name;
    Color base_color;  // linear
    // See Material in renderer.h. Set from the file's alpha mode: "mask" gives the file's
    // cutoff, "blend" gives `blend` (and a cutoff of 0).
    float alpha_cutoff = 0.0f;
    // See-through by alpha (BlendMode::Blend): the file's alpha mode "blend". The alpha is
    // base_color's times the base color texture's. The asset list's blend_as_cutout turns this
    // into a cut-out at 0.5, for leaves that files mark as "blend".
    bool blend = false;
    bool double_sided = false;
    // See Material in renderer.h. Not part of model files; set by code (grass made by code).
    bool back_faces_keep_normal = false;
    bool casts_ambient_occlusion = true;
    float normal_up = 0.0f;
    // The base color texture, already decoded. Empty (width 0) when the material has none
    // or when the image could not be loaded (the reason is then in Model::warnings).
    Image base_color_texture;

    // The rest of the glTF material; see Material in renderer.h. Images are empty when absent.
    float metallic = 0.0f;
    float roughness = 0.8f;
    Image normal_texture;
    Image orm_texture;  // red: occlusion (if occlusion_in_orm), green: roughness, blue: metallic
    bool occlusion_in_orm = false;
    // Occlusion in an image of its own (glTF occlusionTexture when it is not the ORM image,
    // or is read with the second texture coordinates): red channel, read with the texture
    // coordinates `occlusion_uv_set` (0 or 1, see Material in renderer.h).
    Image occlusion_texture;
    int occlusion_uv_set = 0;
    // How much of the occlusion also darkens direct light (see Material::occlusion_direct).
    // Not read from model files (Assimp leaves glTF material extras out); set by the asset
    // list's `occlusion_direct` or by code.
    float occlusion_direct = 0.0f;
    // A material shader (docs/en/shaders.md), set by the asset list's material blocks: its
    // name (a `shader` asset of the list), its parameters as the 32-bit words the shader reads,
    // and its textures by name, each an index into the cooked model's textures. Empty: the
    // standard material.
    std::string shader;
    struct ShaderParameterValue {
        std::string name;
        std::vector<std::uint32_t> words;
    };
    std::vector<ShaderParameterValue> shader_parameters;
    struct ShaderTextureValue {
        std::string name;
        std::int32_t texture = -1;
    };
    std::vector<ShaderTextureValue> shader_textures;
    // Light the surface gives off (glTF emissiveFactor, KHR_materials_emissive_strength and
    // emissiveTexture; the emissive color of other formats). Black when the file has none.
    Color emissive{0.0f, 0.0f, 0.0f, 1.0f};
    float emissive_strength = 1.0f;
    Image emissive_texture;
};

// One piece of geometry with a single material. Vertices are in the mesh's own space.
struct ModelMesh {
    std::string name;
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    int material_index = 0;
    // For a mesh that bends with the model's skeleton: one entry per vertex, saying which
    // joints it follows. Empty for a rigid mesh.
    std::vector<SkinVertex> skin;
    // The extra vertex stream (MeshVertexExtra), from glTF COLOR_0, TANGENT, TEXCOORD_2 and
    // TEXCOORD_3 when the file has any of them. Only meshes whose material's shader reads it
    // (MATERIAL_VERTEX_EXTRA) keep it through cooking and get it on the graphics card.
    std::vector<MeshVertexExtra> extra;
};

// Says "draw this mesh here". A model file is a tree of named nodes with transforms; the tree
// is flattened on load, so each instance carries its final transform within the model.
struct ModelInstance {
    std::string node_name;
    int mesh_index = 0;
    glm::mat4 transform;
};

struct Model {
    std::vector<ModelMesh> meshes;
    std::vector<ModelMaterial> materials;
    std::vector<ModelInstance> instances;
    // Joints of the file's skeleton, and its animation clips. Empty when the file has no
    // skinned mesh. Joints are the bones plus every node above them in the file's tree.
    Skeleton skeleton;
    std::vector<AnimationClip> animations;

    // Axis-aligned box around all instances, in model space (skinned meshes in their rest pose).
    glm::vec3 bounds_min;
    glm::vec3 bounds_max;
    // Things that loaded but not fully, for example a missing texture file.
    std::vector<std::string> warnings;
    // The image files the materials' textures were read from, as opened, each once (images
    // inside the model file are not listed). The asset cooker recooks a model when one changes.
    std::vector<std::string> image_files;

    std::int64_t GetTriangleCount() const;
    std::int64_t GetVertexCount() const;
};

// The vertex of a skinned model nearest to a point, among the vertices that follow `joint` the
// most (a shot's hit on a bone shape, PhysicsWorld::CastRay, made exact on the skin). `point` is
// in the model's own space after the pose (the world position taken back through the model's
// place); `joint_matrices` are the pose's (AnimationPlayer::GetJointMatrices). Works on the
// model's vertices on the processor (LoadedModel::model keeps them).
struct NearestSkinVertex {
    bool found = false;
    int mesh = -1;
    int vertex = -1;
    glm::vec3 position{0.0f};  // where the pose puts it, in the model's own space
    float distance = 0.0f;
};
NearestSkinVertex FindNearestSkinVertex(const Model& model, const std::vector<glm::mat4>& joint_matrices, int joint,
                                        const glm::vec3& point);


// A model on the graphics card, ready to draw.
struct RenderModel {
    std::vector<MeshHandle> meshes;       // parallel to Model::meshes
    std::vector<Material> materials;      // parallel to Model::materials
    std::vector<int> mesh_material_index; // parallel to Model::meshes
    std::vector<char> mesh_is_skinned;    // parallel to Model::meshes, 1 = bends with the skeleton
    std::vector<ModelInstance> instances;
    // Joint matrices of the rest pose, used when a skinned model is drawn without a pose.
    std::vector<glm::mat4> rest_joint_matrices;
};

// Copies meshes and textures to the graphics card. Call outside BeginFrame/EndFrame.
RenderModel UploadModel(Renderer& renderer, const Model& model);

// Frees the model's meshes and textures on the graphics card and empties `model`.
void DestroyRenderModel(Renderer& renderer, RenderModel& model);

// Bakes an impostor of a model on the graphics card (Renderer::BakeImpostor) with its
// materials as `render` has them, so a cooked model's material shaders, parameters and
// textures bake as they draw. Skinned meshes are left out. The model's lowest point is moved
// to height 0 and, unless `keep_origin`, the middle of its foot to the origin sideways (a
// generated tree keeps its trunk at the origin: keep_origin). Outside BeginFrame/EndFrame.
// False and `error` when the model has no mesh that stands still.
bool BakeModelImpostor(Renderer& renderer, const Model& model, const RenderModel& render, int frames_per_side, int frame_size,
                       bool keep_origin, Impostor& impostor, std::string& error);

// Draws every instance of the model. `transform` places the whole model in the world.
// A skinned model is drawn in its rest pose. `object_id` as in Renderer::DrawMesh: nonzero
// for a model that moves, so that temporal anti-aliasing follows it.
void DrawModel(Renderer& renderer, const RenderModel& model, const Transform& transform, std::uint64_t object_id = 0);
// Draws a skinned model in a pose: `joint_matrices` from ComputeJointMatrices, one per joint
// of Model::skeleton. Rigid meshes of the model are drawn as usual.
void DrawModel(Renderer& renderer, const RenderModel& model, const Transform& transform,
               const std::vector<glm::mat4>& joint_matrices, std::uint64_t object_id = 0);
// The same with other materials than the model's own: as many, in the same order.
void DrawModel(Renderer& renderer, const RenderModel& model, const std::vector<Material>& materials, const Transform& transform,
               const std::vector<glm::mat4>& joint_matrices, std::uint64_t object_id = 0);

} // namespace poligon
