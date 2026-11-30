// Passes 7 and 8: tone mapping into the output image, then the debug windows over it.

#include "../renderer/renderer_internal.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

namespace poligon {

SDL_GPUTexture* Renderer::Impl::ExposureLuminance(const FrameContext& frame) const {
    if (!post.auto_exposure) {
        return frame.white;
    }
    if (frame.sky.separate) {
        // The brightness the sky was drawn for (MakeDrawnSky): the previous frame's, so
        // that the sky's own brightness comes out exact; the exposure follows a frame behind.
        return frame.sky.luminance;
    }
    return luminance_targets[luminance_index];
}

void Renderer::Impl::UpdateExposureImage(FrameContext& frame) {
    if (frame.exposure_ready) {
        return;
    }
    // The same multiplier the tone mapping works out per pixel (tonemap.frag.hlsl).
    SDL_GPUTextureSamplerBinding binding{};
    binding.texture = ExposureLuminance(frame);
    binding.sampler = clamp_sampler;
    const glm::vec4 uniforms[2] = {glm::vec4(post.exposure, 0.0f, 0.0f, post.auto_exposure ? 1.0f : 0.0f),
                                   glm::vec4(post.auto_exposure_target, post.auto_exposure_min, post.auto_exposure_max, 0.0f)};
    DrawFullscreenPass(frame.commands, exposure_image, false, exposure_pipeline, &binding, 1, uniforms, sizeof(uniforms));
    frame.exposure_ready = true;
}

void Renderer::Impl::RenderOutputPass(FrameContext& frame) {
    Impl& impl = *this;
    SDL_GPUCommandBuffer* commands = frame.commands;
    const bool taa_on = frame.taa_on;
    const bool ao_on = frame.ao_on;
    const bool fog_on = frame.fog_on;
    const bool bloom_on = frame.bloom_on;
    SDL_GPUTexture*& scene_image = frame.scene_image;
    SDL_GPUTexture* white = frame.white;

    // --- Pass 7: tone mapping into the output image. ---
    {
        // The debug view shows one stage's image instead of the finished frame; a stage that
        // is turned off shows as white.
        SDL_GPUTexture* debug_image = white;
        float debug_mode = 0.0f;
        switch (impl.post.debug_view) {
        case DebugView::None:
            break;
        case DebugView::AmbientOcclusion:
            debug_image = ao_on ? impl.ao_target : white;
            debug_mode = 1.0f;
            break;
        case DebugView::Fog:
            debug_image = fog_on ? impl.fog_target : white;
            debug_mode = 2.0f;
            break;
        case DebugView::Bloom:
            debug_image = bloom_on ? impl.bloom_levels[0].texture : white;
            debug_mode = 2.0f;
            break;
        case DebugView::CloudShadow:
            debug_image = impl.frame_cloud_shadow;
            debug_mode = 1.0f;
            break;
        case DebugView::Motion:
            debug_image = taa_on ? impl.motion_target : white;
            debug_mode = taa_on ? 3.0f : 1.0f;
            break;
        case DebugView::LightNormal:
        case DebugView::LightSpread:
        case DebugView::LightCustom:
        case DebugView::LightShadow:
            // The scene pass wrote the values as colors: shown as they are.
            debug_image = scene_image;
            debug_mode = 4.0f;
            break;
        }

        SDL_GPUTextureSamplerBinding bindings[5]{};
        bindings[0].texture = scene_image;
        bindings[0].sampler = impl.linear_clamp_sampler;
        bindings[1].texture = bloom_on ? impl.bloom_levels[0].texture : white;
        bindings[1].sampler = impl.linear_clamp_sampler;
        bindings[2].texture = impl.ExposureLuminance(frame);
        bindings[2].sampler = impl.clamp_sampler;
        bindings[3].texture = debug_image;
        bindings[3].sampler = impl.linear_clamp_sampler;
        // The color lookup table (PostSettings::lut), or a stand-in that is not read.
        const ColorLutTexture* lut = impl.FrameColorLut();
        bindings[4].texture = lut != nullptr ? lut->texture : impl.DummyVolume();
        bindings[4].sampler = impl.linear_clamp_sampler;
        TonemapUniforms uniforms;
        uniforms.parameters = glm::vec4(impl.post.exposure, static_cast<float>(impl.post.tone_mapping),
                                        bloom_on ? impl.post.bloom_strength : 0.0f,
                                        impl.post.auto_exposure ? 1.0f : 0.0f);
        uniforms.auto_exposure = glm::vec4(impl.post.auto_exposure_target, impl.post.auto_exposure_min,
                                           impl.post.auto_exposure_max, debug_mode);
        // White balance: warm raises red and lowers blue, tint trades green for magenta;
        // divided by its own brightness, so that it changes color and not exposure.
        const float temperature = glm::clamp(impl.post.temperature, -1.0f, 1.0f);
        const float tint = glm::clamp(impl.post.tint, -1.0f, 1.0f);
        glm::vec3 balance(1.0f + 0.2f * temperature, 1.0f - 0.15f * tint, 1.0f - 0.2f * temperature);
        balance /= glm::dot(balance, glm::vec3(0.2126f, 0.7152f, 0.0722f));
        uniforms.white_balance = glm::vec4(balance, 0.0f);
        uniforms.grading = glm::vec4(glm::max(impl.post.saturation, 0.0f), glm::max(impl.post.contrast, 0.0f),
                                     glm::clamp(impl.post.vignette, 0.0f, 1.0f), glm::clamp(impl.post.sharpen, 0.0f, 2.0f));
        // 1: the scene image has the output's size (read pixel by pixel); 0: it is smaller
        // (drawn at render_scale without TAA) and is stretched.
        const bool same_size = taa_on || (impl.render_width == impl.config.width && impl.render_height == impl.config.height);
        uniforms.input = glm::vec4(same_size ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
        if (lut != nullptr) {
            uniforms.lut_min = glm::vec4(lut->domain_min, static_cast<float>(lut->size));
            uniforms.lut_scale = glm::vec4(1.0f / (lut->domain_max - lut->domain_min), 1.0f);
        }
        // With contrast adaptive sharpening the tone-mapped picture goes to an image of its own,
        // which the sharpening pass reads and writes into the output (not in debug views).
        const bool adaptive_sharpening = impl.post.adaptive_sharpening && debug_mode == 0.0f;
        SDL_GPUTexture* tone_mapped = impl.output_target;
        if (adaptive_sharpening) {
            const glm::ivec2 size(impl.config.width, impl.config.height);
            if (impl.sharpen_source == nullptr || impl.sharpen_source_size != size) {
                if (impl.sharpen_source != nullptr) {
                    ReleaseTrackedTexture(impl.device, impl.sharpen_source);
                }
                impl.sharpen_source = impl.CreateTarget(kOutputFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                                        size.x, size.y, SDL_GPU_SAMPLECOUNT_1, nullptr, "sharpening source image");
                impl.sharpen_source_size = size;
            }
            tone_mapped = impl.sharpen_source;
        }
        impl.DrawFullscreenPass(commands, tone_mapped, false, impl.tonemap_pipeline, bindings, 5, &uniforms,
                                sizeof(uniforms));
        if (adaptive_sharpening) {
            SDL_GPUTextureSamplerBinding source{};
            source.texture = impl.sharpen_source;
            source.sampler = impl.clamp_sampler;
            const glm::vec4 sharpen(glm::clamp(impl.post.adaptive_sharpness, 0.0f, 1.0f), static_cast<float>(impl.config.width),
                                    static_cast<float>(impl.config.height), 0.0f);
            impl.DrawFullscreenPass(commands, impl.output_target, false, impl.sharpen_pipeline, &source, 1, &sharpen, sizeof(sharpen));
        }
    }

    impl.RunRenderPasses(frame, RenderPassPoint::AfterToneMapping);

    // --- Pass 7b: 2D (HUD, text), over the tone-mapped picture. ---
    impl.RenderOverlayPass(frame);
    impl.RunRenderPasses(frame, RenderPassPoint::AfterOverlay);

    // --- Pass 8: debug windows, drawn over the finished picture. ---
    if (impl.debug_ui_active && impl.active_target == 0) {
        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();
        ImGui_ImplSDLGPU3_PrepareDrawData(draw_data, commands);
        SDL_GPUColorTargetInfo color_info{};
        color_info.texture = impl.output_target;
        color_info.load_op = SDL_GPU_LOADOP_LOAD;
        color_info.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color_info, 1, nullptr);
        if (pass == nullptr) {
            FatalSdlError("cannot begin debug window pass");
        }
        ImGui_ImplSDLGPU3_RenderDrawData(draw_data, commands, pass);
        SDL_EndGPURenderPass(pass);
    }
}

} // namespace poligon
