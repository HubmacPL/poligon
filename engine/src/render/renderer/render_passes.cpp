// Render passes of a game (docs/en/shaders.md, Level 3): pipelines made from a render pass
// package when the pass is created, runs queued by DrawRenderPass and played at their point of
// the frame (RunRenderPasses), and each pass's own images kept per view.

#include "renderer_internal.h"

#include <chrono>
#include <cstring>

#include "poligon_shaders/fullscreen_vert_dxil.h"
#include "poligon_shaders/fullscreen_vert_spirv.h"

namespace poligon {

namespace {

// The frame as pass.hlsli's PassFrameUniforms reads it.
struct RenderPassFrameUniforms {
    glm::mat4 view_projection;
    glm::mat4 inverse_view_projection;
    glm::mat4 unjittered_view_projection;
    glm::mat4 previous_view_projection;
    glm::vec4 projection_info;
    glm::vec4 camera;
    glm::vec4 sizes;
    glm::vec4 output;
    glm::vec4 sun_direction;
    glm::vec4 sun_color;
    glm::vec4 flags;
};

// The names a pass's shader may read that the engine binds.
const char* const kFrameResourceNames[] = {"scene_color", "scene_depth", "motion", "ambient_occlusion", "bloom", "exposure"};

bool IsFrameResource(const std::string& name) {
    for (const char* resource : kFrameResourceNames) {
        if (name == resource) {
            return true;
        }
    }
    return false;
}

SDL_GPUTextureFormat ToSdlFormat(RenderPassFormat format) {
    switch (format) {
    case RenderPassFormat::Rgba8:
        return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    case RenderPassFormat::Rgba16Float:
        return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    case RenderPassFormat::Rg16Float:
        return SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
    case RenderPassFormat::R16Float:
        return SDL_GPU_TEXTUREFORMAT_R16_FLOAT;
    case RenderPassFormat::R32Float:
        return SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    }
    return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
}

bool RunsAtDrawnSize(RenderPassPoint point) { return point <= RenderPassPoint::AfterBlend; }
bool RunsAfterToneMapping(RenderPassPoint point) { return point >= RenderPassPoint::AfterToneMapping; }

SDL_GPUColorTargetBlendState ToBlendState(RenderPassBlend blend) {
    SDL_GPUColorTargetBlendState state{};
    if (blend == RenderPassBlend::Replace) {
        return state;
    }
    state.enable_blend = true;
    state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    state.src_color_blendfactor = blend == RenderPassBlend::Add ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    state.dst_color_blendfactor = blend == RenderPassBlend::Add ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    // The image's own alpha stays as it is.
    state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    return state;
}

} // namespace

std::string Renderer::Impl::CreateRenderPassPipelines(const RenderPassDesc& desc, RenderPassData& data) {
    const ShaderPackage& package = *data.package;
    const std::uint32_t kind = package.paths;
    data.desc = desc;
    data.desc.shader = data.package.get();
    // Which target each output writes (-1: the scene).
    for (const RenderPassOutput& output : desc.outputs) {
        int index = -1;
        if (output.target != "scene") {
            for (size_t t = 0; t < desc.targets.size(); ++t) {
                if (desc.targets[t].name == output.target) {
                    index = static_cast<int>(t);
                }
            }
            if (index < 0) {
                return "output '" + output.target + "' is neither \"scene\" nor one of the pass's targets";
            }
        }
        for (int earlier : data.output_targets) {
            if (earlier == index) {
                return "output '" + output.target + "' is written twice";
            }
        }
        data.output_targets.push_back(index);
    }
    // The size of what the outputs write must agree (the scene's is scale 1).
    float output_scale = -1.0f;
    for (int index : data.output_targets) {
        const float scale = index < 0 ? 1.0f : desc.targets[static_cast<size_t>(index)].scale;
        if (output_scale >= 0.0f && scale != output_scale) {
            return "the outputs' images differ in size (scale); one draw writes images of one size";
        }
        output_scale = scale;
    }
    const bool writes_scene = std::find(data.output_targets.begin(), data.output_targets.end(), -1) != data.output_targets.end();
    data.writes_scene = writes_scene;
    // A mesh pass tests (and with PASS_WRITES_DEPTH writes) the scene's depth where its images
    // have the drawn size.
    data.uses_depth = kind == kShaderPassMesh && RunsAtDrawnSize(desc.point) && output_scale == 1.0f;
    if ((package.flags & kShaderPassWritesDepth) != 0 && (desc.point != RenderPassPoint::AfterOpaque || !data.uses_depth)) {
        return "PASS_WRITES_DEPTH needs RenderPassPoint::AfterOpaque and outputs of the drawn size (scale 1)";
    }

    // Textures: what each name is.
    data.texture_sources.clear();
    data.reads_bloom = false;
    data.reads_exposure = false;
    for (const ShaderTexture& texture : package.textures) {
        RenderPassData::TextureSource source;
        source.slot = texture.slot;
        source.storage = texture.kind == ShaderTextureKind::StorageTexture2D;
        for (size_t t = 0; t < desc.targets.size(); ++t) {
            if (texture.name == desc.targets[t].name) {
                source.target = static_cast<int>(t);
            } else if (texture.name == desc.targets[t].name + "_history") {
                if (!desc.targets[t].history) {
                    return "texture '" + texture.name + "': target '" + desc.targets[t].name + "' keeps no history (RenderPassTarget::history)";
                }
                source.target = static_cast<int>(t);
                source.history = true;
            }
        }
        if (IsFrameResource(texture.name)) {
            source.frame = texture.name;
            if ((texture.name == "bloom" || texture.name == "exposure") && desc.point < RenderPassPoint::BeforeToneMapping) {
                return "texture '" + texture.name + "' is given from RenderPassPoint::BeforeToneMapping on (it is made after TAA)";
            }
            data.reads_bloom = data.reads_bloom || texture.name == "bloom";
            data.reads_exposure = data.reads_exposure || texture.name == "exposure";
        }
        const bool engine_bound = source.target >= 0 || !source.frame.empty();
        if (engine_bound && texture.kind != ShaderTextureKind::Texture2D && !source.storage) {
            return "texture '" + texture.name + "' is bound by the engine and must be a Texture2D";
        }
        if (source.storage) {
            if (source.target < 0 || source.history) {
                return "storage texture '" + texture.name + "' must name one of the pass's targets";
            }
            const SDL_GPUTextureFormat format = ToSdlFormat(desc.targets[static_cast<size_t>(source.target)].format);
            if (!SDL_GPUTextureSupportsFormat(device, format, SDL_GPU_TEXTURETYPE_2D,
                                              SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE)) {
                return "target '" + texture.name + "': its format cannot be written by a compute shader on this device";
            }
        } else if (source.target >= 0 && !source.history) {
            for (int index : data.output_targets) {
                if (index == source.target) {
                    return "texture '" + texture.name + "' is also an output: an image is read through NAME_history while it is written";
                }
            }
        }
        data.texture_sources.push_back(source);
    }
    for (const RenderPassData::TextureSource& source : data.texture_sources) {
        if (source.storage) {
            for (const RenderPassData::TextureSource& other : data.texture_sources) {
                if (!other.storage && other.target == source.target && !other.history) {
                    return "target '" + desc.targets[static_cast<size_t>(source.target)].name + "' is both written and read";
                }
            }
        }
    }

    // Pipelines, now and never at the first draw.
    const auto shader = [&](const char* name) -> SDL_GPUShader* {
        const ShaderVariant* variant = package.FindVariant(name);
        if (variant == nullptr) {
            return nullptr;
        }
        return CreateShaderFromVariant(*variant);
    };
    if (kind == kShaderPassCompute) {
        const ShaderVariant* variant = package.FindVariant("compute");
        if (variant == nullptr) {
            return "the package has no compute stage";
        }
        SDL_GPUComputePipelineCreateInfo info{};
        const SDL_GPUShaderFormat supported_formats = SDL_GetGPUShaderFormats(device);
        if (supported_formats & SDL_GPU_SHADERFORMAT_DXIL) {
            info.format = SDL_GPU_SHADERFORMAT_DXIL;
            info.code = variant->dxil.data();
            info.code_size = variant->dxil.size();
        } else {
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
            info.code = variant->spirv.data();
            info.code_size = variant->spirv.size();
        }
        info.entrypoint = "main";
        info.num_samplers = variant->sampler_count;
        info.num_readwrite_storage_textures = variant->storage_texture_count;
        info.num_uniform_buffers = variant->uniform_buffer_count;
        info.threadcount_x = variant->threads[0];
        info.threadcount_y = variant->threads[1];
        info.threadcount_z = variant->threads[2];
        data.compute_pipeline = SDL_CreateGPUComputePipeline(device, &info);
        if (data.compute_pipeline == nullptr) {
            FatalSdlError(("cannot create the compute pipeline of render pass " + package.name).c_str());
        }
        data.threads[0] = variant->threads[0];
        data.threads[1] = variant->threads[1];
        data.pipeline_count = 1;
        return std::string();
    }
    data.fragment_shader = shader("fragment");
    if (data.fragment_shader == nullptr) {
        return "the package has no fragment stage";
    }
    if (kind == kShaderPassMesh) {
        data.vertex_shader = shader("vertex");
        if (data.vertex_shader == nullptr) {
            return "the package has no vertex stage";
        }
    } else {
        data.vertex_shader = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, kFullscreenVertDxil, sizeof(kFullscreenVertDxil),
                                          kFullscreenVertSpirv, sizeof(kFullscreenVertSpirv));
    }
    SDL_GPUColorTargetDescription colors[kMaxRenderPassOutputs]{};
    for (size_t o = 0; o < data.output_targets.size(); ++o) {
        const int index = data.output_targets[o];
        colors[o].format = index < 0 ? (RunsAfterToneMapping(desc.point) ? kOutputFormat : kSceneFormat)
                                     : ToSdlFormat(desc.targets[static_cast<size_t>(index)].format);
        colors[o].blend_state = ToBlendState(desc.outputs[o].blend);
    }
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = data.vertex_shader;
    info.fragment_shader = data.fragment_shader;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = kind == kShaderPassMesh && !desc.double_sided ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = colors;
    info.target_info.num_color_targets = static_cast<Uint32>(data.output_targets.size());
    if (kind == kShaderPassMesh) {
        info.vertex_input_state = mesh_vertex_input[kRigid];
    }
    if (data.uses_depth) {
        // Reversed depth: nearer is greater.
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = (package.flags & kShaderPassWritesDepth) != 0;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = kDepthFormat;
    }
    data.pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    if (data.pipeline == nullptr) {
        FatalSdlError(("cannot create the pipeline of render pass " + package.name).c_str());
    }
    data.pipeline_count = 1;
    return std::string();
}

void Renderer::Impl::ReleaseRenderPass(RenderPassData& data) {
    if (!data.alive) {
        return;
    }
    for (auto& [view, images] : data.views) {
        ReleaseRenderPassView(images);
    }
    data.views.clear();
    if (data.pipeline != nullptr) {
        SDL_ReleaseGPUGraphicsPipeline(device, data.pipeline);
    }
    if (data.compute_pipeline != nullptr) {
        SDL_ReleaseGPUComputePipeline(device, data.compute_pipeline);
    }
    for (SDL_GPUShader* shader : {data.vertex_shader, data.fragment_shader}) {
        if (shader != nullptr) {
            SDL_ReleaseGPUShader(device, shader);
        }
    }
    data.pipeline = nullptr;
    data.compute_pipeline = nullptr;
    data.vertex_shader = nullptr;
    data.fragment_shader = nullptr;
    data.alive = false;
}

void Renderer::Impl::ReleaseRenderPassView(RenderPassViewImages& images) {
    for (RenderPassViewImages::Target& target : images.targets) {
        for (SDL_GPUTexture*& texture : target.textures) {
            if (texture != nullptr) {
                ReleaseTrackedTexture(device, texture);
                texture = nullptr;
            }
        }
        if (target.texture_id != 0) {
            textures[target.texture_id - 1] = nullptr;
        }
    }
    if (images.scene_copy != nullptr) {
        ReleaseTrackedTexture(device, images.scene_copy);
        images.scene_copy = nullptr;
    }
}

glm::ivec2 Renderer::Impl::RenderPassBaseSize(RenderPassPoint point, bool taa_on) const {
    if (RunsAtDrawnSize(point) || (point == RenderPassPoint::BeforeToneMapping && !taa_on)) {
        return {render_width, render_height};
    }
    return {config.width, config.height};
}

RenderPassViewImages& Renderer::Impl::RenderPassView(RenderPassData& data, bool taa_on) {
    RenderPassViewImages& images = data.views[active_target];
    const glm::ivec2 base = RenderPassBaseSize(data.desc.point, taa_on);
    images.targets.resize(data.desc.targets.size());
    const bool compute = data.package->paths == kShaderPassCompute;
    for (size_t t = 0; t < data.desc.targets.size(); ++t) {
        const RenderPassTarget& wanted = data.desc.targets[t];
        RenderPassViewImages::Target& target = images.targets[t];
        const int width = std::max(1, static_cast<int>(std::lround(static_cast<float>(base.x) * wanted.scale)));
        const int height = std::max(1, static_cast<int>(std::lround(static_cast<float>(base.y) * wanted.scale)));
        if (target.textures[0] != nullptr && target.width == width && target.height == height) {
            continue;
        }
        for (SDL_GPUTexture*& texture : target.textures) {
            if (texture != nullptr) {
                ReleaseTrackedTexture(device, texture);
                texture = nullptr;
            }
        }
        SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        if (compute) {
            usage |= SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
        }
        const int copies = wanted.history ? 2 : 1;
        for (int c = 0; c < copies; ++c) {
            target.textures[c] = CreateTarget(ToSdlFormat(wanted.format), usage, width, height, SDL_GPU_SAMPLECOUNT_1, nullptr,
                                              "render pass image");
        }
        target.width = width;
        target.height = height;
        target.current = 0;
        target.fresh = true;  // cleared before its first use
        images.history_valid = false;
        if (target.texture_id != 0) {
            textures[target.texture_id - 1] = target.textures[0];
            texture_sizes[target.texture_id - 1] = glm::vec2(static_cast<float>(width), static_cast<float>(height));
        }
    }
    return images;
}

void Renderer::Impl::UploadRenderPassInstances(SDL_GPUCommandBuffer* commands) {
    render_pass_instance_data.clear();
    for (std::vector<RenderPassRun>& runs : render_pass_runs) {
        for (RenderPassRun& run : runs) {
            run.first_instance = static_cast<Uint32>(render_pass_instance_data.size());
            render_pass_instance_data.insert(render_pass_instance_data.end(), run.instances.begin(), run.instances.end());
        }
    }
    UploadDynamicBuffer(device, commands, render_pass_instance_data.data(),
                        static_cast<Uint32>(render_pass_instance_data.size() * sizeof(glm::mat4)), render_pass_instances);
}

bool Renderer::Impl::RenderPassesNeedDepth() const {
    for (const std::vector<RenderPassRun>& runs : render_pass_runs) {
        for (const RenderPassRun& run : runs) {
            const RenderPassData& data = render_passes[run.pass];
            if (data.uses_depth) {
                return true;
            }
            for (const RenderPassData::TextureSource& source : data.texture_sources) {
                if (source.frame == "scene_depth") {
                    return true;
                }
            }
        }
    }
    return false;
}

void Renderer::Impl::RunRenderPasses(FrameContext& frame, RenderPassPoint point) {
    std::vector<RenderPassRun>& runs = render_pass_runs[static_cast<size_t>(point)];
    if (runs.empty()) {
        return;
    }
    SDL_GPUCommandBuffer* commands = frame.commands;
    const bool before_taa = RunsAtDrawnSize(point);
    // The scene's color at this point, and its depth.
    SDL_GPUTexture* scene = RunsAfterToneMapping(point) ? output_target : frame.scene_image;
    const glm::ivec2 scene_size = RenderPassBaseSize(point, frame.taa_on);
    SDL_GPUTexture* motion = frame.taa_on ? motion_target : textures[black_texture.id - 1];
    SDL_GPUTexture* white = frame.white;

    RenderPassFrameUniforms uniforms;
    uniforms.view_projection = before_taa ? frame.view_projection : frame.unshifted_view_projection;
    uniforms.inverse_view_projection = glm::inverse(uniforms.view_projection);
    uniforms.unjittered_view_projection = frame.unshifted_view_projection;
    uniforms.previous_view_projection = frame.previous_view_projection;
    uniforms.projection_info = frame.projection_info;
    uniforms.camera = glm::vec4(glm::vec3(camera.position), environment.wind_time);
    uniforms.output = glm::vec4(frame.output_width, frame.output_height, frame.jitter_pixels);
    uniforms.sun_direction = glm::vec4(frame.light_direction, static_cast<float>(frame.frame_number));
    uniforms.sun_color = glm::vec4(light.color.r, light.color.g, light.color.b, frame.taa_on ? 1.0f : 0.0f);

    for (RenderPassRun& run : runs) {
        RenderPassData& data = render_passes[run.pass];
        if (!data.alive) {
            continue;
        }
        const ShaderPackage& package = *data.package;
        const std::uint32_t kind = package.paths;
        RenderPassViewImages& images = RenderPassView(data, frame.taa_on);
        // Once per frame and view: the histories move on.
        if (images.last_submission != submission_count) {
            const bool continues = images.last_submission + 1 == submission_count || images.last_submission == submission_count;
            images.history_valid = images.history_valid && continues && !frame.camera_cut;
            for (size_t t = 0; t < images.targets.size(); ++t) {
                RenderPassViewImages::Target& target = images.targets[t];
                target.cleared_this_frame = false;
                if (data.desc.targets[t].history && images.last_submission != kNoSubmission) {
                    target.current = 1 - target.current;
                    if (target.texture_id != 0) {
                        textures[target.texture_id - 1] = target.textures[target.current];
                    }
                }
            }
            if (images.last_submission == kNoSubmission) {
                images.history_valid = false;
            }
            images.last_submission = submission_count;
        }
        // Images made this frame start at zero, histories too.
        for (RenderPassViewImages::Target& target : images.targets) {
            if (!target.fresh) {
                continue;
            }
            for (SDL_GPUTexture* texture : target.textures) {
                if (texture == nullptr) {
                    continue;
                }
                SDL_GPUColorTargetInfo clear{};
                clear.texture = texture;
                clear.load_op = SDL_GPU_LOADOP_CLEAR;
                clear.store_op = SDL_GPU_STOREOP_STORE;
                SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &clear, 1, nullptr));
            }
            target.fresh = false;
        }

        // The size of what this run writes: its first output's (compute: its first storage image's).
        glm::ivec2 size = scene_size;
        if (!data.output_targets.empty() && data.output_targets[0] >= 0) {
            const RenderPassViewImages::Target& first = images.targets[static_cast<size_t>(data.output_targets[0])];
            size = {first.width, first.height};
        }
        for (const RenderPassData::TextureSource& source : data.texture_sources) {
            if (source.storage) {
                const RenderPassViewImages::Target& first = images.targets[static_cast<size_t>(source.target)];
                size = {first.width, first.height};
                break;
            }
        }
        uniforms.sizes = glm::vec4(static_cast<float>(size.x), static_cast<float>(size.y), frame.width, frame.height);
        uniforms.flags = glm::vec4(images.history_valid ? 1.0f : 0.0f, static_cast<float>(run.first_instance), 0.0f, 0.0f);

        // What the shader reads of the scene while the pass writes it: a copy.
        SDL_GPUTexture* scene_read = scene;
        bool reads_scene = false;
        bool reads_depth = false;
        for (const RenderPassData::TextureSource& source : data.texture_sources) {
            reads_scene = reads_scene || source.frame == "scene_color";
            reads_depth = reads_depth || source.frame == "scene_depth";
        }
        if (reads_scene && data.writes_scene) {
            SDL_GPUTexture* copy = nullptr;
            if (before_taa) {
                copy = water_scene_copy;
            } else {
                const SDL_GPUTextureFormat format = RunsAfterToneMapping(point) ? kOutputFormat : kSceneFormat;
                if (images.scene_copy == nullptr || images.copy_size != scene_size || images.copy_format != format) {
                    if (images.scene_copy != nullptr) {
                        ReleaseTrackedTexture(device, images.scene_copy);
                    }
                    images.scene_copy = CreateTarget(format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                                     scene_size.x, scene_size.y, SDL_GPU_SAMPLECOUNT_1, nullptr, "render pass scene copy");
                    images.copy_size = scene_size;
                    images.copy_format = format;
                }
                copy = images.scene_copy;
            }
            SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(commands);
            SDL_GPUTextureLocation from{};
            from.texture = scene;
            SDL_GPUTextureLocation to{};
            to.texture = copy;
            SDL_CopyGPUTextureToTexture(copy_pass, &from, &to, static_cast<Uint32>(scene_size.x), static_cast<Uint32>(scene_size.y), 1, false);
            SDL_EndGPUCopyPass(copy_pass);
            scene_read = copy;
        }
        // The depth as a texture while it is also the pass's depth target: a copy.
        SDL_GPUTexture* depth_read = prepass_depth;
        if (reads_depth && data.uses_depth) {
            SDL_GPUTextureSamplerBinding depth_binding{};
            depth_binding.texture = prepass_depth;
            depth_binding.sampler = clamp_sampler;
            const glm::vec4 no_uniforms(0.0f);
            DrawFullscreenPass(commands, water_depth_copy, false, depth_copy_pipeline, &depth_binding, 1, &no_uniforms, sizeof(no_uniforms));
            depth_read = water_depth_copy;
        }

        if (data.reads_exposure) {
            UpdateExposureImage(frame);
        }
        // Sampled textures by slot.
        SDL_GPUTextureSamplerBinding bindings[kMaxRenderPassTextures]{};
        SDL_GPUTexture* storage[kMaxRenderPassStorageTextures]{};
        Uint32 sampled_count = 0;
        Uint32 storage_count = 0;
        for (const RenderPassData::TextureSource& source : data.texture_sources) {
            if (source.storage) {
                storage[source.slot] = images.targets[static_cast<size_t>(source.target)].textures[0];
                storage_count = std::max(storage_count, static_cast<Uint32>(source.slot) + 1u);
                continue;
            }
            SDL_GPUTextureSamplerBinding& binding = bindings[source.slot];
            binding.sampler = linear_clamp_sampler;
            if (source.frame == "scene_color") {
                binding.texture = scene_read;
            } else if (source.frame == "scene_depth") {
                binding.texture = depth_read;
                binding.sampler = clamp_sampler;
            } else if (source.frame == "motion") {
                binding.texture = motion;
                binding.sampler = clamp_sampler;
            } else if (source.frame == "ambient_occlusion") {
                binding.texture = frame.ao_on ? ao_target : white;
            } else if (source.frame == "bloom") {
                binding.texture = bloom_levels.front().texture;
            } else if (source.frame == "exposure") {
                binding.texture = exposure_image;
                binding.sampler = clamp_sampler;
            } else if (source.target >= 0) {
                const RenderPassViewImages::Target& target = images.targets[static_cast<size_t>(source.target)];
                binding.texture = source.history ? target.textures[1 - target.current] : target.textures[target.current];
            } else {
                binding.texture = white;
                for (const auto& [slot, texture] : run.textures) {
                    if (slot == source.slot && texture.id != 0 && texture.id <= textures.size() && textures[texture.id - 1] != nullptr) {
                        binding.texture = textures[texture.id - 1];
                    }
                }
            }
            sampled_count = std::max(sampled_count, static_cast<Uint32>(source.slot) + 1u);
        }
        static const std::uint8_t kNoParameters[16] = {};
        const void* parameter_data = run.parameters.empty() ? kNoParameters : run.parameters.data();
        const Uint32 parameter_size = run.parameters.empty() ? 16u : static_cast<Uint32>(run.parameters.size());

        if (kind == kShaderPassCompute) {
            SDL_GPUStorageTextureReadWriteBinding writes[kMaxRenderPassStorageTextures]{};
            for (Uint32 s = 0; s < storage_count; ++s) {
                writes[s].texture = storage[s];
            }
            SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(commands, writes, storage_count, nullptr, 0);
            if (pass == nullptr) {
                FatalSdlError("cannot begin a render pass's compute pass");
            }
            SDL_BindGPUComputePipeline(pass, data.compute_pipeline);
            if (sampled_count > 0) {
                SDL_BindGPUComputeSamplers(pass, 0, bindings, sampled_count);
            }
            SDL_PushGPUComputeUniformData(commands, 0, &uniforms, sizeof(uniforms));
            SDL_PushGPUComputeUniformData(commands, 1, parameter_data, parameter_size);
            glm::ivec3 groups = run.groups;
            if (groups.x <= 0 || groups.y <= 0 || groups.z <= 0) {
                groups = glm::ivec3((size.x + static_cast<int>(data.threads[0]) - 1) / static_cast<int>(data.threads[0]),
                                    (size.y + static_cast<int>(data.threads[1]) - 1) / static_cast<int>(data.threads[1]), 1);
            }
            SDL_DispatchGPUCompute(pass, static_cast<Uint32>(groups.x), static_cast<Uint32>(groups.y), static_cast<Uint32>(groups.z));
            SDL_EndGPUComputePass(pass);
            continue;
        }

        SDL_GPUColorTargetInfo colors[kMaxRenderPassOutputs]{};
        for (size_t o = 0; o < data.output_targets.size(); ++o) {
            const int index = data.output_targets[o];
            colors[o].store_op = SDL_GPU_STOREOP_STORE;
            colors[o].load_op = SDL_GPU_LOADOP_LOAD;
            if (index < 0) {
                colors[o].texture = scene;
                continue;
            }
            RenderPassViewImages::Target& target = images.targets[static_cast<size_t>(index)];
            colors[o].texture = target.textures[target.current];
            if (data.desc.targets[static_cast<size_t>(index)].clear && !target.cleared_this_frame) {
                colors[o].load_op = SDL_GPU_LOADOP_CLEAR;
            }
            target.cleared_this_frame = true;
        }
        SDL_GPUDepthStencilTargetInfo depth_info{};
        depth_info.texture = prepass_depth;
        depth_info.load_op = SDL_GPU_LOADOP_LOAD;
        depth_info.store_op = SDL_GPU_STOREOP_STORE;
        depth_info.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth_info.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, colors, static_cast<Uint32>(data.output_targets.size()),
                                                         data.uses_depth ? &depth_info : nullptr);
        if (pass == nullptr) {
            FatalSdlError("cannot begin a render pass");
        }
        SDL_BindGPUGraphicsPipeline(pass, data.pipeline);
        if (sampled_count > 0) {
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, sampled_count);
        }
        SDL_PushGPUFragmentUniformData(commands, 0, &uniforms, sizeof(uniforms));
        SDL_PushGPUFragmentUniformData(commands, 1, parameter_data, parameter_size);
        if (kind == kShaderPassMesh) {
            SDL_PushGPUVertexUniformData(commands, 0, &uniforms, sizeof(uniforms));
            SDL_PushGPUVertexUniformData(commands, 1, parameter_data, parameter_size);
            const Mesh& mesh = meshes[run.mesh.id - 1];
            SDL_BindGPUVertexStorageBuffers(pass, 0, &render_pass_instances.buffer, 1);
            SDL_GPUBufferBinding vertex_binding{};
            vertex_binding.buffer = mesh.vertex_buffer;
            SDL_BindGPUVertexBuffers(pass, 0, &vertex_binding, 1);
            SDL_GPUBufferBinding index_binding{};
            index_binding.buffer = mesh.index_buffer;
            SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_DrawGPUIndexedPrimitives(pass, mesh.index_count, static_cast<Uint32>(run.instances.size()), 0, 0, 0);
        } else {
            SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        }
        SDL_EndGPURenderPass(pass);
    }
    // Every image written here holds this frame from now on.
    for (RenderPassRun& run : runs) {
        RenderPassData& data = render_passes[run.pass];
        if (data.alive) {
            data.views[active_target].history_valid = true;
        }
    }
}

// --- Renderer's calls ---

RenderPassHandle Renderer::CreateRenderPass(const RenderPassDesc& desc, std::string& error) {
    if (impl_->in_frame) {
        FatalError("Renderer::CreateRenderPass: call it outside BeginFrame/EndFrame");
    }
    if (desc.shader == nullptr) {
        error = "RenderPassDesc::shader is not set";
        return RenderPassHandle{};
    }
    const ShaderPackage& package = *desc.shader;
    if (package.kind != ShaderPackageKind::RenderPass) {
        error = "shader package '" + package.name + "' is not a render pass shader";
        return RenderPassHandle{};
    }
    if (package.contract_major != kShaderContractMajor) {
        error = "shader package '" + package.name + "' was built for shader contract " + std::to_string(package.contract_major) +
                ", this engine has " + std::to_string(kShaderContractMajor);
        return RenderPassHandle{};
    }
    const std::uint32_t outputs = (package.flags >> kShaderPassOutputShift) & 0xFu;
    if (package.paths == kShaderPassCompute ? !desc.outputs.empty() : desc.outputs.size() != outputs) {
        error = "render pass '" + package.name + "': its shader writes " + std::to_string(outputs) + " outputs, RenderPassDesc::outputs names " +
                std::to_string(desc.outputs.size()) + (package.paths == kShaderPassCompute ? " (a compute pass names none)" : "");
        return RenderPassHandle{};
    }
    for (size_t t = 0; t < desc.targets.size(); ++t) {
        const RenderPassTarget& target = desc.targets[t];
        if (target.name.empty() || target.name == "scene" || IsFrameResource(target.name) || !(target.scale > 0.0f && target.scale <= 4.0f)) {
            error = "render pass '" + package.name + "': target '" + target.name +
                    "' needs a name of its own (not \"scene\" or a frame resource) and a scale above 0 and at most 4";
            return RenderPassHandle{};
        }
        for (size_t other = 0; other < t; ++other) {
            if (desc.targets[other].name == target.name) {
                error = "render pass '" + package.name + "': two targets are called '" + target.name + "'";
                return RenderPassHandle{};
            }
        }
    }
    if (impl_->black_texture.id == 0) {
        TextureOptions data_options;
        data_options.is_color = false;
        impl_->black_texture = CreateTexture(MakeSolidImage(1, 1, 0, 0, 0, 0), data_options);
    }
    const auto start = std::chrono::steady_clock::now();
    impl_->render_passes.push_back(RenderPassData{});
    RenderPassData& data = impl_->render_passes.back();
    data.package = std::make_unique<ShaderPackage>(package);
    data.alive = true;
    const std::string problem = impl_->CreateRenderPassPipelines(desc, data);
    if (!problem.empty()) {
        impl_->ReleaseRenderPass(data);
        error = "render pass '" + package.name + "': " + problem;
        return RenderPassHandle{};
    }
    data.create_milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    RenderPassHandle handle;
    handle.id = static_cast<std::uint32_t>(impl_->render_passes.size() - 1);
    handle.package = data.package.get();
    return handle;
}

void Renderer::DestroyRenderPass(RenderPassHandle pass) {
    if (impl_->in_frame) {
        FatalError("Renderer::DestroyRenderPass: call it outside BeginFrame/EndFrame");
    }
    if (pass.id == 0 || pass.id >= impl_->render_passes.size() || !impl_->render_passes[pass.id].alive) {
        FatalError("Renderer::DestroyRenderPass: invalid or destroyed render pass handle");
    }
    // Frames still on their way may use its pipeline and images.
    SDL_WaitForGPUIdle(impl_->device);
    impl_->ReleaseRenderPass(impl_->render_passes[pass.id]);
}

void Renderer::DrawRenderPass(const RenderPassCall& call) {
    if (!impl_->in_frame) {
        FatalError("Renderer::DrawRenderPass: call BeginFrame first");
    }
    const RenderPassHandle pass = call.pass;
    if (pass.id == 0 || pass.id >= impl_->render_passes.size() || !impl_->render_passes[pass.id].alive) {
        FatalError("Renderer::DrawRenderPass: invalid or destroyed render pass handle");
    }
    const RenderPassData& data = impl_->render_passes[pass.id];
    const ShaderPackage& package = *data.package;
    // Every texture the game gives must be set.
    for (const RenderPassData::TextureSource& source : data.texture_sources) {
        if (source.storage || source.target >= 0 || !source.frame.empty()) {
            continue;
        }
        bool set = false;
        for (const auto& [slot, texture] : call.textures) {
            set = set || slot == source.slot;
        }
        if (!set) {
            for (const ShaderTexture& texture : package.textures) {
                if (texture.slot == source.slot && texture.kind != ShaderTextureKind::StorageTexture2D) {
                    FatalError(("Renderer::DrawRenderPass: render pass '" + package.name + "' reads texture '" + texture.name +
                                "', which the call does not set (RenderPassCall::SetTexture)")
                                   .c_str());
                }
            }
        }
    }
    RenderPassRun run;
    run.pass = pass.id;
    run.parameters = call.parameters;
    run.textures = call.textures;
    run.groups = call.groups;
    if (package.paths == kShaderPassMesh) {
        if (call.mesh.id == 0 || call.mesh.id > impl_->meshes.size() || call.transforms == nullptr || call.instance_count <= 0) {
            FatalError(("Renderer::DrawRenderPass: mesh pass '" + package.name + "' needs a mesh and at least one transform").c_str());
        }
        run.mesh = call.mesh;
        // Relative to the camera, as everything is drawn.
        const glm::vec3 shift(call.origin - impl_->origin);
        run.instances.assign(call.transforms, call.transforms + call.instance_count);
        for (glm::mat4& transform : run.instances) {
            transform[3] += glm::vec4(shift, 0.0f);
        }
    }
    impl_->render_pass_runs[static_cast<size_t>(data.desc.point)].push_back(std::move(run));
}

TextureHandle Renderer::GetRenderPassTexture(RenderPassHandle pass, const char* target, RenderTargetHandle view) {
    if (impl_->in_frame) {
        FatalError("Renderer::GetRenderPassTexture: call it outside BeginFrame/EndFrame");
    }
    if (pass.id == 0 || pass.id >= impl_->render_passes.size() || !impl_->render_passes[pass.id].alive) {
        FatalError("Renderer::GetRenderPassTexture: invalid or destroyed render pass handle");
    }
    Impl& impl = *impl_;
    RenderPassData& data = impl.render_passes[pass.id];
    int index = -1;
    for (size_t t = 0; t < data.desc.targets.size(); ++t) {
        if (data.desc.targets[t].name == target) {
            index = static_cast<int>(t);
        }
    }
    if (index < 0) {
        FatalError(("Renderer::GetRenderPassTexture: render pass '" + data.package->name + "' has no target '" + target + "'").c_str());
    }
    // The view's images, made now if the pass has not run in it yet.
    if (view.id != 0) {
        if (view.id > impl.render_targets.size() || !impl.render_targets[view.id - 1].alive) {
            FatalError("Renderer::GetRenderPassTexture: invalid or destroyed render target handle");
        }
        impl.SwapView(impl.render_targets[view.id - 1].view);
        impl.active_target = view.id;
    }
    RenderPassViewImages& images = impl.RenderPassView(data, impl.post.temporal_aa);
    if (view.id != 0) {
        impl.SwapView(impl.render_targets[view.id - 1].view);
        impl.active_target = 0;
    }
    RenderPassViewImages::Target& image = images.targets[static_cast<size_t>(index)];
    if (image.texture_id == 0) {
        impl.textures.push_back(image.textures[image.current]);
        impl.texture_layers.push_back(0);
        impl.texture_sizes.push_back(glm::vec2(static_cast<float>(image.width), static_cast<float>(image.height)));
        image.texture_id = static_cast<std::uint32_t>(impl.textures.size());
    }
    TextureHandle handle;
    handle.id = image.texture_id;
    return handle;
}

Renderer::RenderPassInfo Renderer::GetRenderPassInfo(RenderPassHandle pass) const {
    RenderPassInfo info;
    if (pass.id < impl_->render_passes.size()) {
        info.pipeline_count = impl_->render_passes[pass.id].pipeline_count;
        info.create_milliseconds = impl_->render_passes[pass.id].create_milliseconds;
    }
    return info;
}

} // namespace poligon
