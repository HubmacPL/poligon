// The noise volumes clouds are shaped from (made on the card from cloud_noise.cpp).

#include "../renderer/renderer_internal.h"

#include "cloud_noise.h"

namespace poligon {

SDL_GPUTexture* Renderer::Impl::CreateVolume(int size, const std::vector<std::uint8_t>& bytes) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_3D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = static_cast<Uint32>(size);
    info.height = static_cast<Uint32>(size);
    info.layer_count_or_depth = static_cast<Uint32>(size);
    info.num_levels = 1;
    SDL_GPUTexture* texture = CreateTrackedTexture(device, &info);
    if (texture == nullptr) {
        FatalSdlError("cannot create cloud noise volume");
    }
    const Uint32 byte_count = static_cast<Uint32>(bytes.size());
    SDL_GPUTransferBuffer* transfer = CreateFilledTransferBuffer(bytes.data(), byte_count);
    SDL_GPUCopyPass* copy_pass = GetUploadPass();
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = transfer;
    source.pixels_per_row = static_cast<Uint32>(size);
    source.rows_per_layer = static_cast<Uint32>(size);
    SDL_GPUTextureRegion destination{};
    destination.texture = texture;
    destination.w = static_cast<Uint32>(size);
    destination.h = static_cast<Uint32>(size);
    destination.d = static_cast<Uint32>(size);
    SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    FinishUpload(transfer, byte_count);
    return texture;
}

void Renderer::Impl::CreateCloudTextures() {
    if (cloud_shape != nullptr) {
        return;
    }
    // Always the same bytes, and seconds of work in a debug build: made once per process however
    // many renderers it creates.
    static const std::vector<std::uint8_t> shape = MakeCloudShapeNoise(64, 1u);
    static const std::vector<std::uint8_t> detail = MakeCloudDetailNoise(32, 2u);
    static const std::vector<std::uint8_t> weather = MakeCloudWeatherMap(256, 3u);
    cloud_shape = CreateVolume(64, shape);
    cloud_detail = CreateVolume(32, detail);
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = 256;
    info.height = 256;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    cloud_weather = CreateTrackedTexture(device, &info);
    if (cloud_weather == nullptr) {
        FatalSdlError("cannot create cloud weather map");
    }
    const Uint32 byte_count = static_cast<Uint32>(weather.size());
    SDL_GPUTransferBuffer* transfer = CreateFilledTransferBuffer(weather.data(), byte_count);
    SDL_GPUCopyPass* copy_pass = GetUploadPass();
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = transfer;
    source.pixels_per_row = 256;
    source.rows_per_layer = 256;
    SDL_GPUTextureRegion destination{};
    destination.texture = cloud_weather;
    destination.w = 256;
    destination.h = 256;
    destination.d = 1;
    SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    FinishUpload(transfer, byte_count);
}

} // namespace poligon
