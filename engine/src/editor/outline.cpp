// The outline of what is selected.
#include "outline.h"

#include <functional>

#include "poligon/assets/assets.h"
#include "poligon/core/fatal_error.h"
#include "poligon_editor_shaders/outline_mask_package.h"
#include "poligon_editor_shaders/outline_package.h"

namespace poligon {

Outline::Outline(Renderer& renderer) : renderer_(renderer), mask_package_(std::make_unique<ShaderPackage>()), outline_package_(std::make_unique<ShaderPackage>()) {
    std::string error;
    RenderPassDesc mask;
    mask.point = RenderPassPoint::AfterToneMapping;  // after TAA: not tested against the scene's depth
    mask.shader = mask_package_.get();
    mask.targets = {{"mask", RenderPassFormat::Rgba8, 1.0f, false, true}};
    mask.outputs = {{"mask", RenderPassBlend::Replace}};
    mask.double_sided = true;
    RenderPassDesc outline;
    outline.point = RenderPassPoint::AfterToneMapping;
    outline.shader = outline_package_.get();
    outline.outputs = {{"scene", RenderPassBlend::Alpha}};
    const bool made = ParseShaderPackage(kOutlineMaskPackage, sizeof(kOutlineMaskPackage), *mask_package_, error) &&
                      ParseShaderPackage(kOutlinePackage, sizeof(kOutlinePackage), *outline_package_, error) &&
                      (mask_ = renderer.CreateRenderPass(mask, error)).id != 0 && (outline_ = renderer.CreateRenderPass(outline, error)).id != 0;
    if (!made) {
        FatalError(("the editor's outline: " + error).c_str());
    }
    cube_ = renderer.CreateCubeMesh();
    plane_ = renderer.CreatePlaneMesh();
    sphere_ = renderer.CreateSphereMesh();
}

void Outline::Prepare(RenderTargetHandle target) {
    mask_texture_ = renderer_.GetRenderPassTexture(mask_, "mask", target);
}

void Outline::DrawMesh(MeshHandle mesh, const WorldTransform& place, const glm::mat4& local) {
    const glm::mat4 transform = glm::mat4_cast(place.rotation) * glm::scale(glm::mat4(1.0f), place.scale) * local;
    RenderPassCall call(mask_);
    call.mesh = mesh;
    call.origin = place.position;
    call.transforms = &transform;
    call.instance_count = 1;
    renderer_.DrawRenderPass(call);
}

void Outline::Draw(EditorDocument& document) {
    bool any = false;
    const std::function<void(flecs::entity)> draw = [&](flecs::entity entity) {
        const WorldTransform place = document.GetWorldTransform(entity);
        const LoadedModel* model = entity.has<ModelRenderer>() ? document.GetScene().GetModel(entity) : nullptr;
        if (model != nullptr) {
            for (const ModelInstance& instance : model->render.instances) {
                DrawMesh(model->render.meshes[static_cast<size_t>(instance.mesh_index)], place, instance.transform);
                any = true;
            }
        } else if (const ShapeRenderer* shape = entity.try_get<ShapeRenderer>()) {
            DrawMesh(shape->shape == BasicShape::Cube ? cube_ : shape->shape == BasicShape::Plane ? plane_ : sphere_, place, glm::mat4(1.0f));
            any = true;
        }
        // Also what its prefab made.
        entity.children([&](flecs::entity child) {
            if (child.has<SceneEntity>() || child.has<FromPrefab>()) {
                draw(child);
            }
        });
    };
    for (const flecs::entity entity : document.GetSelectedEntities()) {
        draw(entity);
    }
    const int object = document.GetSelection().object;
    if (object >= 0 && document.GetScene().GetServices().assets != nullptr) {
        const Transform at = document.GetObjectTransform(object);
        const LoadedModel* model = document.GetScene().GetServices().assets->FindModel(document.GetLevel().objects[static_cast<size_t>(object)].asset);
        if (model != nullptr) {
            WorldTransform place;
            place.position = at.position;
            place.rotation = at.rotation;
            place.scale = at.scale;
            for (const ModelInstance& instance : model->render.instances) {
                DrawMesh(model->render.meshes[static_cast<size_t>(instance.mesh_index)], place, instance.transform);
                any = true;
            }
        }
    }
    if (any) {
        RenderPassCall call(outline_);
        call.SetTexture("mask", mask_texture_);
        renderer_.DrawRenderPass(call);
    }
}

} // namespace poligon
