// Ground strips: recording (Renderer::DrawGroundStrip) and the pipeline. Drawn onto the scene
// by passes/ground_strip_pass.cpp.

#include "../renderer/renderer_internal.h"

#include "poligon_shaders/ground_strip_frag_dxil.h"
#include "poligon_shaders/ground_strip_frag_spirv.h"
#include "poligon_shaders/ground_strip_vert_dxil.h"
#include "poligon_shaders/ground_strip_vert_spirv.h"

namespace poligon {

void Renderer::Impl::CreateGroundStripPipeline() {
    SDL_GPUShader* vertex = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, kGroundStripVertDxil, sizeof(kGroundStripVertDxil),
                                         kGroundStripVertSpirv, sizeof(kGroundStripVertSpirv));
    SDL_GPUShader* fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 8, 4, kGroundStripFragDxil, sizeof(kGroundStripFragDxil),
                                           kGroundStripFragSpirv, sizeof(kGroundStripFragSpirv), 1);
    SDL_GPUVertexBufferDescription vertex_buffer{};
    vertex_buffer.slot = 0;
    vertex_buffer.pitch = sizeof(MeshVertex);
    vertex_buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[3]{};
    attributes[0].location = 0;
    attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    attributes[0].offset = offsetof(MeshVertex, position);
    attributes[1].location = 1;
    attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    attributes[1].offset = offsetof(MeshVertex, normal);
    attributes[2].location = 2;
    attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attributes[2].offset = offsetof(MeshVertex, uv);
    SDL_GPUColorTargetDescription color_description{};
    color_description.format = kSceneFormat;
    SDL_GPUColorTargetBlendState& blend = color_description.blend_state;
    blend.enable_blend = true;
    blend.color_blend_op = SDL_GPU_BLENDOP_ADD;
    blend.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    blend.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    blend.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex;
    info.fragment_shader = fragment;
    info.vertex_input_state.vertex_buffer_descriptions = &vertex_buffer;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = 3;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    // Front faces only: the fragment shader relies on the camera being above the surface.
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = &color_description;
    info.target_info.num_color_targets = 1;
    ground_strips.pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    if (ground_strips.pipeline == nullptr) {
        FatalSdlError("cannot create ground strip pipeline");
    }
    SDL_ReleaseGPUShader(device, vertex);
    SDL_ReleaseGPUShader(device, fragment);
}

void Renderer::Impl::ReleaseGroundStrips() {
    SDL_ReleaseGPUGraphicsPipeline(device, ground_strips.pipeline);
}

void Renderer::DrawGroundStrip(MeshHandle mesh, const glm::dvec3& origin, const glm::mat4& local, const GroundStripMaterial& material) {
    if (!impl_->in_frame) {
        FatalError("Renderer::DrawGroundStrip: call BeginFrame first");
    }
    if (mesh.id == 0 || mesh.id > impl_->meshes.size() || impl_->meshes[mesh.id - 1].vertex_buffer == nullptr ||
        impl_->meshes[mesh.id - 1].skin_buffer != nullptr) {
        FatalError("Renderer::DrawGroundStrip: invalid, destroyed or skinned mesh");
    }
    if (material.texture.id > impl_->textures.size() || (material.texture.id != 0 && impl_->textures[material.texture.id - 1] == nullptr)) {
        FatalError("Renderer::DrawGroundStrip: invalid or destroyed texture handle");
    }
    if (material.height_tolerance < 0.0f || material.tolerance_per_meter < 0.0f) {
        FatalError("Renderer::DrawGroundStrip: tolerances must not be negative");
    }
    impl_->ground_strips.commands.push_back({mesh.id, RelativeTo(origin, local, impl_->origin), material});
}

} // namespace poligon
