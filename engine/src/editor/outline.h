#pragma once

#include <memory>

#include "poligon/editor/editor.h"
#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"

namespace poligon {

// The line around what is selected, drawn over the finished picture, also where something is in front.
class Outline {
public:
    explicit Outline(Renderer& renderer);

    // Before a frame into `target` (the window when its id is 0) begins.
    void Prepare(RenderTargetHandle target);
    // Between that frame's BeginFrame and EndFrame.
    void Draw(EditorDocument& document);

private:
    void DrawMesh(MeshHandle mesh, const WorldTransform& place, const glm::mat4& local);

    Renderer& renderer_;
    std::unique_ptr<ShaderPackage> mask_package_;
    std::unique_ptr<ShaderPackage> outline_package_;
    RenderPassHandle mask_;
    RenderPassHandle outline_;
    TextureHandle mask_texture_;
    MeshHandle cube_;
    MeshHandle plane_;
    MeshHandle sphere_;
};

} // namespace poligon
