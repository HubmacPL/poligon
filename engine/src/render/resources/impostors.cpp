// Impostors: baking pictures of a model, and their textures on the graphics card.

#include "../renderer/renderer_internal.h"

namespace poligon {

void Renderer::BakeImpostor(const ImpostorPart* parts, int count, int frames_per_side, int frame_size, Impostor& impostor) {
    if (impl_->in_frame) {
        FatalError("Renderer::BakeImpostor: call it outside BeginFrame/EndFrame");
    }
    if (parts == nullptr || count < 1 || frames_per_side < 2 || frames_per_side > 32 || frame_size < 8 ||
        frames_per_side * frame_size > 8192) {
        FatalError("Renderer::BakeImpostor: needs parts, 2 to 32 frames per side and at most 8192 pixels per side");
    }
    // Blended parts are left out of the pictures: an impostor is solid or cut out, and a pane
    // baked solid would be a wall. They still count for the box, so that the card has the
    // model's size.
    bool has_solid_part = false;
    for (int i = 0; i < count; ++i) {
        has_solid_part = has_solid_part || parts[i].material.blend != BlendMode::Blend;
    }
    if (!has_solid_part) {
        FatalError("Renderer::BakeImpostor: every part is blended, so there is nothing to bake");
    }
    // The box around all parts gives the sphere every frame shows.
    glm::vec3 low(std::numeric_limits<float>::max());
    glm::vec3 high(-std::numeric_limits<float>::max());
    for (int i = 0; i < count; ++i) {
        const ImpostorPart& part = parts[i];
        if (part.mesh.id == 0 || part.mesh.id > impl_->meshes.size() || impl_->meshes[part.mesh.id - 1].vertex_buffer == nullptr ||
            impl_->meshes[part.mesh.id - 1].skin_buffer != nullptr) {
            FatalError("Renderer::BakeImpostor: invalid, destroyed or skinned mesh");
        }
        const Mesh& mesh = impl_->meshes[part.mesh.id - 1];
        for (int corner = 0; corner < 8; ++corner) {
            const glm::vec3 local((corner & 1) ? mesh.bounds_max.x : mesh.bounds_min.x,
                                  (corner & 2) ? mesh.bounds_max.y : mesh.bounds_min.y,
                                  (corner & 4) ? mesh.bounds_max.z : mesh.bounds_min.z);
            const glm::vec3 position = glm::vec3(part.transform * glm::vec4(local, 1.0f));
            low = glm::min(low, position);
            high = glm::max(high, position);
        }
    }
    const glm::vec3 center = (low + high) * 0.5f;
    // A little room, so that filtering never reaches into the neighboring frame.
    const float radius = glm::length(high - low) * 0.5f * 1.02f;

    Impl& impl = *impl_;
    // Each part's material shader bakes it (its baking pipelines, CreateMaterialPipelines): base
    // color and normal into two images.
    for (int i = 0; i < count; ++i) {
        const ImpostorPart& part = parts[i];
        impl.CheckMaterial("Renderer::BakeImpostor", part.material, kRigid, &impl.meshes[part.mesh.id - 1]);
        if (part.material.blend != BlendMode::Blend && impl.ShaderOf(part.material).bake[0] == nullptr) {
            FatalError(("Renderer::BakeImpostor: material shader '" + impl.ShaderOf(part.material).package.name +
                        "' was not built for impostors (MATERIAL_PATH_IMPOSTOR)")
                           .c_str());
        }
    }

    const int size = frames_per_side * frame_size;
    const SDL_FColor transparent{0.0f, 0.0f, 0.0f, 0.0f};
    const SDL_GPUTextureUsageFlags color_usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture* color_target = impl.CreateTarget(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, color_usage, size, size,
                                                     SDL_GPU_SAMPLECOUNT_1, &transparent, "impostor color image");
    SDL_GPUTexture* normal_target = impl.CreateTarget(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, color_usage, size, size,
                                                      SDL_GPU_SAMPLECOUNT_1, &transparent, "impostor normal image");
    SDL_GPUTexture* custom_target = impl.CreateTarget(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, color_usage, size, size,
                                                      SDL_GPU_SAMPLECOUNT_1, &transparent, "impostor custom image");
    // The third picture is kept when a part's shader has values of its own for Light.
    bool keeps_custom = false;
    for (int i = 0; i < count; ++i) {
        keeps_custom = keeps_custom || (parts[i].material.blend != BlendMode::Blend &&
                                        (impl.ShaderOf(parts[i].material).package.flags & kShaderHasCustom) != 0);
    }
    SDL_GPUTexture* depth_target = impl.CreateTarget(kDepthFormat, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, size, size,
                                                     SDL_GPU_SAMPLECOUNT_1, nullptr, "impostor depth image");

    impl.SendUploads();  // the meshes and textures drawn into the impostor
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(impl.device);
    if (commands == nullptr) {
        FatalSdlError("cannot acquire command buffer");
    }
    SDL_GPUTexture* targets[3] = {color_target, normal_target, custom_target};
    SDL_GPUColorTargetInfo color_infos[3]{};
    for (int i = 0; i < 3; ++i) {
        color_infos[i].texture = targets[i];
        color_infos[i].clear_color = transparent;
        color_infos[i].load_op = SDL_GPU_LOADOP_CLEAR;
        color_infos[i].store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPUDepthStencilTargetInfo depth_info{};
    depth_info.texture = depth_target;
    depth_info.clear_depth = 1.0f;
    depth_info.load_op = SDL_GPU_LOADOP_CLEAR;
    depth_info.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth_info.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth_info.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, color_infos, 3, &depth_info);
    if (pass == nullptr) {
        FatalSdlError("cannot begin impostor baking pass");
    }
    SDL_GPUGraphicsPipeline* bound_pipeline = nullptr;
    for (int row = 0; row < frames_per_side; ++row) {
        for (int column = 0; column < frames_per_side; ++column) {
            // The camera for this frame looks at the model's middle from the frame's
            // direction, without perspective, showing exactly the sphere.
            const glm::vec2 grid = glm::vec2(static_cast<float>(column), static_cast<float>(row)) /
                                       static_cast<float>(frames_per_side - 1) * 2.0f -
                                   1.0f;
            const glm::vec3 direction = HemiOctahedronDirection(grid);
            glm::vec3 right;
            glm::vec3 up;
            ImpostorFrameAxes(direction, right, up);
            const glm::mat4 view = glm::lookAt(center + direction * (radius * 2.0f), center, up);
            const glm::mat4 projection = glm::ortho(-radius, radius, -radius, radius, 0.0f, radius * 4.0f);
            VertexFrameUniforms frame_uniforms;
            frame_uniforms.view_projection = projection * view;
            SDL_PushGPUVertexUniformData(commands, 0, &frame_uniforms, sizeof(frame_uniforms));
            // The frame's fragment values at rest (time 0) for a material's Surface.
            const FragmentFrameUniforms fragment_frame{};
            SDL_PushGPUFragmentUniformData(commands, 0, &fragment_frame, sizeof(fragment_frame));

            SDL_GPUViewport viewport{};
            viewport.x = static_cast<float>(column * frame_size);
            viewport.y = static_cast<float>(row * frame_size);
            viewport.w = static_cast<float>(frame_size);
            viewport.h = static_cast<float>(frame_size);
            viewport.min_depth = 0.0f;
            viewport.max_depth = 1.0f;
            SDL_SetGPUViewport(pass, &viewport);

            for (int i = 0; i < count; ++i) {
                const ImpostorPart& part = parts[i];
                if (part.material.blend == BlendMode::Blend) {
                    continue;
                }
                SDL_GPUGraphicsPipeline* pipeline = impl.ShaderOf(part.material).bake[part.material.double_sided ? 1 : 0];
                if (pipeline != bound_pipeline) {
                    SDL_BindGPUGraphicsPipeline(pass, pipeline);
                    bound_pipeline = pipeline;
                    impl.BindVertexTextures(pass);
                }
                ObjectUniforms object_uniforms;
                object_uniforms.model = part.transform;
                object_uniforms.color = ToVec4(part.material.color);
                object_uniforms.uv_scale = glm::vec4(part.material.uv_scale, 0.0f, 0.0f);
                SDL_PushGPUVertexUniformData(commands, 1, &object_uniforms, sizeof(object_uniforms));
                std::uint8_t material_uniforms[16 + kMaterialParameterBytes] = {};
                const Uint32 uniform_size = impl.FillMaterialUniforms(part.material, 0.0f, material_uniforms);
                SDL_PushGPUVertexUniformData(commands, 2, material_uniforms, uniform_size);
                SDL_PushGPUFragmentUniformData(commands, 1, material_uniforms, uniform_size);
                const DrawUniforms draw = impl.MakeDrawUniforms(part.material);
                SDL_PushGPUVertexUniformData(commands, 3, &draw, sizeof(draw));
                SDL_PushGPUFragmentUniformData(commands, 2, &draw, sizeof(draw));
                SDL_GPUTextureSamplerBinding bindings[kMaterialTextureSlots]{};
                impl.FillMaterialTextures(part.material, bindings);
                SDL_BindGPUFragmentSamplers(pass, 0, bindings, kMaterialTextureSlots);

                const Mesh& mesh = impl.meshes[part.mesh.id - 1];
                SDL_GPUBufferBinding vertex_bindings[2]{};
                vertex_bindings[0].buffer = mesh.vertex_buffer;
                vertex_bindings[1].buffer = mesh.extra_buffer;
                SDL_BindGPUVertexBuffers(pass, 0, vertex_bindings, impl.ReadsExtraStream(part.material) ? 2 : 1);
                SDL_GPUBufferBinding index_binding{};
                index_binding.buffer = mesh.index_buffer;
                SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
                SDL_DrawGPUIndexedPrimitives(pass, mesh.index_count, 1, 0, 0, 0);
            }
        }
    }
    SDL_EndGPURenderPass(pass);

    // The images back to the CPU.
    const Uint32 byte_count = static_cast<Uint32>(size) * static_cast<Uint32>(size) * 4;
    const int image_count = keeps_custom ? 3 : 2;
    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transfer_info.size = byte_count * static_cast<Uint32>(image_count);
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(impl.device, &transfer_info);
    if (transfer == nullptr) {
        FatalSdlError("cannot create download transfer buffer");
    }
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(commands);
    for (int i = 0; i < image_count; ++i) {
        SDL_GPUTextureRegion source{};
        source.texture = targets[i];
        source.w = static_cast<Uint32>(size);
        source.h = static_cast<Uint32>(size);
        source.d = 1;
        SDL_GPUTextureTransferInfo destination{};
        destination.transfer_buffer = transfer;
        destination.offset = byte_count * static_cast<Uint32>(i);
        destination.pixels_per_row = static_cast<Uint32>(size);
        destination.rows_per_layer = static_cast<Uint32>(size);
        SDL_DownloadFromGPUTexture(copy_pass, &source, &destination);
    }
    SDL_EndGPUCopyPass(copy_pass);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    if (fence == nullptr || !SDL_WaitForGPUFences(impl.device, true, &fence, 1)) {
        FatalSdlError("cannot finish impostor baking");
    }
    SDL_ReleaseGPUFence(impl.device, fence);
    const std::uint8_t* pixels = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(impl.device, transfer, false));
    if (pixels == nullptr) {
        FatalSdlError("cannot map download transfer buffer");
    }
    impostor.color.width = size;
    impostor.color.height = size;
    impostor.color.pixels.assign(pixels, pixels + byte_count);
    impostor.normal.width = size;
    impostor.normal.height = size;
    impostor.normal.pixels.assign(pixels + byte_count, pixels + byte_count * 2);
    impostor.custom = Image{};
    if (keeps_custom) {
        impostor.custom.width = size;
        impostor.custom.height = size;
        impostor.custom.pixels.assign(pixels + byte_count * 2, pixels + byte_count * 3);
    }
    SDL_UnmapGPUTransferBuffer(impl.device, transfer);
    SDL_ReleaseGPUTransferBuffer(impl.device, transfer);
    ReleaseTrackedTexture(impl.device, color_target);
    ReleaseTrackedTexture(impl.device, normal_target);
    ReleaseTrackedTexture(impl.device, custom_target);
    ReleaseTrackedTexture(impl.device, depth_target);

    // Filtering reads across the model's outline and into smaller copies of the images, so
    // empty pixels get the colors, directions and occlusion of their neighbors. The occlusion
    // in the normal picture's alpha is spread through a picture of its own, with the color's
    // alpha saying which pixels are filled; pixels too far to be reached stay open (1).
    Image occlusion = impostor.color;
    const size_t pixel_count = static_cast<size_t>(size) * static_cast<size_t>(size);
    for (size_t i = 0; i < pixel_count; ++i) {
        const bool filled = impostor.color.pixels[i * 4 + 3] > 0;
        const std::uint8_t value = filled ? impostor.normal.pixels[i * 4 + 3] : std::uint8_t{255};
        occlusion.pixels[i * 4 + 0] = value;
        occlusion.pixels[i * 4 + 1] = value;
        occlusion.pixels[i * 4 + 2] = value;
        impostor.normal.pixels[i * 4 + 3] = impostor.color.pixels[i * 4 + 3];
    }
    // The custom values the same way: the fourth spread through a picture of its own.
    Image custom_alpha;
    if (keeps_custom) {
        custom_alpha = impostor.color;
        for (size_t i = 0; i < pixel_count; ++i) {
            const bool filled = impostor.color.pixels[i * 4 + 3] > 0;
            const std::uint8_t value = filled ? impostor.custom.pixels[i * 4 + 3] : std::uint8_t{0};
            custom_alpha.pixels[i * 4 + 0] = value;
            custom_alpha.pixels[i * 4 + 1] = value;
            custom_alpha.pixels[i * 4 + 2] = value;
            impostor.custom.pixels[i * 4 + 3] = impostor.color.pixels[i * 4 + 3];
        }
    }
    BleedColorsIntoTransparentPixels(impostor.color, frame_size / 4);
    BleedColorsIntoTransparentPixels(impostor.normal, frame_size / 4);
    BleedColorsIntoTransparentPixels(occlusion, frame_size / 4);
    for (size_t i = 0; i < pixel_count; ++i) {
        impostor.normal.pixels[i * 4 + 3] = occlusion.pixels[i * 4 + 0];
    }
    if (keeps_custom) {
        BleedColorsIntoTransparentPixels(impostor.custom, frame_size / 4);
        BleedColorsIntoTransparentPixels(custom_alpha, frame_size / 4);
        for (size_t i = 0; i < pixel_count; ++i) {
            impostor.custom.pixels[i * 4 + 3] = custom_alpha.pixels[i * 4 + 0];
        }
    }
    impostor.frames_per_side = frames_per_side;
    impostor.center = center;
    impostor.radius = radius;
}

ImpostorHandle Renderer::CreateImpostor(const Impostor& impostor) {
    if (impostor.frames_per_side < 2 || impostor.radius <= 0.0f || impostor.color.width < 2 ||
        impostor.color.width != impostor.color.height || impostor.normal.width != impostor.color.width ||
        impostor.normal.height != impostor.color.height ||
        (impostor.custom.width != 0 && (impostor.custom.width != impostor.color.width || impostor.custom.height != impostor.color.height))) {
        FatalError("Renderer::CreateImpostor: needs square color and normal (and custom) pictures of one size, 2 or more frames and a radius");
    }
    if (impl_->impostor_card.id == 0) {
        const MeshVertex corners[4] = {{{-1.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}},
                                       {{1.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}},
                                       {{1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
                                       {{-1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}}};
        const std::uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        impl_->impostor_card = CreateMesh(corners, 4, indices, 6);
    }
    if (impl_->black_texture.id == 0) {
        // What a material with custom values reads on an impostor baked without them: zeros.
        TextureOptions data_options;
        data_options.is_color = false;
        impl_->black_texture = CreateTexture(MakeSolidImage(1, 1, 0, 0, 0, 0), data_options);
    }
    TextureOptions color_options;
    color_options.is_color = true;
    color_options.coverage_cutoff = kImpostorAlphaCutoff;
    TextureOptions normal_options;
    normal_options.is_color = false;
    ImpostorData data;
    data.color = CreateTexture(impostor.color, color_options);
    data.normal = CreateTexture(impostor.normal, normal_options);
    if (impostor.custom.width != 0) {
        data.custom = CreateTexture(impostor.custom, normal_options);
    }
    data.center = impostor.center;
    data.radius = impostor.radius;
    data.frames_per_side = impostor.frames_per_side;
    impl_->impostors.push_back(data);
    ImpostorHandle handle;
    handle.id = static_cast<std::uint32_t>(impl_->impostors.size());
    return handle;
}

ImpostorHandle Renderer::CreateImpostor(const CompressedImage& color, const CompressedImage& normal, int frames_per_side,
                                        const glm::vec3& center, float radius, bool normal_alpha_is_occlusion,
                                        const CompressedImage* custom) {
    if (frames_per_side < 2 || radius <= 0.0f || color.width < 4 || color.width != color.height || normal.width != color.width ||
        normal.height != color.height || (custom != nullptr && (custom->width != color.width || custom->height != color.height))) {
        FatalError("Renderer::CreateImpostor: needs square color and normal pictures of one size, 2 or more frames and a radius");
    }
    if (impl_->impostor_card.id == 0) {
        const MeshVertex corners[4] = {{{-1.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}},
                                       {{1.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}},
                                       {{1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
                                       {{-1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}}};
        const std::uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        impl_->impostor_card = CreateMesh(corners, 4, indices, 6);
    }
    if (impl_->black_texture.id == 0) {
        // What a material with custom values reads on an impostor baked without them: zeros.
        TextureOptions data_options;
        data_options.is_color = false;
        impl_->black_texture = CreateTexture(MakeSolidImage(1, 1, 0, 0, 0, 0), data_options);
    }
    ImpostorData data;
    data.color = CreateTexture(color);
    data.normal = CreateTexture(normal);
    if (custom != nullptr) {
        data.custom = CreateTexture(*custom);
    }
    data.center = center;
    data.radius = radius;
    data.frames_per_side = frames_per_side;
    data.has_occlusion = normal_alpha_is_occlusion;
    impl_->impostors.push_back(data);
    ImpostorHandle handle;
    handle.id = static_cast<std::uint32_t>(impl_->impostors.size());
    return handle;
}

void Renderer::DestroyImpostor(ImpostorHandle impostor) {
    if (impl_->in_frame) {
        FatalError("Renderer::DestroyImpostor: do not destroy impostors between BeginFrame and EndFrame");
    }
    if (impostor.id == 0 || impostor.id > impl_->impostors.size() || impl_->impostors[impostor.id - 1].color.id == 0) {
        FatalError("Renderer::DestroyImpostor: invalid or already destroyed impostor handle");
    }
    ImpostorData& data = impl_->impostors[impostor.id - 1];
    DestroyTexture(data.color);
    DestroyTexture(data.normal);
    if (data.custom.id != 0) {
        DestroyTexture(data.custom);
    }
    data = ImpostorData{};
}

} // namespace poligon
