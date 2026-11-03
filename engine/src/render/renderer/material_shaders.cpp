// Material shaders (docs/en/shaders.md): pipelines made from a shader package's variants for
// every pass and draw path, and binding a material's values and textures for a draw. The
// engine's standard material is one of them (material_shaders[0]).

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
            info.vertex_input_state = mesh_vertex_input[kind];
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
        data.bake[0] = pipeline(bake_pass_info, vertex_shaders[kRigid], bake_fragment, SDL_GPU_CULLMODE_BACK);
        data.bake[1] = pipeline(bake_pass_info, vertex_shaders[kRigid], bake_fragment, SDL_GPU_CULLMODE_NONE);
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

void Renderer::Impl::BindMaterial(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, MeshPass mesh_pass, const Material& material,
                                  bool ao_on, const DrawUniforms& draw, const SDL_GPUTextureSamplerBinding* pass_textures) {
    const MaterialUniforms material_uniforms = MakeMaterialUniforms(material, temporal_noise_offset);
    SDL_PushGPUVertexUniformData(commands, 2, &material_uniforms, sizeof(material_uniforms));
    SDL_PushGPUFragmentUniformData(commands, 1, &material_uniforms, sizeof(material_uniforms));
    SDL_PushGPUVertexUniformData(commands, 3, &draw, sizeof(draw));
    SDL_PushGPUFragmentUniformData(commands, 2, &draw, sizeof(draw));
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
    SDL_BindGPUFragmentSamplers(pass, 0, bindings, kLitTextureSlots);
}

} // namespace poligon
