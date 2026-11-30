// Model data on the graphics card: uploading, drawing and freeing it (poligon/assets/model.h).
#include "poligon/assets/model.h"

#include "poligon/core/fatal_error.h"

namespace poligon {

bool BakeModelImpostor(Renderer& renderer, const Model& model, const RenderModel& render, int frames_per_side, int frame_size,
                       bool keep_origin, Impostor& impostor, std::string& error) {
    // The foot of the model at the origin, as plants are placed.
    glm::vec3 low(1.0e30f);
    glm::vec3 high(-1.0e30f);
    for (const ModelInstance& instance : model.instances) {
        for (const MeshVertex& vertex : model.meshes[static_cast<size_t>(instance.mesh_index)].vertices) {
            const glm::vec3 position = glm::vec3(instance.transform * glm::vec4(vertex.position, 1.0f));
            low = glm::min(low, position);
            high = glm::max(high, position);
        }
    }
    const glm::mat4 to_foot = glm::translate(
        glm::mat4(1.0f), {keep_origin ? 0.0f : -(low.x + high.x) * 0.5f, -low.y, keep_origin ? 0.0f : -(low.z + high.z) * 0.5f});
    std::vector<ImpostorPart> parts;
    for (const ModelInstance& instance : model.instances) {
        const size_t mesh_index = static_cast<size_t>(instance.mesh_index);
        if (render.mesh_is_skinned[mesh_index]) {
            continue;  // impostors are for things that stand still
        }
        ImpostorPart part;
        part.mesh = render.meshes[mesh_index];
        part.material = render.materials[static_cast<size_t>(render.mesh_material_index[mesh_index])];
        part.transform = to_foot * instance.transform;
        parts.push_back(part);
    }
    if (parts.empty()) {
        error = "the model has no meshes that stand still";
        return false;
    }
    renderer.BakeImpostor(parts.data(), static_cast<int>(parts.size()), frames_per_side, frame_size, impostor);
    return true;
}

std::int64_t Model::GetTriangleCount() const {
    std::int64_t count = 0;
    for (const ModelInstance& instance : instances) {
        count += static_cast<std::int64_t>(meshes[static_cast<size_t>(instance.mesh_index)].indices.size() / 3);
    }
    return count;
}

std::int64_t Model::GetVertexCount() const {
    std::int64_t count = 0;
    for (const ModelMesh& mesh : meshes) {
        count += static_cast<std::int64_t>(mesh.vertices.size());
    }
    return count;
}

NearestSkinVertex FindNearestSkinVertex(const Model& model, const std::vector<glm::mat4>& joint_matrices, int joint,
                                        const glm::vec3& point) {
    NearestSkinVertex nearest;
    for (std::size_t m = 0; m < model.meshes.size(); ++m) {
        const ModelMesh& mesh = model.meshes[m];
        if (mesh.skin.size() != mesh.vertices.size()) {
            continue;
        }
        for (std::size_t v = 0; v < mesh.vertices.size(); ++v) {
            const SkinVertex& skin = mesh.skin[v];
            // Only vertices whose strongest joint is this one.
            int strongest = 0;
            for (int k = 1; k < 4; ++k) {
                strongest = skin.weights[k] > skin.weights[strongest] ? k : strongest;
            }
            if (skin.joints[strongest] != joint || skin.weights[strongest] <= 0.0f) {
                continue;
            }
            // Bent as the renderer bends it: the weighted joint matrices.
            glm::vec3 posed(0.0f);
            for (int k = 0; k < 4; ++k) {
                if (skin.weights[k] > 0.0f && skin.joints[k] < joint_matrices.size()) {
                    posed += skin.weights[k] * glm::vec3(joint_matrices[skin.joints[k]] * glm::vec4(mesh.vertices[v].position, 1.0f));
                }
            }
            const float distance = glm::length(posed - point);
            if (!nearest.found || distance < nearest.distance) {
                nearest.found = true;
                nearest.mesh = static_cast<int>(m);
                nearest.vertex = static_cast<int>(v);
                nearest.position = posed;
                nearest.distance = distance;
            }
        }
    }
    return nearest;
}

RenderModel UploadModel(Renderer& renderer, const Model& model) {
    RenderModel result;
    for (const ModelMaterial& source : model.materials) {
        Material material;
        material.color = source.base_color;
        material.alpha_cutoff = source.alpha_cutoff;
        material.blend = source.blend ? BlendMode::Blend : BlendMode::Opaque;
        material.double_sided = source.double_sided;
        material.back_faces_keep_normal = source.back_faces_keep_normal;
        material.casts_ambient_occlusion = source.casts_ambient_occlusion;
        material.normal_up = source.normal_up;
        material.metallic = source.metallic;
        material.roughness = source.roughness;
        material.occlusion_in_orm = source.occlusion_in_orm;
        material.emissive = source.emissive;
        material.emissive_strength = source.emissive_strength;
        if (source.base_color_texture.width > 0) {
            TextureOptions color_options;
            color_options.coverage_cutoff = material.alpha_cutoff;
            material.texture = renderer.CreateTexture(source.base_color_texture, color_options);
        }
        // Normal maps and roughness/metallic images hold data, not colors.
        TextureOptions data_options;
        data_options.is_color = false;
        if (source.normal_texture.width > 0) {
            material.normal_texture = renderer.CreateTexture(source.normal_texture, data_options);
        }
        if (source.orm_texture.width > 0) {
            material.orm_texture = renderer.CreateTexture(source.orm_texture, data_options);
        }
        if (source.occlusion_texture.width > 0) {
            material.occlusion_texture = renderer.CreateTexture(source.occlusion_texture, data_options);
        }
        material.occlusion_uv_set = source.occlusion_uv_set;
        material.occlusion_direct = source.occlusion_direct;
        if (source.emissive_texture.width > 0) {
            material.emissive_texture = renderer.CreateTexture(source.emissive_texture);
        }
        result.materials.push_back(material);
    }
    for (const ModelMesh& mesh : model.meshes) {
        // The extra vertex stream only for a material whose shader reads it (the cooker keeps it
        // only there; a model read from its file keeps it for any material).
        const bool extra = !mesh.extra.empty() && !model.materials[static_cast<size_t>(mesh.material_index)].shader.empty();
        const int vertex_count = static_cast<int>(mesh.vertices.size());
        const int index_count = static_cast<int>(mesh.indices.size());
        if (mesh.skin.empty()) {
            result.meshes.push_back(extra ? renderer.CreateMesh(mesh.vertices.data(), mesh.extra.data(), vertex_count, mesh.indices.data(),
                                                                index_count)
                                          : renderer.CreateMesh(mesh.vertices.data(), vertex_count, mesh.indices.data(), index_count));
        } else {
            result.meshes.push_back(extra ? renderer.CreateSkinnedMesh(mesh.vertices.data(), mesh.skin.data(), mesh.extra.data(), vertex_count,
                                                                       mesh.indices.data(), index_count)
                                          : renderer.CreateSkinnedMesh(mesh.vertices.data(), mesh.skin.data(), vertex_count,
                                                                       mesh.indices.data(), index_count));
        }
        result.mesh_material_index.push_back(mesh.material_index);
        result.mesh_is_skinned.push_back(mesh.skin.empty() ? 0 : 1);
    }
    result.instances = model.instances;
    result.rest_joint_matrices = ComputeJointMatrices(model.skeleton, GetRestPose(model.skeleton));
    return result;
}

void DestroyRenderModel(Renderer& renderer, RenderModel& model) {
    for (const MeshHandle mesh : model.meshes) {
        renderer.DestroyMesh(mesh);
    }
    for (const Material& material : model.materials) {
        for (const TextureHandle texture : {material.texture, material.normal_texture, material.orm_texture, material.emissive_texture, material.occlusion_texture}) {
            if (texture.id != 0) {
                renderer.DestroyTexture(texture);
            }
        }
    }
    model = RenderModel{};
}

void DrawModel(Renderer& renderer, const RenderModel& model, const Transform& transform, std::uint64_t object_id) {
    DrawModel(renderer, model, transform, model.rest_joint_matrices, object_id);
}

void DrawModel(Renderer& renderer, const RenderModel& model, const Transform& transform,
               const std::vector<glm::mat4>& joint_matrices, std::uint64_t object_id) {
    DrawModel(renderer, model, model.materials, transform, joint_matrices, object_id);
}

void DrawModel(Renderer& renderer, const RenderModel& model, const std::vector<Material>& materials, const Transform& transform,
               const std::vector<glm::mat4>& joint_matrices, std::uint64_t object_id) {
    if (materials.size() != model.materials.size()) {
        FatalError("DrawModel: there must be as many materials as the model has");
    }
    // The model's own placement (rotation and scale) with its nodes inside it, as a float
    // matrix relative to the model's world position.
    const glm::mat4 placement = transform.GetLocalMatrix();
    for (const ModelInstance& instance : model.instances) {
        const size_t mesh_index = static_cast<size_t>(instance.mesh_index);
        const Material& material = materials[static_cast<size_t>(model.mesh_material_index[mesh_index])];
        if (model.mesh_is_skinned[mesh_index] != 0) {
            if (joint_matrices.size() != model.rest_joint_matrices.size()) {
                FatalError("DrawModel: the pose must have one matrix per joint of the model's skeleton");
            }
            // The joints place a skinned mesh; the node it hangs on in the file does not.
            renderer.DrawSkinnedMesh(model.meshes[mesh_index], transform, material, joint_matrices.data(),
                                     static_cast<int>(joint_matrices.size()), object_id);
        } else {
            renderer.DrawMesh(model.meshes[mesh_index], transform.position, placement * instance.transform, material, object_id);
        }
    }
}

} // namespace poligon
