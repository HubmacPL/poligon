// Pass 7b: 2D over the finished picture (rectangles, sprites, text), after tone mapping and
// before the debug windows, in pixels of the output image.

#include "../renderer/renderer_internal.h"

namespace poligon {

void Renderer::Impl::RenderOverlayPass(FrameContext& frame) {
    if (overlay.items.empty()) {
        return;
    }
    SDL_GPUCommandBuffer* commands = frame.commands;
    UploadDynamicBuffer(device, commands, overlay.quads.data(), static_cast<Uint32>(overlay.quads.size() * sizeof(OverlayQuad)),
                        overlay.buffer);
    UploadDynamicBuffer(device, commands, overlay.geometry_vertices.data(),
                        static_cast<Uint32>(overlay.geometry_vertices.size() * sizeof(Geometry2DVertex)), overlay.geometry_buffer);

    SDL_GPUColorTargetInfo color_info{};
    color_info.texture = output_target;
    color_info.load_op = SDL_GPU_LOADOP_LOAD;
    color_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color_info, 1, nullptr);
    if (pass == nullptr) {
        FatalSdlError("cannot begin overlay pass");
    }
    const SDL_Rect whole{0, 0, config.width, config.height};
    // Which pipeline is bound: 0 none, 1 quads, 2 geometry.
    int bound = 0;
    for (const OverlayItem& item : overlay.items) {
        if (!item.geometry) {
            const OverlayBatch& batch = overlay.batches[item.index];
            if (bound != 1) {
                SDL_BindGPUGraphicsPipeline(pass, overlay.pipeline);
                SDL_BindGPUVertexStorageBuffers(pass, 0, &overlay.buffer.buffer, 1);
                SDL_SetGPUScissor(pass, &whole);
                bound = 1;
            }
            const glm::vec4 uniforms(static_cast<float>(config.width), static_cast<float>(config.height), static_cast<float>(batch.first), 0.0f);
            SDL_PushGPUVertexUniformData(commands, 0, &uniforms, sizeof(uniforms));
            SDL_GPUTextureSamplerBinding binding{};
            binding.texture = batch.texture;
            binding.sampler = batch.pixelated ? clamp_sampler : linear_clamp_sampler;
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_DrawGPUPrimitives(pass, 6, batch.count, 0, 0);
            continue;
        }
        const Geometry2DDraw& draw = overlay.geometry_draws[item.index];
        if (bound != 2) {
            SDL_BindGPUGraphicsPipeline(pass, overlay.geometry_pipeline);
            SDL_BindGPUVertexStorageBuffers(pass, 0, &overlay.geometry_buffer.buffer, 1);
            bound = 2;
        }
        SDL_SetGPUScissor(pass, draw.scissor ? &draw.scissor_rect : &whole);
        struct {
            glm::mat4 transform;
            glm::vec4 screen;
            glm::vec4 translation;
        } uniforms{draw.transform, glm::vec4(static_cast<float>(config.width), static_cast<float>(config.height), static_cast<float>(draw.first), 0.0f),
                   glm::vec4(draw.translation, 0.0f, 0.0f)};
        SDL_PushGPUVertexUniformData(commands, 0, &uniforms, sizeof(uniforms));
        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = draw.texture;
        binding.sampler = linear_clamp_sampler;
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, draw.count, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

} // namespace poligon
