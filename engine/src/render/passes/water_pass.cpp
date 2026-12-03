// Pass 4b: water surfaces over the finished scene.

#include <cstddef>
#include <cstring>

#include "../renderer/renderer_internal.h"

namespace poligon {

void Renderer::Impl::RenderWaterPass(FrameContext& frame) {
    Impl& impl = *this;
    SDL_GPUCommandBuffer* commands = frame.commands;
    const glm::mat4& view_projection = frame.view_projection;
    const bool water_on = frame.water_on;
    const float width = frame.width;
    const float height = frame.height;
    FragmentFrameUniforms& frame_uniforms = frame.frame_uniforms;
    SDL_GPUTexture*& scene_image = frame.scene_image;
    SDL_GPUTexture* white = frame.white;

    // --- Pass 4b: water. It reads the scene and its depth as they are without it (copies),
    // and writes its own depth, so that fog and anti-aliasing treat it as a surface. ---
    if (water_on) {
        SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(commands);
        SDL_GPUTextureLocation source{};
        source.texture = scene_image;
        SDL_GPUTextureLocation destination{};
        destination.texture = impl.water_scene_copy;
        SDL_CopyGPUTextureToTexture(copy_pass, &source, &destination, static_cast<Uint32>(impl.render_width),
                                    static_cast<Uint32>(impl.render_height), 1, false);
        SDL_EndGPUCopyPass(copy_pass);
        SDL_GPUTextureSamplerBinding depth_binding{};
        depth_binding.texture = impl.prepass_depth;
        depth_binding.sampler = impl.clamp_sampler;
        const glm::vec4 no_uniforms(0.0f);
        impl.DrawFullscreenPass(commands, impl.water_depth_copy, false, impl.depth_copy_pipeline, &depth_binding, 1,
                                &no_uniforms, sizeof(no_uniforms));

        SDL_GPUColorTargetInfo color_info{};
        color_info.texture = scene_image;
        color_info.load_op = SDL_GPU_LOADOP_LOAD;
        color_info.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo depth_info{};
        depth_info.texture = impl.prepass_depth;
        depth_info.load_op = SDL_GPU_LOADOP_LOAD;
        depth_info.store_op = SDL_GPU_STOREOP_STORE;
        depth_info.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth_info.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color_info, 1, &depth_info);
        if (pass == nullptr) {
            FatalSdlError("cannot begin water pass");
        }
        VertexFrameUniforms vertex_frame_uniforms;
        vertex_frame_uniforms.view_projection = view_projection;
        vertex_frame_uniforms.wind = impl.WindUniform();
        vertex_frame_uniforms.trample = impl.trample_info;
        SDL_PushGPUVertexUniformData(commands, 0, &vertex_frame_uniforms, sizeof(vertex_frame_uniforms));
        SDL_PushGPUFragmentUniformData(commands, 0, &frame_uniforms, sizeof(frame_uniforms));
        impl.PushLightUniforms(commands, pass, width, height);
        const glm::mat4 inverse_view_projection = glm::inverse(view_projection);
        SDL_GPUGraphicsPipeline* bound_pipeline = nullptr;
        for (const WaterCommand& command : impl.water_commands) {
            const Mesh& mesh = impl.meshes[command.mesh_id - 1];
            if (IsBoxOutside(view_projection * command.transform, mesh.bounds_min, mesh.bounds_max, true)) {
                continue;
            }
            const WaterMaterial& look = command.material;
            const Material& shading = look.shader_material;
            const MaterialShaderData& shader = impl.WaterShaderOf(look);
            const bool own_values = shading.shader.id != 0 && shading.shader_values != nullptr;
            if (shader.water != bound_pipeline) {
                SDL_BindGPUGraphicsPipeline(pass, shader.water);
                bound_pipeline = shader.water;
            }

            // The vertex shader's: the material's four textures and the trample map.
            SDL_GPUTextureSamplerBinding vertex_bindings[5]{};
            for (int i = 0; i < kMaxMaterialVertexTextures; ++i) {
                vertex_bindings[i].texture = impl.GetTexture(own_values ? shading.shader_values->vertex_textures[i] : TextureHandle{},
                                                             impl.white_texture);
                vertex_bindings[i].sampler = impl.texture_sampler;
            }
            vertex_bindings[4].texture = impl.no_trample_texture;
            vertex_bindings[4].sampler = impl.linear_clamp_sampler;
            SDL_BindGPUVertexSamplers(pass, 0, vertex_bindings, 5);
            ObjectUniforms object_uniforms;
            object_uniforms.model = command.transform;
            object_uniforms.color = ToVec4(shading.color);
            object_uniforms.uv_scale = glm::vec4(1.0f, 1.0f, 0.0f, 0.0f);
            object_uniforms.previous_model = command.transform;
            object_uniforms.normal_matrix = glm::mat4(glm::transpose(glm::inverse(glm::mat3(command.transform))));
            object_uniforms.noise_shift = glm::vec4(command.noise_shift, 0.0f);
            SDL_PushGPUVertexUniformData(commands, 1, &object_uniforms, sizeof(object_uniforms));

            // The material's values (none for the engine's own), then the draw's: the water's
            // look before the material's draw data in the fragment stage.
            std::uint8_t uniforms[16 + kMaterialParameterBytes] = {};
            const glm::vec4 engine(0.0f, 0.0f, 0.0f, impl.temporal_noise_offset);
            std::memcpy(uniforms, &engine, sizeof(engine));
            const std::uint32_t parameter_size = shader.package.parameters.size;
            impl.FillShaderParameters(shader, own_values ? shading.shader_values.get() : nullptr, uniforms + 16);
            SDL_PushGPUVertexUniformData(commands, 2, uniforms, 16 + parameter_size);
            SDL_PushGPUFragmentUniformData(commands, 1, uniforms, 16 + parameter_size);
            const std::uint32_t draw_size = shader.package.draw_data.size;
            DrawUniforms vertex_draw;
            // Meters a pixel spans per meter of distance: a river's ribbon is widened to about a pixel and a half by it
            // (water.material.hlsl). The projection's y row (with the view's rotation) is 1 / tan(half the field of view) long.
            const float focal = glm::length(glm::vec3(view_projection[0][1], view_projection[1][1], view_projection[2][1]));
            vertex_draw.engine.x = focal > 0.0f ? 2.0f / (focal * height) : 0.0f;
            WaterDrawUniforms fragment_draw;
            if (draw_size > 0 && own_values) {
                std::memcpy(vertex_draw.data, shading.shader_values->draw_data.data(), draw_size);
                std::memcpy(vertex_draw.data + draw_size, shading.shader_values->draw_data.data(), draw_size);
                std::memcpy(fragment_draw.data, shading.shader_values->draw_data.data(), draw_size);
            }
            SDL_PushGPUVertexUniformData(commands, 3, &vertex_draw, 32 + 2 * draw_size);

            WaterUniforms& water_uniforms = fragment_draw.water;
            water_uniforms.view_projection = view_projection;
            water_uniforms.inverse_view_projection = inverse_view_projection;
            water_uniforms.absorption = glm::vec4(look.absorption, look.scattering);
            water_uniforms.water_color = glm::vec4(look.color.r, look.color.g, look.color.b, look.roughness);
            water_uniforms.waves = glm::vec4(look.wave_size, look.wave_strength, environment.wind_time, look.refraction);
            const glm::vec2 wind = glm::length(environment.wind_direction) > 0.0f ? glm::normalize(environment.wind_direction)
                                                                                 : glm::vec2(1.0f, 0.0f);
            water_uniforms.wind = glm::vec4(wind, environment.wind_strength, look.shore_fade);
            water_uniforms.noise_shift = glm::vec4(command.noise_shift, 0.0f);
            water_uniforms.sky_mirror = glm::vec4(frame.sky.separate && impl.sky_mirror_ready ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
            water_uniforms.sky_exposure = frame.sky.exposure;
            water_uniforms.far_color = glm::vec4(look.far_color.r, look.far_color.g, look.far_color.b, glm::clamp(look.far_color.a, 0.0f, 1.0f));
            water_uniforms.reflection = glm::vec4(glm::clamp(look.reflection, 0.0f, 1.0f), glm::max(look.far_distance, 1.0f),
                                                  static_cast<float>(kSkyCaptureLevels - 1), look.far_waves_as_roughness ? 1.0f : 0.0f);
            water_uniforms.screen = glm::vec4(width, height, static_cast<float>(glm::clamp(environment.water_reflection_steps, 0, 128)),
                                              environment.water_reflection_distance);
            SDL_PushGPUFragmentUniformData(commands, 2, &fragment_draw,
                                           static_cast<Uint32>(offsetof(WaterDrawUniforms, data) + draw_size));

            // The material's six textures, the water's (water_bindings.hlsli) and the frame's,
            // ambient occlusion white (the water is not in the depth it was computed from).
            SDL_GPUTextureSamplerBinding bindings[kLitTextureSlots]{};
            for (int i = 0; i < kLitTextureSlots; ++i) {
                bindings[i].texture = white;
                bindings[i].sampler = impl.texture_sampler;
            }
            if (own_values) {
                for (int i = 0; i < kWaterPathTextures; ++i) {
                    bindings[i].texture = impl.GetTexture(shading.shader_values->textures[i], impl.white_texture);
                }
            }
            // The sky as drawn, with its brightness on screen (Environment::sky_brightness).
            bindings[6].texture = frame.sky.luminance;
            bindings[6].sampler = impl.clamp_sampler;
            bindings[7].texture = impl.sky_mirror;
            bindings[7].sampler = impl.cube_sampler;
            impl.FillFrameTextures(false, &bindings[kMaterialTextureSlots]);
            bindings[14].texture = impl.water_scene_copy;
            bindings[14].sampler = impl.linear_clamp_sampler;
            bindings[15].texture = impl.water_depth_copy;
            bindings[15].sampler = impl.clamp_sampler;
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, kLitTextureSlots);

            SDL_GPUBufferBinding vertex_bindings_buffers[2]{};
            vertex_bindings_buffers[0].buffer = mesh.vertex_buffer;
            vertex_bindings_buffers[1].buffer = mesh.extra_buffer;
            SDL_BindGPUVertexBuffers(pass, 0, vertex_bindings_buffers, (shader.package.flags & kShaderVertexExtra) != 0 ? 2 : 1);
            SDL_GPUBufferBinding index_binding{};
            index_binding.buffer = mesh.index_buffer;
            SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_DrawGPUIndexedPrimitives(pass, mesh.index_count, 1, 0, 0, 0);
        }
        SDL_EndGPURenderPass(pass);
    }
}

} // namespace poligon
