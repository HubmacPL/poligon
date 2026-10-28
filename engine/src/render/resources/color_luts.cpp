// Color lookup tables on the graphics card (Renderer::CreateColorLut, PostSettings::lut):
// 3D textures of half floats, and the table read from PostSettings::lut_file.

#include "../renderer/renderer_internal.h"

#include <cstdio>

#include "poligon/render/color_lut.h"

namespace poligon {

ColorLutHandle Renderer::CreateColorLut(const ColorLut& lut) {
    return impl_->AddColorLut(lut);
}

ColorLutHandle Renderer::Impl::AddColorLut(const ColorLut& lut) {
    Impl& impl = *this;
    const size_t count = static_cast<size_t>(lut.size) * lut.size * lut.size;
    if (lut.size < 2 || lut.values.size() != count) {
        FatalError("Renderer::CreateColorLut: the table needs size^3 colors and a size of 2 or more");
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_3D;
    info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = static_cast<Uint32>(lut.size);
    info.height = static_cast<Uint32>(lut.size);
    info.layer_count_or_depth = static_cast<Uint32>(lut.size);
    info.num_levels = 1;
    ColorLutTexture texture;
    texture.texture = CreateTrackedTexture(impl.device, &info);
    if (texture.texture == nullptr) {
        FatalSdlError("cannot create a color lookup table");
    }
    texture.size = lut.size;
    texture.domain_min = lut.domain_min;
    texture.domain_max = lut.domain_max;
    // The .cube order (red fastest, then green, then blue) is the texture's x, y, z.
    std::vector<std::uint16_t> halves;
    halves.reserve(count * 4);
    for (const glm::vec3& value : lut.values) {
        halves.push_back(glm::packHalf1x16(value.x));
        halves.push_back(glm::packHalf1x16(value.y));
        halves.push_back(glm::packHalf1x16(value.z));
        halves.push_back(glm::packHalf1x16(1.0f));
    }
    SDL_GPUTransferBuffer* transfer =
        impl.CreateFilledTransferBuffer(halves.data(), static_cast<Uint32>(halves.size() * sizeof(std::uint16_t)));
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(impl.device);
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = transfer;
    source.pixels_per_row = static_cast<Uint32>(lut.size);
    source.rows_per_layer = static_cast<Uint32>(lut.size);
    SDL_GPUTextureRegion destination{};
    destination.texture = texture.texture;
    destination.w = static_cast<Uint32>(lut.size);
    destination.h = static_cast<Uint32>(lut.size);
    destination.d = static_cast<Uint32>(lut.size);
    SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    SDL_EndGPUCopyPass(copy_pass);
    if (!SDL_SubmitGPUCommandBuffer(commands)) {
        FatalSdlError("cannot submit color lookup table upload");
    }
    SDL_ReleaseGPUTransferBuffer(impl.device, transfer);
    impl.color_luts.push_back(texture);
    return ColorLutHandle{static_cast<std::uint32_t>(impl.color_luts.size())};
}

void Renderer::DestroyColorLut(ColorLutHandle lut) {
    Impl& impl = *impl_;
    if (impl.in_frame) {
        FatalError("Renderer::DestroyColorLut: call outside BeginFrame/EndFrame");
    }
    if (lut.id == 0 || lut.id > impl.color_luts.size() || impl.color_luts[lut.id - 1].texture == nullptr) {
        return;
    }
    // The card may still be reading it for a frame in flight.
    SDL_WaitForGPUIdle(impl.device);
    ReleaseTrackedTexture(impl.device, impl.color_luts[lut.id - 1].texture);
    impl.color_luts[lut.id - 1].texture = nullptr;
}

const ColorLutTexture* Renderer::Impl::FrameColorLut() {
    ColorLutHandle handle = post.lut;
    if (handle.id == 0) {
        // The file named in the settings, read the first time its name is seen.
        if (post.lut_file != lut_file_loaded) {
            if (lut_from_file.id != 0) {
                SDL_WaitForGPUIdle(device);
                ReleaseTrackedTexture(device, color_luts[lut_from_file.id - 1].texture);
                color_luts[lut_from_file.id - 1].texture = nullptr;
                lut_from_file = ColorLutHandle{};
            }
            lut_file_loaded = post.lut_file;
            if (!post.lut_file.empty()) {
                ColorLut lut;
                std::string error;
                if (LoadCubeLut(post.lut_file.c_str(), lut, error)) {
                    lut_from_file = AddColorLut(lut);
                } else {
                    std::fprintf(stderr, "color lookup table not applied: %s\n", error.c_str());
                }
            }
        }
        handle = lut_from_file;
    }
    if (handle.id == 0 || handle.id > color_luts.size() || color_luts[handle.id - 1].texture == nullptr) {
        return nullptr;
    }
    return &color_luts[handle.id - 1];
}

SDL_GPUTexture* Renderer::Impl::DummyVolume() {
    if (dummy_volume == nullptr) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_3D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = 1;
        info.height = 1;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        dummy_volume = CreateTrackedTexture(device, &info);
        if (dummy_volume == nullptr) {
            FatalSdlError("cannot create a stand-in volume");
        }
    }
    return dummy_volume;
}

} // namespace poligon
