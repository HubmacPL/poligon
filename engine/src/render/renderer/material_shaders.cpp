// Material shaders (docs/en/shaders.md): pipelines made from a shader package's variants for
// every pass and draw path, and binding a material's values and textures for a draw. The
// engine's standard material is one of them (material_shaders[0]).

#include <cstring>

#include "renderer_internal.h"

namespace poligon {

SDL_GPUShader* Renderer::Impl::CreateShaderFromVariant(const ShaderVariant& variant) const {
    const SDL_GPUShaderFormat supported_formats = SDL_GetGPUShaderFormats(device);
    SDL_GPUShaderCreateInfo info{};
    if (supported_formats & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        info.code = variant.dxil.data();
        info.code_size = variant.dxil.size();
    } else if (supported_formats & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.code = variant.spirv.data();
        info.code_size = variant.spirv.size();
    } else {
        FatalError("Renderer: the graphics device accepts neither DXIL nor SPIR-V shaders");
    }
    info.entrypoint = "main";
    info.stage = variant.stage == ShaderStage::Vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = variant.sampler_count;
    info.num_storage_textures = variant.storage_texture_count;
    info.num_storage_buffers = variant.storage_buffer_count;
    info.num_uniform_buffers = variant.uniform_buffer_count;
    SDL_GPUShader* shader = SDL_CreateGPUShader(device, &info);
    if (shader == nullptr) {
        FatalSdlError(("cannot create shader " + variant.name).c_str());
    }
    return shader;
}

void Renderer::Impl::CreateMaterialPipelines(const ShaderPackage& package, MaterialShaderData& data) {
    data.package = package;
    data.alive = true;
    std::memcpy(data.parameters.data(), package.parameters.defaults.data(),
                std::min(package.parameters.defaults.size(), data.parameters.size()));
    std::vector<SDL_GPUShader*> made;
    const auto shader = [&](const char* name) -> SDL_GPUShader* {
        const ShaderVariant* variant = package.FindVariant(name);
        if (variant == nullptr) {
            return nullptr;
        }
        SDL_GPUShader* created = CreateShaderFromVariant(*variant);
        made.push_back(created);
        return created;
    };
    const auto pipeline = [&](SDL_GPUGraphicsPipelineCreateInfo info, SDL_GPUShader* vertex, SDL_GPUShader* fragment,
                              SDL_GPUCullMode cull_mode) {
        info.vertex_shader = vertex;
        info.fragment_shader = fragment;
        info.rasterizer_state.cull_mode = cull_mode;
        SDL_GPUGraphicsPipeline* created = SDL_CreateGPUGraphicsPipeline(device, &info);
        if (created == nullptr) {
            FatalSdlError(("cannot create a pipeline of material shader " + package.name).c_str());
        }
        ++data.pipeline_count;
        return created;
    };

    SDL_GPUShader* vertex_shaders[kMeshKindCount] = {shader("vertex_mesh"), shader("vertex_skinned"), shader("vertex_instanced")};
    const SDL_GPUVertexInputState* inputs = (package.flags & kShaderVertexExtra) != 0 ? mesh_vertex_input_extra : mesh_vertex_input;
    // Only what the renderer can use: the scene pass with multisampling, the scene pass after
    // the depth pass without it (MSAA is fixed when the renderer is made).
    const MeshPass scene_pass = msaa_samples > 1 ? kScenePass : kSceneAfterDepthPass;
    SDL_GPUShader* fragment_shaders[kMeshPassCount] = {};
    fragment_shaders[scene_pass] = shader(msaa_samples > 1 ? "fragment_scene" : "fragment_scene_after_depth");
    fragment_shaders[kShadowPass] = shader("fragment_shadow");
    fragment_shaders[kDepthPass] = shader("fragment_depth");
    fragment_shaders[kBlendPass] = shader("fragment_blend");
    // A standard-like material is drawn one-sided or double-sided as each Material says; both
    // cull modes are made. Shadows are drawn without culling.
    for (int kind = 0; kind < kMeshKindCount; ++kind) {
        if (vertex_shaders[kind] == nullptr) {
            continue;
        }
        for (int pass = 0; pass < kMeshPassCount; ++pass) {
            if (fragment_shaders[pass] == nullptr || (pass == kBlendPass && kind == kInstanced)) {
                continue;  // blended materials are never instanced
            }
            SDL_GPUGraphicsPipelineCreateInfo info = mesh_pass_infos[pass];
            info.vertex_input_state = inputs[kind];
            if (pass == kShadowPass) {
                data.mesh[pass][kind][0] = pipeline(info, vertex_shaders[kind], fragment_shaders[pass], SDL_GPU_CULLMODE_NONE);
                data.mesh[pass][kind][1] = data.mesh[pass][kind][0];
            } else {
                data.mesh[pass][kind][0] = pipeline(info, vertex_shaders[kind], fragment_shaders[pass], SDL_GPU_CULLMODE_BACK);
                data.mesh[pass][kind][1] = pipeline(info, vertex_shaders[kind], fragment_shaders[pass], SDL_GPU_CULLMODE_NONE);
            }
        }
    }

    // Impostors: the engine's card, the material's light.
    SDL_GPUShader* impostor_fragment = shader(msaa_samples > 1 ? "fragment_impostor" : "fragment_impostor_after_depth");
    if (impostor_fragment != nullptr) {
        SDL_GPUGraphicsPipelineCreateInfo info = mesh_pass_infos[scene_pass];
        info.vertex_input_state = mesh_vertex_input[kRigid];
        info.vertex_input_state.num_vertex_attributes = 3;  // the card's shader reads no uv1
        info.multisample_state.enable_alpha_to_coverage = false;
        data.impostor[scene_pass] = pipeline(info, impostor_vertex_shader, impostor_fragment, SDL_GPU_CULLMODE_NONE);
    }
    // Baking impostors: two pictures, no perspective, the mesh path's vertex shader.
    SDL_GPUShader* bake_fragment = shader("fragment_bake");
    if (bake_fragment != nullptr && vertex_shaders[kRigid] != nullptr) {
        SDL_GPUGraphicsPipelineCreateInfo info = bake_pass_info;
        info.vertex_input_state = inputs[kRigid];
        data.bake[0] = pipeline(info, vertex_shaders[kRigid], bake_fragment, SDL_GPU_CULLMODE_BACK);
        data.bake[1] = pipeline(info, vertex_shaders[kRigid], bake_fragment, SDL_GPU_CULLMODE_NONE);
    }
    // The water path: the mesh path's vertex shader over the single-sample scene, testing and
    // writing depth.
    SDL_GPUShader* water_fragment = shader("fragment_water");
    if (water_fragment != nullptr && vertex_shaders[kRigid] != nullptr) {
        SDL_GPUGraphicsPipelineCreateInfo info = mesh_pass_infos[kScenePass];
        info.vertex_input_state = inputs[kRigid];
        info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        info.multisample_state.enable_alpha_to_coverage = false;
        data.water = pipeline(info, vertex_shaders[kRigid], water_fragment, SDL_GPU_CULLMODE_BACK);
    }
    // The terrain path: the grid mesh's position, normal and uv; one-sided ground, shadows
    // without culling (the skirts must cast none of their own: their vertices stay up there).
    SDL_GPUShader* terrain_vertex = shader("vertex_terrain");
    if (terrain_vertex != nullptr) {
        SDL_GPUShader* terrain_fragments[kMeshPassCount] = {};
        terrain_fragments[scene_pass] = shader(msaa_samples > 1 ? "fragment_scene_terrain" : "fragment_scene_after_depth_terrain");
        terrain_fragments[kShadowPass] = shader("fragment_shadow_terrain");
        terrain_fragments[kDepthPass] = shader("fragment_depth_terrain");
        for (int pass = 0; pass < kMeshPassCount; ++pass) {
            if (terrain_fragments[pass] == nullptr) {
                continue;
            }
            SDL_GPUGraphicsPipelineCreateInfo info = mesh_pass_infos[pass];
            info.vertex_input_state = mesh_vertex_input[kRigid];
            info.vertex_input_state.num_vertex_attributes = 3;
            data.terrain[pass] = pipeline(info, terrain_vertex, terrain_fragments[pass],
                                          pass == kShadowPass ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK);
        }
    }
    for (SDL_GPUShader* created : made) {
        SDL_ReleaseGPUShader(device, created);
    }
    // The pipelines keep the code; the package keeps what binding needs.
    for (ShaderVariant& variant : data.package.variants) {
        variant.dxil.clear();
        variant.spirv.clear();
    }
}

void Renderer::Impl::ReleaseMaterialShader(MaterialShaderData& data) {
    std::vector<SDL_GPUGraphicsPipeline*> released;
    const auto release = [&](SDL_GPUGraphicsPipeline* pipeline) {
        if (pipeline != nullptr && std::find(released.begin(), released.end(), pipeline) == released.end()) {
            SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
            released.push_back(pipeline);
        }
    };
    for (auto& pass : data.mesh) {
        for (auto& kind : pass) {
            release(kind[0]);
            release(kind[1]);
        }
    }
    for (SDL_GPUGraphicsPipeline* pipeline : data.impostor) {
        release(pipeline);
    }
    release(data.bake[0]);
    release(data.bake[1]);
    for (SDL_GPUGraphicsPipeline* pipeline : data.terrain) {
        release(pipeline);
    }
    release(data.water);
    data = MaterialShaderData{};
}

// The standard material's values (standard.material.hlsl, MaterialParameters) and the engine's
// part before them.
MaterialUniforms Renderer::Impl::MakeMaterialUniforms(const Material& material, float noise_offset) {
    MaterialUniforms uniforms;
    float alpha_cutoff = material.alpha_cutoff;
    if (material.blend == BlendMode::Cutout && alpha_cutoff <= 0.0f) {
        alpha_cutoff = 0.5f;
    } else if (material.blend == BlendMode::Blend) {
        alpha_cutoff = 0.0f;  // alpha blends instead
    }
    uniforms.engine = glm::vec4(alpha_cutoff, 0.0f, 0.0f, noise_offset);
    uniforms.factors = glm::vec4(material.metallic, material.roughness, alpha_cutoff, noise_offset);
    uniforms.flags = glm::vec4(material.normal_texture.id != 0 ? 1.0f : 0.0f, material.orm_texture.id != 0 ? 1.0f : 0.0f,
                               material.occlusion_in_orm ? 1.0f : 0.0f,
                               material.double_sided ? (material.back_faces_keep_normal ? 2.0f : 1.0f) : 0.0f);
    uniforms.shading = glm::vec4(glm::clamp(material.normal_up, 0.0f, 1.0f), material.occlusion_texture.id != 0 ? 1.0f : 0.0f,
                                material.occlusion_uv_set == 1 ? 1.0f : 0.0f, glm::clamp(material.occlusion_direct, 0.0f, 1.0f));
    const float strength = glm::max(material.emissive_strength, 0.0f);
    uniforms.emissive = glm::vec4(glm::max(glm::vec3(material.emissive.r, material.emissive.g, material.emissive.b), 0.0f) * strength,
                                  material.emissive_texture.id != 0 ? 1.0f : 0.0f);
    return uniforms;
}

void Renderer::Impl::FillMaterialTextures(const Material& material, SDL_GPUTextureSamplerBinding* bindings) const {
    for (int i = 0; i < kMaterialTextureSlots; ++i) {
        bindings[i].texture = textures[white_texture.id - 1];
        bindings[i].sampler = texture_sampler;
    }
    if (material.shader.id != 0) {
        // A material shader's own, at the slots the build gave them; unset ones white.
        if (material.shader_values != nullptr) {
            for (int i = 0; i < kMaterialTextureSlots; ++i) {
                bindings[i].texture = GetTexture(material.shader_values->textures[i], white_texture);
            }
        }
        return;
    }
    // The standard material's five, in standard.material.hlsl's order.
    bindings[0].texture = GetTexture(material.texture, white_texture);
    bindings[1].texture = GetTexture(material.normal_texture, flat_normal_texture);
    bindings[2].texture = GetTexture(material.orm_texture, white_texture);
    bindings[3].texture = GetTexture(material.emissive_texture, white_texture);
    bindings[4].texture = GetTexture(material.occlusion_texture, white_texture);
}

void Renderer::Impl::FillFrameTextures(bool ao_on, SDL_GPUTextureSamplerBinding* bindings) const {
    bindings[0].texture = shadow_atlas;
    bindings[0].sampler = shadow_sampler;
    // Without spot light shadows the sun's image stands in (a depth image is needed; never read).
    bindings[1].texture = lights.shadowed_count > 0 ? lights.spot_shadow_atlas : shadow_atlas;
    bindings[1].sampler = shadow_sampler;
    bindings[2].texture = sky_radiance;
    bindings[2].sampler = cube_sampler;
    bindings[3].texture = frame_cloud_shadow;
    bindings[3].sampler = linear_clamp_sampler;
    bindings[4].texture = frame_sky_occlusion;
    bindings[4].sampler = linear_clamp_sampler;
    bindings[5].texture = ao_on ? ao_target : textures[white_texture.id - 1];
    bindings[5].sampler = clamp_sampler;
}

Uint32 Renderer::Impl::FillMaterialUniforms(const Material& material, float noise_offset, std::uint8_t* out) const {
    if (material.shader.id == 0) {
        const MaterialUniforms standard = MakeMaterialUniforms(material, noise_offset);
        std::memcpy(out, &standard, sizeof(standard));
        return static_cast<Uint32>(sizeof(standard));
    }
    // The engine's part (the cutoff and the noise offset), then the shader's MaterialParameters.
    float alpha_cutoff = material.alpha_cutoff;
    if (IsBlended(material)) {
        alpha_cutoff = 0.0f;  // alpha blends instead
    } else if (material.blend == BlendMode::Cutout && alpha_cutoff <= 0.0f) {
        alpha_cutoff = 0.5f;
    }
    const glm::vec4 engine(alpha_cutoff, 0.0f, 0.0f, noise_offset);
    std::memcpy(out, &engine, sizeof(engine));
    const MaterialShaderData& shader = ShaderOf(material);
    FillShaderParameters(shader, material.shader_values.get(), out + 16);
    return 16 + shader.package.parameters.size;
}

void Renderer::Impl::FillShaderParameters(const MaterialShaderData& shader, const MaterialShaderValues* values, std::uint8_t* out) const {
    const std::uint32_t size = shader.package.parameters.size;
    std::memcpy(out, shader.parameters.data(), size);
    if (values == nullptr || values->parameters_set == 0) {
        return;
    }
    for (std::uint32_t word = 0; word < size / 4; ++word) {
        if ((values->parameters_set >> word) & 1u) {
            std::memcpy(out + word * 4, values->parameters.data() + word * 4, 4);
        }
    }
}

DrawUniforms Renderer::Impl::MakeDrawUniforms(const Material& material) const {
    DrawUniforms draw;
    const std::uint32_t size = ShaderOf(material).package.draw_data.size;
    if (size > 0 && material.shader_values != nullptr) {
        std::memcpy(draw.data, material.shader_values->draw_data.data(), size);
        std::memcpy(draw.data + size, material.shader_values->draw_data.data(), size);
    }
    return draw;
}

DrawUniforms Renderer::Impl::MakeDrawUniforms(const DrawCommand& command) const {
    DrawUniforms draw;
    const std::uint32_t size = ShaderOf(command.material).package.draw_data.size;
    if (size > 0 && command.material.shader_values != nullptr) {
        std::memcpy(draw.data, command.material.shader_values->draw_data.data(), size);
        std::memcpy(draw.data + size, command.previous_draw_data.data(), size);
    }
    return draw;
}

std::string Renderer::Impl::FindPathProblem(const Material& material, MeshKind kind, const Mesh* mesh) const {
    const MaterialShaderData& shader = ShaderOf(material);
    const char* path_names[kMeshKindCount] = {"MATERIAL_PATH_MESH", "MATERIAL_PATH_SKINNED", "MATERIAL_PATH_INSTANCED"};
    const std::uint32_t path_bits[kMeshKindCount] = {kShaderPathMesh, kShaderPathSkinned, kShaderPathInstanced};
    const auto named = [&shader] { return "material shader '" + shader.package.name + "'"; };
    if ((shader.package.paths & path_bits[kind]) == 0) {
        return named() + " was not built for this draw path (" + path_names[kind] + " in its MATERIAL_PATHS)";
    }
    if (kind != kInstanced && material.blend == BlendMode::Blend && (shader.package.flags & (kShaderBlend | kShaderBlendOptional)) == 0) {
        return named() + " was not built for blended materials (#define MATERIAL_BLEND_OPTIONAL in it)";
    }
    if (mesh != nullptr && (shader.package.flags & kShaderVertexExtra) != 0 && mesh->extra_buffer == nullptr) {
        return named() + " reads the extra vertex stream (MATERIAL_VERTEX_EXTRA), and this mesh was made without one";
    }
    return std::string();
}

void Renderer::Impl::CheckMaterial(const char* caller, const Material& material, MeshKind kind, const Mesh* mesh) const {
    CheckMaterialValues(caller, material);
    if (material.shader.id == 0) {
        return;  // the engine's own draws everything
    }
    const std::string problem = FindPathProblem(material, kind, mesh);
    if (!problem.empty()) {
        FatalError((std::string(caller) + ": " + problem).c_str());
    }
}

std::string Renderer::FindMaterialProblem(const Material& material, MeshHandle mesh, bool skinned) const {
    if (material.shader.id >= impl_->material_shaders.size() || !impl_->material_shaders[material.shader.id].alive) {
        return "its shader is not there";
    }
    if (mesh.id == 0 || mesh.id > impl_->meshes.size()) {
        return "there is no mesh";
    }
    return impl_->FindPathProblem(material, skinned ? kSkinned : kRigid, &impl_->meshes[mesh.id - 1]);
}

void Renderer::Impl::CheckMaterialValues(const char* caller, const Material& material) const {
    if (material.shader.id >= material_shaders.size() || !material_shaders[material.shader.id].alive) {
        FatalError((std::string(caller) + ": invalid or destroyed material shader").c_str());
    }
    const auto check_texture = [&](TextureHandle texture) {
        if (texture.id > textures.size() || (texture.id != 0 && textures[texture.id - 1] == nullptr)) {
            FatalError((std::string(caller) + ": invalid or destroyed texture handle").c_str());
        }
    };
    for (const TextureHandle texture :
         {material.texture, material.normal_texture, material.orm_texture, material.emissive_texture, material.occlusion_texture}) {
        check_texture(texture);
    }
    if (material.shader_values != nullptr) {
        for (const TextureHandle texture : material.shader_values->textures) {
            check_texture(texture);
        }
        for (const TextureHandle texture : material.shader_values->vertex_textures) {
            check_texture(texture);
        }
    }
}

void Renderer::Impl::BindMaterial(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, MeshPass mesh_pass, const Material& material,
                                  bool ao_on, const DrawUniforms& draw, const SDL_GPUTextureSamplerBinding* pass_textures,
                                  const SDL_GPUTextureSamplerBinding* slot7) {
    const MaterialShaderData& shader = ShaderOf(material);
    std::uint8_t uniforms[16 + kMaterialParameterBytes] = {};
    const Uint32 uniform_size = FillMaterialUniforms(material, temporal_noise_offset, uniforms);
    SDL_PushGPUVertexUniformData(commands, 2, uniforms, uniform_size);
    SDL_PushGPUFragmentUniformData(commands, 1, uniforms, uniform_size);
    const std::uint32_t draw_size = shader.package.draw_data.size;
    SDL_PushGPUVertexUniformData(commands, 3, &draw, 32 + 2 * draw_size);
    SDL_PushGPUFragmentUniformData(commands, 2, &draw, 32 + draw_size);
    if (material.shader.id != 0) {
        // The vertex shader's textures: the material's four, then the trample map.
        SDL_GPUTextureSamplerBinding vertex_bindings[5]{};
        for (int i = 0; i < kMaxMaterialVertexTextures; ++i) {
            vertex_bindings[i].texture =
                GetTexture(material.shader_values != nullptr ? material.shader_values->vertex_textures[i] : TextureHandle{}, white_texture);
            vertex_bindings[i].sampler = texture_sampler;
        }
        vertex_bindings[4].texture = trample_texture != nullptr && trample_info.w > 0.0f ? trample_texture : no_trample_texture;
        vertex_bindings[4].sampler = linear_clamp_sampler;
        SDL_BindGPUVertexSamplers(pass, 0, vertex_bindings, 5);
    }

    SDL_GPUTextureSamplerBinding bindings[kLitTextureSlots]{};
    FillMaterialTextures(material, bindings);
    if (mesh_pass == kShadowPass || mesh_pass == kDepthPass) {
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, kMaterialTextureSlots);
        return;
    }
    FillFrameTextures(ao_on, &bindings[kMaterialTextureSlots]);
    for (int i = kMaterialTextureSlots + kFrameTextureSlots; i < kLitTextureSlots; ++i) {
        const int pass_slot = i - kMaterialTextureSlots - kFrameTextureSlots;
        if (pass_textures != nullptr && pass_textures[pass_slot].texture != nullptr) {
            bindings[i] = pass_textures[pass_slot];
        } else {
            bindings[i].texture = textures[white_texture.id - 1];
            bindings[i].sampler = texture_sampler;
        }
    }
    if ((shader.package.flags & kShaderReadsScene) != 0 && mesh_pass == kBlendPass) {
        // The scene behind the surface takes the material's last slot: the blend pass copied it
        // into the water's copy, which nothing reads after the water pass.
        bindings[kMaterialTextureSlots - 1].texture = water_scene_copy;
        bindings[kMaterialTextureSlots - 1].sampler = linear_clamp_sampler;
    }
    if (slot7 != nullptr) {
        bindings[kMaterialTextureSlots - 1] = *slot7;
    }
    SDL_BindGPUFragmentSamplers(pass, 0, bindings, kLitTextureSlots);
}

} // namespace poligon
