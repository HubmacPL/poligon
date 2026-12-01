// Copying data to the graphics card: buffers, small images, per-frame matrices.

#include "../renderer/renderer_internal.h"

namespace poligon {

void Renderer::Impl::UploadR8(SDL_GPUTexture* texture, const std::uint8_t* values, int resolution) {
    UploadTextureLayer(texture, 0, values, resolution, resolution, 1);
}

void Renderer::Impl::UploadTextureLayer(SDL_GPUTexture* texture, Uint32 layer, const void* pixels, int width, int height,
                                        int bytes_per_pixel, int first_x, int first_y) {
    const Uint32 size = static_cast<Uint32>(width) * static_cast<Uint32>(height) * static_cast<Uint32>(bytes_per_pixel);
    SDL_GPUTransferBuffer* transfer = CreateFilledTransferBuffer(pixels, size);
    SDL_GPUCopyPass* copy_pass = GetUploadPass();
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = transfer;
    source.pixels_per_row = static_cast<Uint32>(width);
    source.rows_per_layer = static_cast<Uint32>(height);
    SDL_GPUTextureRegion destination{};
    destination.texture = texture;
    destination.layer = layer;
    destination.x = static_cast<Uint32>(first_x);
    destination.y = static_cast<Uint32>(first_y);
    destination.w = static_cast<Uint32>(width);
    destination.h = static_cast<Uint32>(height);
    destination.d = 1;
    SDL_UploadToGPUTexture(copy_pass, &source, &destination, false);
    FinishUpload(transfer, size);
}

SDL_GPUTransferBuffer* Renderer::Impl::CreateFilledTransferBuffer(const void* data, Uint32 size) {
    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = size;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device, &transfer_info);
    if (transfer == nullptr) {
        FatalSdlError("cannot create upload transfer buffer");
    }
    void* mapped = SDL_MapGPUTransferBuffer(device, transfer, false);
    if (mapped == nullptr) {
        FatalSdlError("cannot map upload transfer buffer");
    }
    std::memcpy(mapped, data, size);
    SDL_UnmapGPUTransferBuffer(device, transfer);
    return transfer;
}

SDL_GPUBuffer* Renderer::Impl::CreateBufferWithData(SDL_GPUBufferUsageFlags usage, const void* data, Uint32 size) {
    SDL_GPUBufferCreateInfo buffer_info{};
    buffer_info.usage = usage;
    buffer_info.size = size;
    SDL_GPUBuffer* buffer = CreateTrackedBuffer(device, &buffer_info);
    if (buffer == nullptr) {
        FatalSdlError("cannot create buffer");
    }
    SDL_GPUTransferBuffer* transfer = CreateFilledTransferBuffer(data, size);
    SDL_GPUCopyPass* copy_pass = GetUploadPass();
    SDL_GPUTransferBufferLocation source{};
    source.transfer_buffer = transfer;
    SDL_GPUBufferRegion destination{};
    destination.buffer = buffer;
    destination.size = size;
    SDL_UploadToGPUBuffer(copy_pass, &source, &destination, false);
    FinishUpload(transfer, size);
    return buffer;
}

SDL_GPUCopyPass* Renderer::Impl::GetUploadPass() {
    if (upload_pass == nullptr) {
        upload_commands = SDL_AcquireGPUCommandBuffer(device);
        if (upload_commands == nullptr) {
            FatalSdlError("cannot acquire command buffer");
        }
        upload_pass = SDL_BeginGPUCopyPass(upload_commands);
    }
    return upload_pass;
}

void Renderer::Impl::FinishUpload(SDL_GPUTransferBuffer* transfer, Uint32 size) {
    if (transfer != nullptr) {
        SDL_ReleaseGPUTransferBuffer(device, transfer);
    }
    upload_bytes += size;
    if (recording_frame || upload_bytes >= kUploadBatchBytes) {
        SendUploads();
    }
}

void Renderer::Impl::SendUploads() {
    if (upload_pass == nullptr) {
        return;
    }
    SDL_EndGPUCopyPass(upload_pass);
    if (!SDL_SubmitGPUCommandBuffer(upload_commands)) {
        FatalSdlError("cannot submit uploads");
    }
    upload_pass = nullptr;
    upload_commands = nullptr;
    upload_bytes = 0;
}

SDL_GPUTexture* Renderer::Impl::GetTexture(TextureHandle handle, TextureHandle fallback) const {
    const TextureHandle chosen = handle.id != 0 ? handle : fallback;
    return textures[chosen.id - 1];
}

void Renderer::Impl::UploadJointMatrices(SDL_GPUCommandBuffer* commands) {
    UploadMatrices(commands, joint_palette, joint_buffer, joint_buffer_capacity, joint_transfer, joint_transfer_capacity);
}

void Renderer::Impl::UploadMatrices(SDL_GPUCommandBuffer* commands, const std::vector<glm::mat4>& matrices, SDL_GPUBuffer*& buffer,
                    Uint32& capacity, SDL_GPUTransferBuffer*& transfer, Uint32& transfer_capacity) {
    // Capacities here count matrices; the shared upload counts bytes.
    constexpr Uint32 kMatrixSize = static_cast<Uint32>(sizeof(glm::mat4));
    DynamicBuffer target{buffer, transfer, capacity * kMatrixSize, transfer_capacity * kMatrixSize};
    UploadDynamicBuffer(device, commands, matrices.data(), static_cast<Uint32>(matrices.size()) * kMatrixSize, target);
    buffer = target.buffer;
    transfer = target.transfer;
    capacity = target.capacity / kMatrixSize;
    transfer_capacity = target.transfer_capacity / kMatrixSize;
}

} // namespace poligon
