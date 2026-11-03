// Shaders and graphics pipelines, made once when the renderer starts.

#include "renderer_internal.h"

#include "poligon_shaders/standard_material_package.h"

#include "poligon_shaders/bloom_down_frag_dxil.h"
#include "poligon_shaders/bloom_down_frag_spirv.h"
#include "poligon_shaders/bloom_up_frag_dxil.h"
#include "poligon_shaders/bloom_up_frag_spirv.h"
#include "poligon_shaders/cloud_shadow_frag_dxil.h"
#include "poligon_shaders/cloud_shadow_frag_spirv.h"
#include "poligon_shaders/clouds_composite_frag_dxil.h"
#include "poligon_shaders/clouds_composite_frag_spirv.h"
#include "poligon_shaders/clouds_resolve_frag_dxil.h"
#include "poligon_shaders/clouds_resolve_frag_spirv.h"
#include "poligon_shaders/sky_capture_frag_dxil.h"
#include "poligon_shaders/sky_capture_frag_spirv.h"
#include "poligon_shaders/sky_prefilter_frag_dxil.h"
#include "poligon_shaders/sky_prefilter_frag_spirv.h"
#include "poligon_shaders/clouds_frag_dxil.h"
#include "poligon_shaders/clouds_frag_spirv.h"
#include "poligon_shaders/depth_copy_frag_dxil.h"
#include "poligon_shaders/depth_copy_frag_spirv.h"
#include "poligon_shaders/fog_composite_frag_dxil.h"
#include "poligon_shaders/fog_composite_frag_spirv.h"
#include "poligon_shaders/fog_frag_dxil.h"
#include "poligon_shaders/fog_frag_spirv.h"
#include "poligon_shaders/fullscreen_vert_dxil.h"
#include "poligon_shaders/fullscreen_vert_spirv.h"
#include "poligon_shaders/impostor_depth_frag_dxil.h"
#include "poligon_shaders/impostor_depth_frag_spirv.h"
#include "poligon_shaders/impostor_vert_dxil.h"
#include "poligon_shaders/impostor_vert_spirv.h"
#include "poligon_shaders/luminance_frag_dxil.h"
#include "poligon_shaders/luminance_blocks_frag_dxil.h"
#include "poligon_shaders/luminance_blocks_frag_spirv.h"
#include "poligon_shaders/luminance_frag_spirv.h"
#include "poligon_shaders/mesh_vert_dxil.h"
#include "poligon_shaders/mesh_vert_spirv.h"
#include "poligon_shaders/shadow_frag_dxil.h"
#include "poligon_shaders/shadow_frag_spirv.h"
#include "poligon_shaders/depth_motion_frag_dxil.h"
#include "poligon_shaders/depth_motion_frag_spirv.h"
#include "poligon_shaders/sky_frag_dxil.h"
#include "poligon_shaders/sky_frag_spirv.h"
#include "poligon_shaders/taa_frag_dxil.h"
#include "poligon_shaders/taa_frag_spirv.h"
#include "poligon_shaders/terrain_frag_dxil.h"
#include "poligon_shaders/terrain_frag_spirv.h"
#include "poligon_shaders/terrain_vert_dxil.h"
#include "poligon_shaders/terrain_vert_spirv.h"
#include "poligon_shaders/tonemap_frag_dxil.h"
#include "poligon_shaders/tonemap_frag_spirv.h"
#include "poligon_shaders/water_frag_dxil.h"
#include "poligon_shaders/water_frag_spirv.h"

namespace poligon {

SDL_GPUShader* Renderer::Impl::CreateShader(SDL_GPUShaderStage stage, Uint32 sampler_count, Uint32 uniform_buffer_count,
                            const unsigned char* dxil, size_t dxil_size, const unsigned char* spirv,
                            size_t spirv_size, Uint32 storage_buffer_count) {
    const SDL_GPUShaderFormat supported_formats = SDL_GetGPUShaderFormats(device);

    SDL_GPUShaderCreateInfo info{};
    if (supported_formats & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        info.code = dxil;
        info.code_size = dxil_size;
    } else if (supported_formats & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.code = spirv;
        info.code_size = spirv_size;
    } else {
        FatalError("Renderer: the graphics device accepts neither DXIL nor SPIR-V shaders");
    }
    info.entrypoint = "main";
    info.stage = stage;
    info.num_samplers = sampler_count;
    info.num_uniform_buffers = uniform_buffer_count;
    info.num_storage_buffers = storage_buffer_count;

    SDL_GPUShader* shader = SDL_CreateGPUShader(device, &info);
    if (shader == nullptr) {
        FatalSdlError("cannot create shader");
    }
    return shader;
}

SDL_GPUGraphicsPipeline* Renderer::Impl::CreateFullscreenPipeline(SDL_GPUShader* vertex_shader, SDL_GPUShader* fragment_shader,
                                                  SDL_GPUTextureFormat format, FullscreenBlend blend, SDL_GPUCullMode cull) {
    SDL_GPUColorTargetDescription color_description{};
    color_description.format = format;
    if (blend != FullscreenBlend::Replace) {
        SDL_GPUColorTargetBlendState& state = color_description.blend_state;
        state.enable_blend = true;
        state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        if (blend == FullscreenBlend::AddAndDim) {
            state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        } else if (blend == FullscreenBlend::Add) {
            state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        } else {
            state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        }
        // The target's own alpha stays as it is.
        state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    }

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex_shader;
    info.fragment_shader = fragment_shader;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = cull;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = &color_description;
    info.target_info.num_color_targets = 1;
    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    if (pipeline == nullptr) {
        FatalSdlError("cannot create full-screen pipeline");
    }
    return pipeline;
}

void Renderer::Impl::DrawFullscreenPass(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target, bool keep_target,
                        SDL_GPUGraphicsPipeline* pipeline, const SDL_GPUTextureSamplerBinding* bindings,
                        Uint32 binding_count, const void* uniforms, Uint32 uniform_size) {
    SDL_GPUColorTargetInfo color_info{};
    color_info.texture = target;
    color_info.load_op = keep_target ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
    color_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color_info, 1, nullptr);
    if (pass == nullptr) {
        FatalSdlError("cannot begin full-screen pass");
    }
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, bindings, binding_count);
    SDL_PushGPUFragmentUniformData(commands, 0, uniforms, uniform_size);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

void Renderer::Impl::DrawFullscreenToCube(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target, int face, int level,
                                          SDL_GPUGraphicsPipeline* pipeline, const SDL_GPUTextureSamplerBinding* bindings,
                                          Uint32 binding_count, const void* uniforms0, Uint32 size0, const void* uniforms1,
                                          Uint32 size1) {
    SDL_GPUColorTargetInfo color_info{};
    color_info.texture = target;
    color_info.mip_level = static_cast<Uint32>(level);
    color_info.layer_or_depth_plane = static_cast<Uint32>(face);
    color_info.load_op = SDL_GPU_LOADOP_DONT_CARE;
    color_info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color_info, 1, nullptr);
    if (pass == nullptr) {
        FatalSdlError("cannot begin a cube map pass");
    }
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, bindings, binding_count);
    SDL_PushGPUFragmentUniformData(commands, 0, uniforms0, size0);
    if (uniforms1 != nullptr) {
        SDL_PushGPUFragmentUniformData(commands, 1, uniforms1, size1);
    }
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

void Renderer::Impl::CreatePipelines() {
    SDL_GPUShader* shadow_fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 2, kShadowFragDxil,
                                                  sizeof(kShadowFragDxil), kShadowFragSpirv, sizeof(kShadowFragSpirv));
    SDL_GPUShader* depth_motion_fragment =
        CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 2, kDepthMotionFragDxil, sizeof(kDepthMotionFragDxil), kDepthMotionFragSpirv,
                     sizeof(kDepthMotionFragSpirv));
    SDL_GPUShader* fullscreen_vertex =
        CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, kFullscreenVertDxil, sizeof(kFullscreenVertDxil),
                     kFullscreenVertSpirv, sizeof(kFullscreenVertSpirv));
    SDL_GPUShader* sky_fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1, kSkyFragDxil, sizeof(kSkyFragDxil),
                                               kSkyFragSpirv, sizeof(kSkyFragSpirv));
    SDL_GPUShader* tonemap_fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 5, 1, kTonemapFragDxil,
                                                   sizeof(kTonemapFragDxil), kTonemapFragSpirv,
                                                   sizeof(kTonemapFragSpirv));

    // Vertex inputs: the mesh's vertices (MeshVertex); skinned meshes also joints and weights
    // from a second buffer (SkinVertex). Locations as entry_vertex.hlsli declares them: uv1 is
    // location 3, or 5 for skinned meshes, whose 3 and 4 are joints and weights.
    mesh_vertex_buffers[0].slot = 0;
    mesh_vertex_buffers[0].pitch = sizeof(MeshVertex);
    mesh_vertex_buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    mesh_vertex_buffers[1].slot = 1;
    mesh_vertex_buffers[1].pitch = sizeof(SkinVertex);
    mesh_vertex_buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute* attributes = rigid_attributes;
    attributes[0].location = 0;
    attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    attributes[0].offset = offsetof(MeshVertex, position);
    attributes[1].location = 1;
    attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    attributes[1].offset = offsetof(MeshVertex, normal);
    attributes[2].location = 2;
    attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attributes[2].offset = offsetof(MeshVertex, uv);
    attributes[3].location = 3;
    attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attributes[3].offset = offsetof(MeshVertex, uv1);
    skinned_attributes[0] = attributes[0];
    skinned_attributes[1] = attributes[1];
    skinned_attributes[2] = attributes[2];
    skinned_attributes[3].location = 3;
    skinned_attributes[3].buffer_slot = 1;
    skinned_attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4;
    skinned_attributes[3].offset = offsetof(SkinVertex, joints);
    skinned_attributes[4].location = 4;
    skinned_attributes[4].buffer_slot = 1;
    skinned_attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    skinned_attributes[4].offset = offsetof(SkinVertex, weights);
    skinned_attributes[5] = attributes[3];
    skinned_attributes[5].location = 5;
    mesh_vertex_input[kRigid].vertex_buffer_descriptions = mesh_vertex_buffers;
    mesh_vertex_input[kRigid].num_vertex_buffers = 1;
    mesh_vertex_input[kRigid].vertex_attributes = rigid_attributes;
    mesh_vertex_input[kRigid].num_vertex_attributes = 4;
    mesh_vertex_input[kInstanced] = mesh_vertex_input[kRigid];
    mesh_vertex_input[kSkinned].vertex_buffer_descriptions = mesh_vertex_buffers;
    mesh_vertex_input[kSkinned].num_vertex_buffers = 2;
    mesh_vertex_input[kSkinned].vertex_attributes = skinned_attributes;
    mesh_vertex_input[kSkinned].num_vertex_attributes = 6;
    // The extra vertex stream (MeshVertexExtra) of material shaders with MATERIAL_VERTEX_EXTRA:
    // a buffer after the mesh's own, its four values at the next locations (entry_vertex.hlsli).
    rigid_extra_buffers[0] = mesh_vertex_buffers[0];
    rigid_extra_buffers[1].slot = 1;
    rigid_extra_buffers[1].pitch = sizeof(MeshVertexExtra);
    rigid_extra_buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    skinned_extra_buffers[0] = mesh_vertex_buffers[0];
    skinned_extra_buffers[1] = mesh_vertex_buffers[1];
    skinned_extra_buffers[2] = rigid_extra_buffers[1];
    skinned_extra_buffers[2].slot = 2;
    const Uint32 extra_offsets[4] = {offsetof(MeshVertexExtra, color), offsetof(MeshVertexExtra, tangent),
                                     offsetof(MeshVertexExtra, data0), offsetof(MeshVertexExtra, data1)};
    for (int i = 0; i < 4; ++i) {
        rigid_extra_attributes[i] = rigid_attributes[i];
        rigid_extra_attributes[4 + i].location = static_cast<Uint32>(4 + i);
        rigid_extra_attributes[4 + i].buffer_slot = 1;
        rigid_extra_attributes[4 + i].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
        rigid_extra_attributes[4 + i].offset = extra_offsets[i];
    }
    for (int i = 0; i < 6; ++i) {
        skinned_extra_attributes[i] = skinned_attributes[i];
    }
    for (int i = 0; i < 4; ++i) {
        skinned_extra_attributes[6 + i] = rigid_extra_attributes[4 + i];
        skinned_extra_attributes[6 + i].location = static_cast<Uint32>(6 + i);
        skinned_extra_attributes[6 + i].buffer_slot = 2;
    }
    mesh_vertex_input_extra[kRigid].vertex_buffer_descriptions = rigid_extra_buffers;
    mesh_vertex_input_extra[kRigid].num_vertex_buffers = 2;
    mesh_vertex_input_extra[kRigid].vertex_attributes = rigid_extra_attributes;
    mesh_vertex_input_extra[kRigid].num_vertex_attributes = 8;
    mesh_vertex_input_extra[kInstanced] = mesh_vertex_input_extra[kRigid];
    mesh_vertex_input_extra[kSkinned].vertex_buffer_descriptions = skinned_extra_buffers;
    mesh_vertex_input_extra[kSkinned].num_vertex_buffers = 3;
    mesh_vertex_input_extra[kSkinned].vertex_attributes = skinned_extra_attributes;
    mesh_vertex_input_extra[kSkinned].num_vertex_attributes = 10;

    scene_target_description.format = kSceneFormat;
    SDL_GPUColorTargetDescription output_color_description{};
    output_color_description.format = kOutputFormat;

    // --- The passes that draw meshes: their fixed states, filled with each material's shaders ---
    SDL_GPUGraphicsPipelineCreateInfo mesh_info{};
    mesh_info.vertex_input_state = mesh_vertex_input[kRigid];
    mesh_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    mesh_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    mesh_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    mesh_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    mesh_info.rasterizer_state.enable_depth_clip = true;
    mesh_info.multisample_state.sample_count = ToSampleCount(msaa_samples);
    // With multisampling, the alpha written by the shader decides how many of a pixel's
    // samples are covered; cut-out edges (leaves) become smooth this way.
    mesh_info.multisample_state.enable_alpha_to_coverage = msaa_samples > 1;
    mesh_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;  // reversed depth, see CreateTargets
    mesh_info.depth_stencil_state.enable_depth_test = true;
    mesh_info.depth_stencil_state.enable_depth_write = true;
    mesh_info.target_info.color_target_descriptions = &scene_target_description;
    mesh_info.target_info.num_color_targets = 1;
    mesh_info.target_info.depth_stencil_format = kDepthFormat;
    mesh_info.target_info.has_depth_stencil_target = true;

    // The shadow pass: depth only, seen from the sun (and from spot lights).
    SDL_GPUGraphicsPipelineCreateInfo shadow_info = mesh_info;
    shadow_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    // Shadow depth runs the usual way (0 near the sun), as the shadow matrices expect.
    shadow_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    // Geometry nearer to the sun than the shadow range is flattened onto its start instead of cut away.
    shadow_info.rasterizer_state.enable_depth_clip = false;
    // Pushes shadow depths slightly away from the sun, more on slanted surfaces, so that
    // lit surfaces do not shadow themselves ("shadow acne").
    shadow_info.rasterizer_state.enable_depth_bias = true;
    shadow_info.rasterizer_state.depth_bias_constant_factor = 1.0f;
    shadow_info.rasterizer_state.depth_bias_slope_factor = 2.5f;
    shadow_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    shadow_info.multisample_state.enable_alpha_to_coverage = false;
    shadow_info.target_info.color_target_descriptions = nullptr;
    shadow_info.target_info.num_color_targets = 0;

    // The depth pass: depth and motion vectors, seen from the camera, one sample per pixel.
    SDL_GPUGraphicsPipelineCreateInfo prepass_info = mesh_info;
    motion_target_description.format = kMotionFormat;
    prepass_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    prepass_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    prepass_info.multisample_state.enable_alpha_to_coverage = false;
    prepass_info.target_info.color_target_descriptions = &motion_target_description;
    prepass_info.target_info.num_color_targets = 1;

    // The scene pass after the depth pass: testing the finished depth ("greater or equal" with
    // reversed depth: the surface the depth pass kept) before the shader runs, writing no depth.
    SDL_GPUGraphicsPipelineCreateInfo after_depth_info = mesh_info;
    after_depth_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    after_depth_info.depth_stencil_state.enable_depth_write = false;
    after_depth_info.multisample_state.enable_alpha_to_coverage = false;
    after_depth_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;

    // The blend pass (passes/blend_pass.cpp): blended materials over the finished scene image
    // (one sample per pixel), mixed over it by their alpha. No depth target: the shader tests
    // the depth pass's image, which it also reads for fog.
    blend_target_description = scene_target_description;
    blend_target_description.blend_state.enable_blend = true;
    blend_target_description.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    blend_target_description.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    blend_target_description.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    blend_target_description.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend_target_description.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    blend_target_description.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    SDL_GPUGraphicsPipelineCreateInfo blend_info = after_depth_info;
    blend_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    blend_info.target_info.color_target_descriptions = &blend_target_description;
    blend_info.depth_stencil_state.enable_depth_test = false;
    blend_info.depth_stencil_state.enable_depth_write = false;
    blend_info.target_info.has_depth_stencil_target = false;
    blend_info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;

    mesh_pass_infos[kScenePass] = mesh_info;
    mesh_pass_infos[kShadowPass] = shadow_info;
    mesh_pass_infos[kDepthPass] = prepass_info;
    mesh_pass_infos[kSceneAfterDepthPass] = after_depth_info;
    mesh_pass_infos[kBlendPass] = blend_info;

    // Baking impostors (Renderer::BakeImpostor): base color and normal into two images, no
    // perspective, depth the usual way.
    bake_target_descriptions[0].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    bake_target_descriptions[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    bake_pass_info = mesh_info;
    bake_pass_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    bake_pass_info.multisample_state.enable_alpha_to_coverage = false;
    bake_pass_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    bake_pass_info.target_info.color_target_descriptions = bake_target_descriptions;
    bake_pass_info.target_info.num_color_targets = 2;

    // The impostors' card, shared by every material's impostors.
    impostor_vertex_shader =
        CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 2, kImpostorVertDxil, sizeof(kImpostorVertDxil), kImpostorVertSpirv,
                     sizeof(kImpostorVertSpirv), 1);

    // --- The standard material (shaders/materials/standard.material.hlsl), built at build time
    // by poligon_shader_tool like a game's material ---
    {
        ShaderPackage standard;
        std::string error;
        if (!ParseShaderPackage(kStandardMaterialPackage, sizeof(kStandardMaterialPackage), standard, error)) {
            FatalError(("Renderer: the standard material: " + error).c_str());
        }
        material_shaders.resize(1);
        CreateMaterialPipelines(standard, material_shaders[0]);
    }

    // --- Terrain: its own vertex shader in all three passes, its own fragment shader in the scene pass ---
    SDL_GPUShader* terrain_vertex =
        CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 1, 3, kTerrainVertDxil, sizeof(kTerrainVertDxil), kTerrainVertSpirv,
                     sizeof(kTerrainVertSpirv), 1);
    // Two storage buffers: the lights' and the terrain layers'.
    SDL_GPUShader* terrain_fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 11, 4, kTerrainFragDxil,
                                                   sizeof(kTerrainFragDxil), kTerrainFragSpirv, sizeof(kTerrainFragSpirv), 2);
    const auto create_terrain = [&](SDL_GPUGraphicsPipelineCreateInfo info, SDL_GPUShader* fragment,
                                    SDL_GPUCullMode cull_mode) {
        info.vertex_shader = terrain_vertex;
        info.fragment_shader = fragment;
        info.rasterizer_state.cull_mode = cull_mode;
        info.vertex_input_state.num_vertex_attributes = 3;
        SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
        if (pipeline == nullptr) {
            FatalSdlError("cannot create terrain pipeline");
        }
        return pipeline;
    };
    terrain_pipelines[kScenePass] = create_terrain(mesh_info, terrain_fragment, SDL_GPU_CULLMODE_BACK);
    terrain_pipelines[kShadowPass] = create_terrain(shadow_info, shadow_fragment, SDL_GPU_CULLMODE_NONE);
    terrain_pipelines[kDepthPass] = create_terrain(prepass_info, depth_motion_fragment, SDL_GPU_CULLMODE_BACK);
    // The terrain shader discards nothing, so the depth test runs before it anyway.
    terrain_pipelines[kSceneAfterDepthPass] = create_terrain(after_depth_info, terrain_fragment, SDL_GPU_CULLMODE_BACK);
    SDL_ReleaseGPUShader(device, terrain_vertex);
    SDL_ReleaseGPUShader(device, terrain_fragment);

    // --- Impostors in the depth pass (their scene passes are each material's) ---
    {
        SDL_GPUShader* impostor_depth_fragment =
            CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 3, kImpostorDepthFragDxil, sizeof(kImpostorDepthFragDxil),
                         kImpostorDepthFragSpirv, sizeof(kImpostorDepthFragSpirv));
        SDL_GPUGraphicsPipelineCreateInfo info = prepass_info;
        info.vertex_shader = impostor_vertex_shader;
        info.fragment_shader = impostor_depth_fragment;
        // The card always faces the camera; the shader cuts it to the model's outline.
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.vertex_input_state.num_vertex_attributes = 3;  // their shaders read no uv1
        impostor_pipelines[kDepthPass] = SDL_CreateGPUGraphicsPipeline(device, &info);
        if (impostor_pipelines[kDepthPass] == nullptr) {
            FatalSdlError("cannot create impostor pipeline");
        }
        SDL_ReleaseGPUShader(device, impostor_depth_fragment);
    }

    // --- Sky: covers the whole image behind the scene ---
    SDL_GPUGraphicsPipelineCreateInfo sky_info{};
    sky_info.vertex_shader = fullscreen_vertex;
    sky_info.fragment_shader = sky_fragment;
    sky_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    sky_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    sky_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    sky_info.multisample_state.sample_count = ToSampleCount(msaa_samples);
    sky_info.target_info.color_target_descriptions = &scene_target_description;
    sky_info.target_info.num_color_targets = 1;
    sky_info.target_info.depth_stencil_format = kDepthFormat;
    sky_info.target_info.has_depth_stencil_target = true;
    sky_pipeline = SDL_CreateGPUGraphicsPipeline(device, &sky_info);

    // --- Tone mapping: scene image to output image ---
    SDL_GPUGraphicsPipelineCreateInfo tonemap_info{};
    tonemap_info.vertex_shader = fullscreen_vertex;
    tonemap_info.fragment_shader = tonemap_fragment;
    tonemap_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    tonemap_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    tonemap_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    tonemap_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    tonemap_info.target_info.color_target_descriptions = &output_color_description;
    tonemap_info.target_info.num_color_targets = 1;
    tonemap_pipeline = SDL_CreateGPUGraphicsPipeline(device, &tonemap_info);

    if (sky_pipeline == nullptr || tonemap_pipeline == nullptr) {
        FatalSdlError("cannot create graphics pipeline");
    }

    // --- Full-screen passes: ambient occlusion, fog, bloom, automatic exposure ---
    struct FullscreenPass {
        SDL_GPUGraphicsPipeline** pipeline;
        Uint32 sampler_count;
        const unsigned char* dxil;
        size_t dxil_size;
        const unsigned char* spirv;
        size_t spirv_size;
        SDL_GPUTextureFormat format;
        FullscreenBlend blend;
    };
    const FullscreenPass passes[] = {
        {&fog_pipeline, 4, kFogFragDxil, sizeof(kFogFragDxil), kFogFragSpirv, sizeof(kFogFragSpirv), kSceneFormat,
         FullscreenBlend::Replace},
        {&fog_composite_pipeline, 2, kFogCompositeFragDxil, sizeof(kFogCompositeFragDxil), kFogCompositeFragSpirv,
         sizeof(kFogCompositeFragSpirv), kSceneFormat, FullscreenBlend::AddAndDim},
        {&bloom_down_pipeline, 1, kBloomDownFragDxil, sizeof(kBloomDownFragDxil), kBloomDownFragSpirv,
         sizeof(kBloomDownFragSpirv), kSceneFormat, FullscreenBlend::Replace},
        {&bloom_up_pipeline, 1, kBloomUpFragDxil, sizeof(kBloomUpFragDxil), kBloomUpFragSpirv,
         sizeof(kBloomUpFragSpirv), kSceneFormat, FullscreenBlend::Mix},
        {&luminance_blocks_pipeline, 1, kLuminanceBlocksFragDxil, sizeof(kLuminanceBlocksFragDxil), kLuminanceBlocksFragSpirv,
         sizeof(kLuminanceBlocksFragSpirv), SDL_GPU_TEXTUREFORMAT_R16_FLOAT, FullscreenBlend::Replace},
        {&luminance_pipeline, 2, kLuminanceFragDxil, sizeof(kLuminanceFragDxil), kLuminanceFragSpirv,
         sizeof(kLuminanceFragSpirv), kLuminanceFormat, FullscreenBlend::Replace},
        {&taa_pipeline, 4, kTaaFragDxil, sizeof(kTaaFragDxil), kTaaFragSpirv, sizeof(kTaaFragSpirv), kSceneFormat,
         FullscreenBlend::Replace},
        {&depth_copy_pipeline, 1, kDepthCopyFragDxil, sizeof(kDepthCopyFragDxil), kDepthCopyFragSpirv,
         sizeof(kDepthCopyFragSpirv), SDL_GPU_TEXTUREFORMAT_R32_FLOAT, FullscreenBlend::Replace},
        {&clouds_pipeline, 4, kCloudsFragDxil, sizeof(kCloudsFragDxil), kCloudsFragSpirv, sizeof(kCloudsFragSpirv), kSceneFormat,
         FullscreenBlend::Replace},
        {&cloud_shadow_pipeline, 3, kCloudShadowFragDxil, sizeof(kCloudShadowFragDxil), kCloudShadowFragSpirv,
         sizeof(kCloudShadowFragSpirv), SDL_GPU_TEXTUREFORMAT_R8_UNORM, FullscreenBlend::Replace},
        {&clouds_composite_pipeline, 3, kCloudsCompositeFragDxil, sizeof(kCloudsCompositeFragDxil), kCloudsCompositeFragSpirv,
         sizeof(kCloudsCompositeFragSpirv), kSceneFormat, FullscreenBlend::AddAndDim},
        {&clouds_resolve_pipeline, 2, kCloudsResolveFragDxil, sizeof(kCloudsResolveFragDxil), kCloudsResolveFragSpirv,
         sizeof(kCloudsResolveFragSpirv), kSceneFormat, FullscreenBlend::Replace},
    };
    for (const FullscreenPass& pass : passes) {
        SDL_GPUShader* fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, pass.sampler_count, 1, pass.dxil,
                                               pass.dxil_size, pass.spirv, pass.spirv_size);
        *pass.pipeline = CreateFullscreenPipeline(fullscreen_vertex, fragment, pass.format, pass.blend);
        SDL_ReleaseGPUShader(device, fragment);
    }

    // --- Water: a mesh drawn over the single-sample scene, testing and writing depth. ---
    {
        SDL_GPUShader* water_fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 10, 4, kWaterFragDxil,
                                                     sizeof(kWaterFragDxil), kWaterFragSpirv, sizeof(kWaterFragSpirv), 1);
        // Water's vertex shader is still the plain mesh one (it reads mesh.vert.hlsl's outputs).
        SDL_GPUShader* water_vertex = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 2, kMeshVertDxil, sizeof(kMeshVertDxil),
                                                   kMeshVertSpirv, sizeof(kMeshVertSpirv));
        SDL_GPUGraphicsPipelineCreateInfo water_info = mesh_info;
        water_info.vertex_shader = water_vertex;
        water_info.fragment_shader = water_fragment;
        water_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        water_info.multisample_state.enable_alpha_to_coverage = false;
        water_pipeline = SDL_CreateGPUGraphicsPipeline(device, &water_info);
        SDL_ReleaseGPUShader(device, water_vertex);
        SDL_ReleaseGPUShader(device, water_fragment);
        if (water_pipeline == nullptr) {
            FatalSdlError("cannot create water pipeline");
        }
    }

    // --- The sky light map: capturing the sky into cube faces and blurring it level by level. ---
    {
        SDL_GPUShader* capture = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 5, 2, kSkyCaptureFragDxil, sizeof(kSkyCaptureFragDxil),
                                              kSkyCaptureFragSpirv, sizeof(kSkyCaptureFragSpirv));
        sky_capture_pipeline = CreateFullscreenPipeline(fullscreen_vertex, capture, kSceneFormat, FullscreenBlend::Replace);
        SDL_ReleaseGPUShader(device, capture);
        SDL_GPUShader* prefilter = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1, kSkyPrefilterFragDxil,
                                                sizeof(kSkyPrefilterFragDxil), kSkyPrefilterFragSpirv, sizeof(kSkyPrefilterFragSpirv));
        sky_prefilter_pipeline = CreateFullscreenPipeline(fullscreen_vertex, prefilter, kSceneFormat, FullscreenBlend::Replace);
        SDL_ReleaseGPUShader(device, prefilter);
    }

    // Pipelines keep what they need; the shader objects can go.
    SDL_ReleaseGPUShader(device, shadow_fragment);
    SDL_ReleaseGPUShader(device, depth_motion_fragment);
    SDL_ReleaseGPUShader(device, fullscreen_vertex);
    SDL_ReleaseGPUShader(device, sky_fragment);
    SDL_ReleaseGPUShader(device, tonemap_fragment);
}

} // namespace poligon
