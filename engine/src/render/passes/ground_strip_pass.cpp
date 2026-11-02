// Pass 4a: ground strips painted onto the opaque scene, in the order of the calls, before
// decals (so that prints lie on a road) and water (so that a ford shows under its surface).
// They are in no shadow, depth or ambient occlusion image.

#include "../renderer/renderer_internal.h"

namespace poligon {

void Renderer::Impl::RenderGroundStripPass(FrameContext& frame) {
    if (ground_strips.commands.empty()) {
        return;
    }
    SDL_GPUCommandBuffer* commands = frame.commands;
    const glm::mat4& view_projection = frame.view_projection;

    SDL_GPUColorTargetInfo color_info{};
    color_info.texture = frame.scene_image;
    color_info.load_op = SDL_GPU_LOADOP_LOAD;
    color_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color_info, 1, nullptr);
    if (pass == nullptr) {
        FatalSdlError("cannot begin ground strip pass");
    }
    SDL_BindGPUGraphicsPipeline(pass, ground_strips.pipeline);
    SDL_PushGPUFragmentUniformData(commands, 0, &frame.frame_uniforms, sizeof(frame.frame_uniforms));
    PushLightUniforms(commands, pass, frame.width, frame.height);
    const glm::mat4 inverse_view_projection = glm::inverse(view_projection);
    for (const GroundStripCommand& command : ground_strips.commands) {
        const Mesh& mesh = meshes[command.mesh_id - 1];
        if (IsBoxOutside(view_projection * command.transform, mesh.bounds_min, mesh.bounds_max, true)) {
            continue;
        }
        ++stats.ground_strips_drawn;
        const GroundStripMaterial& material = command.material;
        struct {
            glm::mat4 view_projection;
            glm::mat4 model;
        } vertex_uniforms{view_projection, command.transform};
        SDL_PushGPUVertexUniformData(commands, 0, &vertex_uniforms, sizeof(vertex_uniforms));
        GroundStripUniforms uniforms;
        uniforms.inverse_view_projection = inverse_view_projection;
        uniforms.screen = glm::vec4(frame.width, frame.height, material.height_tolerance, material.tolerance_per_meter);
        uniforms.color = ToVec4(material.color);
        uniforms.surface = glm::vec4(material.metallic, glm::clamp(material.roughness, 0.0f, 1.0f),
                                     std::cos(glm::radians(glm::clamp(material.max_angle_degrees, 0.0f, 180.0f))), 0.0f);
        SDL_PushGPUFragmentUniformData(commands, 1, &uniforms, sizeof(uniforms));
        SDL_GPUTextureSamplerBinding bindings[8]{};
        bindings[0].texture = GetTexture(material.texture, white_texture);
        bindings[0].sampler = texture_sampler;
        bindings[1].texture = prepass_depth;
        bindings[1].sampler = clamp_sampler;
        bindings[2].texture = shadow_atlas;
        bindings[2].sampler = shadow_sampler;
        bindings[3].texture = frame.ao_on ? ao_target : textures[white_texture.id - 1];
        bindings[3].sampler = clamp_sampler;
        AddLightingBindings(&bindings[4]);
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 8);
        SDL_GPUBufferBinding vertex_binding{};
        vertex_binding.buffer = mesh.vertex_buffer;
        SDL_BindGPUVertexBuffers(pass, 0, &vertex_binding, 1);
        SDL_GPUBufferBinding index_binding{};
        index_binding.buffer = mesh.index_buffer;
        SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        SDL_DrawGPUIndexedPrimitives(pass, mesh.index_count, 1, 0, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

} // namespace poligon
