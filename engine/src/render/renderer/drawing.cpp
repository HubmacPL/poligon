// Drawing recorded meshes, instance batches, terrain and impostors inside a pass; culling instances.

#include <cstddef>
#include <cstring>

#include "renderer_internal.h"

namespace poligon {

void Renderer::Impl::AddLightingBindings(SDL_GPUTextureSamplerBinding* bindings) const {
    bindings[0].texture = frame_cloud_shadow;
    bindings[0].sampler = linear_clamp_sampler;
    bindings[1].texture = frame_sky_occlusion;
    bindings[1].sampler = linear_clamp_sampler;
    bindings[2].texture = sky_radiance;
    bindings[2].sampler = cube_sampler;
    // Without spot light shadows the sun's image stands in (a depth image is needed; never read).
    bindings[3].texture = lights.shadowed_count > 0 ? lights.spot_shadow_atlas : shadow_atlas;
    bindings[3].sampler = shadow_sampler;
}

void Renderer::Impl::DrawCommandGeometry(SDL_GPURenderPass* pass, const DrawCommand& command) {
    const Mesh& mesh = meshes[command.mesh_id - 1];
    SDL_GPUBufferBinding vertex_bindings[3]{};
    Uint32 buffer_count = 0;
    vertex_bindings[buffer_count++].buffer = mesh.vertex_buffer;
    if (command.skinned) {
        vertex_bindings[buffer_count++].buffer = mesh.skin_buffer;
    }
    if (ReadsExtraStream(command.material)) {
        vertex_bindings[buffer_count++].buffer = mesh.extra_buffer;
    }
    SDL_BindGPUVertexBuffers(pass, 0, vertex_bindings, buffer_count);
    SDL_GPUBufferBinding index_binding{};
    index_binding.buffer = mesh.index_buffer;
    SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(pass, mesh.index_count, 1, 0, 0, 0);
}

ObjectUniforms Renderer::Impl::MakeObjectUniforms(const DrawCommand& command) {
    ObjectUniforms uniforms;
    uniforms.model = command.transform;
    uniforms.color = ToVec4(command.material.color);
    uniforms.uv_scale = glm::vec4(command.material.uv_scale.x, command.material.uv_scale.y,
                                  static_cast<float>(command.first_joint), static_cast<float>(command.previous_first_joint));
    uniforms.wind_response = glm::vec4(command.material.wind_bend, command.material.wind_flutter, command.fade, 0.0f);
    uniforms.previous_model = command.previous_transform;
    uniforms.noise_shift = glm::vec4(command.noise_shift, 0.0f);
    uniforms.normal_matrix = glm::mat4(glm::transpose(glm::inverse(glm::mat3(command.transform))));
    return uniforms;
}

glm::vec4 Renderer::Impl::WindUniform() const {
    const float length = glm::length(environment.wind_direction);
    const glm::vec2 direction = length > 0.0001f ? environment.wind_direction / length : glm::vec2(1.0f, 0.0f);
    return glm::vec4(direction.x, direction.y, glm::max(environment.wind_strength, 0.0f), environment.wind_time);
}

void Renderer::Impl::BindVertexTextures(SDL_GPURenderPass* pass) const {
    // Slots 0 to 3: the material's vertex textures; 4: the trample map.
    SDL_GPUTextureSamplerBinding bindings[5]{};
    for (int i = 0; i < 4; ++i) {
        bindings[i].texture = textures[white_texture.id - 1];
        bindings[i].sampler = texture_sampler;
    }
    bindings[4].texture = trample_texture != nullptr && trample_info.w > 0.0f ? trample_texture : no_trample_texture;
    bindings[4].sampler = linear_clamp_sampler;
    SDL_BindGPUVertexSamplers(pass, 0, bindings, 5);
}

void Renderer::Impl::BindMeshPipeline(SDL_GPURenderPass* pass, MeshPass mesh_pass, const DrawCommand& command,
                      SDL_GPUGraphicsPipeline*& bound_pipeline) {
    SDL_GPUGraphicsPipeline* pipeline =
        ShaderOf(command.material).mesh[mesh_pass][command.skinned ? kSkinned : kRigid][command.material.double_sided ? 1 : 0];
    if (pipeline != bound_pipeline) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        bound_pipeline = pipeline;
        BindVertexTextures(pass);
        if (command.skinned) {
            SDL_BindGPUVertexStorageBuffers(pass, 0, &joint_buffer, 1);
        }
    }
}

void Renderer::Impl::DrawDepthGeometry(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, AoFilter filter) {
    SDL_GPUGraphicsPipeline* bound_pipeline = nullptr;
    for (const std::uint32_t command_index : visible_commands) {
        const DrawCommand& command = draw_commands[command_index];
        const bool casts_ao = command.material.casts_ambient_occlusion;
        if ((filter == kAoCasters && !casts_ao) || (filter == kAoNonCasters && casts_ao)) {
            continue;
        }
        BindMeshPipeline(pass, kDepthPass, command, bound_pipeline);
        const ObjectUniforms object_uniforms = MakeObjectUniforms(command);
        SDL_PushGPUVertexUniformData(commands, 1, &object_uniforms, sizeof(object_uniforms));
        BindMaterial(commands, pass, kDepthPass, command.material, false, MakeDrawUniforms(command));
        DrawCommandGeometry(pass, command);
    }
    DrawInstanceBatches(commands, pass, kDepthPass, 0, false, bound_pipeline, filter);
}

bool Renderer::Impl::HasAoNonCasters() const {
    for (const std::uint32_t command_index : visible_commands) {
        if (!draw_commands[command_index].material.casts_ambient_occlusion) {
            return true;
        }
    }
    for (const InstanceBatch& batch : instance_batches) {
        if (batch.list_count[0] > 0 && batch.terrain_id == 0 && batch.impostor_id == 0 && !batch.material.casts_ambient_occlusion) {
            return true;
        }
    }
    return false;
}

void Renderer::Impl::DrawInstanceBatches(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, MeshPass mesh_pass, int list,
                         bool ao_on, SDL_GPUGraphicsPipeline*& bound_pipeline, AoFilter filter) {
    // Consecutive batches often share a material (the levels of one species, the parts
    // of one plant): then the fragment uniforms and textures stay bound. Every call to
    // the graphics API costs several microseconds, and a frame has hundreds of batches.
    const Material* bound_material = nullptr;
    for (const InstanceBatch& batch : instance_batches) {
        if (batch.list_count[list] == 0) {
            continue;
        }
        const bool casts_ao = batch.terrain_id != 0 || batch.impostor_id != 0 || batch.material.casts_ambient_occlusion;
        if ((filter == kAoCasters && !casts_ao) || (filter == kAoNonCasters && casts_ao)) {
            continue;
        }
        if (batch.terrain_id != 0) {
            DrawTerrainBatch(commands, pass, mesh_pass, list, ao_on, batch, bound_pipeline);
            bound_material = nullptr;
            continue;
        }
        if (batch.impostor_id != 0) {
            DrawImpostorBatch(commands, pass, mesh_pass, list, ao_on, batch, bound_pipeline);
            bound_material = nullptr;
            continue;
        }
        const Material& material = batch.material;
        SDL_GPUGraphicsPipeline* pipeline = ShaderOf(material).mesh[mesh_pass][kInstanced][material.double_sided ? 1 : 0];
        if (pipeline != bound_pipeline) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            bound_pipeline = pipeline;
            SDL_BindGPUVertexStorageBuffers(pass, 0, &instance_buffer, 1);
            BindVertexTextures(pass);
        }

        ObjectUniforms object_uniforms;
        object_uniforms.model = glm::mat4(1.0f);
        object_uniforms.color = ToVec4(material.color);
        object_uniforms.uv_scale =
            glm::vec4(material.uv_scale.x, material.uv_scale.y, static_cast<float>(batch.list_first[list]), 0.0f);
        object_uniforms.wind_response = glm::vec4(material.wind_bend, material.wind_flutter, 0.0f, 0.0f);
        object_uniforms.noise_shift = glm::vec4(batch.noise_shift, 0.0f);
        SDL_PushGPUVertexUniformData(commands, 1, &object_uniforms, sizeof(object_uniforms));

        if (bound_material == nullptr || !SameFragmentBindings(*bound_material, material)) {
            BindMaterial(commands, pass, mesh_pass, material, ao_on, MakeDrawUniforms(material));
            bound_material = &material;
        }

        const Mesh& mesh = meshes[batch.mesh_id - 1];
        SDL_GPUBufferBinding vertex_bindings[2]{};
        vertex_bindings[0].buffer = mesh.vertex_buffer;
        vertex_bindings[1].buffer = mesh.extra_buffer;
        SDL_BindGPUVertexBuffers(pass, 0, vertex_bindings, ReadsExtraStream(material) ? 2 : 1);
        SDL_GPUBufferBinding index_binding{};
        index_binding.buffer = mesh.index_buffer;
        SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        SDL_DrawGPUIndexedPrimitives(pass, mesh.index_count, batch.list_count[list], 0, 0, 0);
        ++stats.instance_draw_calls;
    }
}

void Renderer::Impl::DrawTerrainBatch(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, MeshPass mesh_pass, int list, bool ao_on,
                      const InstanceBatch& batch, SDL_GPUGraphicsPipeline*& bound_pipeline) {
    const TerrainData& terrain = terrains[batch.terrain_id - 1];
    const TerrainMaterial& look = terrain_materials[batch.terrain_material];
    const Material& shading = look.shader_material;
    const MaterialShaderData& shader = TerrainShaderOf(look);
    SDL_GPUGraphicsPipeline* pipeline = shader.terrain[mesh_pass];
    if (pipeline == nullptr) {
        return;  // the blend pass
    }
    if (pipeline != bound_pipeline) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        bound_pipeline = pipeline;
    }
    SDL_BindGPUVertexStorageBuffers(pass, 0, &instance_buffer, 1);

    // The vertex shader's textures: the material's four, the trample map, the heights (read
    // point by point; the fragment shader blends between them).
    SDL_GPUTextureSamplerBinding vertex_bindings[6]{};
    for (int i = 0; i < kMaxMaterialVertexTextures; ++i) {
        vertex_bindings[i].texture =
            GetTexture(shading.shader.id != 0 && shading.shader_values != nullptr ? shading.shader_values->vertex_textures[i] : TextureHandle{},
                       white_texture);
        vertex_bindings[i].sampler = texture_sampler;
    }
    vertex_bindings[4].texture = no_trample_texture;
    vertex_bindings[4].sampler = linear_clamp_sampler;
    vertex_bindings[5].texture = terrain.height_texture;
    vertex_bindings[5].sampler = clamp_sampler;
    SDL_BindGPUVertexSamplers(pass, 0, vertex_bindings, 6);

    // The terrain's values ride in the model's place (vertex_resources.hlsli).
    ObjectUniforms object_uniforms;
    object_uniforms.model = glm::mat4(0.0f);
    // Where each page lies comes with each patch (DrawTerrain); these are shared by all pages.
    object_uniforms.model[0] = glm::vec4(0.0f, 0.0f, terrain.spacing, mesh_pass == kShadowPass ? 0.0f : 1.0f);
    object_uniforms.model[1] =
        glm::vec4(0.0f, 0.0f, static_cast<float>(terrain.width - 1), static_cast<float>(terrain.depth - 1));
    object_uniforms.color = ToVec4(shading.color);
    object_uniforms.uv_scale = glm::vec4(1.0f, 1.0f, static_cast<float>(batch.list_first[list]), 0.0f);
    object_uniforms.noise_shift = glm::vec4(batch.noise_shift, 0.0f);
    SDL_PushGPUVertexUniformData(commands, 1, &object_uniforms, sizeof(object_uniforms));

    // The material's values (none for the engine's own), then the draw's: the terrain's look
    // before the material's draw data in the fragment stage.
    std::uint8_t uniforms[16 + kMaterialParameterBytes] = {};
    const glm::vec4 engine(0.0f, 0.0f, 0.0f, temporal_noise_offset);
    std::memcpy(uniforms, &engine, sizeof(engine));
    const std::uint32_t parameter_size = shader.package.parameters.size;
    FillShaderParameters(shader, shading.shader.id != 0 ? shading.shader_values.get() : nullptr, uniforms + 16);
    SDL_PushGPUVertexUniformData(commands, 2, uniforms, 16 + parameter_size);
    SDL_PushGPUFragmentUniformData(commands, 1, uniforms, 16 + parameter_size);
    const std::uint32_t draw_size = shader.package.draw_data.size;
    DrawUniforms vertex_draw;
    TerrainDrawUniforms fragment_draw;
    if (draw_size > 0 && shading.shader_values != nullptr) {
        std::memcpy(vertex_draw.data, shading.shader_values->draw_data.data(), draw_size);
        std::memcpy(vertex_draw.data + draw_size, shading.shader_values->draw_data.data(), draw_size);
        std::memcpy(fragment_draw.data, shading.shader_values->draw_data.data(), draw_size);
    }
    SDL_PushGPUVertexUniformData(commands, 3, &vertex_draw, 32 + 2 * draw_size);

    TerrainMaterialUniforms& material_uniforms = fragment_draw.terrain;
    material_uniforms.map = object_uniforms.model[0];
    // x: 1 = each page has its own weights (read the page's layer), 0 = one weight image for
    // all; y: 1 = the weights are layer indices and their weights (TerrainMaterial::layer_indices).
    const bool layer_indices = terrain.paged_weights && terrain.page_ground_set ? terrain.page_indices : look.layer_indices.id != 0;
    material_uniforms.map_heights = glm::vec4(terrain.paged_weights ? 1.0f : 0.0f, layer_indices ? 1.0f : 0.0f,
                                              1.0f / static_cast<float>(terrain.width), 1.0f / static_cast<float>(terrain.depth));
    const bool textured = look.colors.id != 0 && look.layer_count > 0;
    material_uniforms.steep = glm::vec4(std::cos(glm::radians(look.steep_start_degrees)),
                                        std::cos(glm::radians(look.steep_end_degrees)),
                                        textured ? static_cast<float>(look.layer_count) : 1.0f, textured ? 1.0f : 0.0f);
    material_uniforms.steep_color = glm::vec4(look.steep_color.r, look.steep_color.g, look.steep_color.b, look.roughness);
    material_uniforms.layers =
        glm::vec4(static_cast<float>(batch.terrain_layer_first), glm::max(look.far_tile_scale, 0.01f), 0.0f, 0.0f);
    // The mottling of steep ground is fixed to the land: to a terrain of one map's first
    // point, or for a paged terrain (whose pages come and go) to the 4096 m grid.
    const glm::dvec3 noise_anchor = terrain.paged
                                        ? glm::round(origin / 4096.0) * 4096.0
                                        : terrain.pages.front().origin;
    material_uniforms.noise_shift =
        glm::vec4(glm::vec2(glm::dvec2(origin.x, origin.z) - glm::dvec2(noise_anchor.x, noise_anchor.z)), 0.0f, 0.0f);
    // Height map point -> weight image coordinates: the corner pixels' centers lie on
    // the map's (or page's) first and last points.
    const glm::vec2 weight_size =
        terrain.paged_weights ? glm::vec2(static_cast<float>(terrain.weight_points))
                              : layer_indices ? texture_sizes[look.layer_indices.id - 1]
                              : (look.weights[0].id != 0 ? texture_sizes[look.weights[0].id - 1] : glm::vec2(1.0f));
    // A page's weights leave out its rim of border points.
    const float border = static_cast<float>(terrain.border_points);
    const glm::vec2 weight_scale((weight_size.x - 1.0f) / (weight_size.x * (static_cast<float>(terrain.width - 1) - 2.0f * border)),
                                 (weight_size.y - 1.0f) / (weight_size.y * (static_cast<float>(terrain.depth - 1) - 2.0f * border)));
    material_uniforms.weight_map = glm::vec4(weight_scale, 0.5f / weight_size.x - border * weight_scale.x,
                                             0.5f / weight_size.y - border * weight_scale.y);
    // The picture of the land's color (TerrainColorMap), when there is one and it is shown.
    const TerrainColorMap& color = look.color_map;
    const bool colored = color.enabled && environment.terrain_color_map && color.texture.id != 0 && color.texture.id <= textures.size() &&
                         textures[color.texture.id - 1] != nullptr && color.layer_pixels > 2 * color.margin && IsScenePass(mesh_pass);
    if (colored) {
        const float pixels = static_cast<float>(color.layer_pixels);
        const float distance_scale = glm::max(environment.terrain_color_distance_scale, 0.0f);
        const float near_distance = color.near_distance * distance_scale;
        material_uniforms.color_look = glm::vec4(static_cast<float>(glm::max(color.background_tiles_z, 1)), near_distance, glm::max(color.far_distance * distance_scale, near_distance + 0.01f),
                                                 glm::clamp(color.tint * environment.terrain_color_tint_scale, 0.0f, 1.0f));
        // Page point -> layer coordinates: a page's points start a rim of border points before its patch.
        const float per_point = terrain.spacing / (glm::max(color.spacing, 0.0001f) * pixels);
        material_uniforms.color_page = glm::vec4(per_point, per_point, static_cast<float>(color.margin) / pixels - border * per_point,
                                                 static_cast<float>(color.margin) / pixels - border * per_point);
        const glm::dvec3 to_land = origin - color.land_origin;
        const float tile_meters = static_cast<float>(color.layer_pixels - 2 * color.margin) * color.background_spacing;
        material_uniforms.color_background = glm::vec4(static_cast<float>(to_land.x), static_cast<float>(to_land.z), 1.0f / glm::max(tile_meters, 0.001f),
                                                       static_cast<float>(color.background_tiles_x));
        material_uniforms.color_background_more =
            glm::vec4(static_cast<float>(color.background_first), static_cast<float>(color.margin) / pixels,
                      static_cast<float>(color.layer_pixels - 2 * color.margin) / pixels, terrain.paged ? 1.0f : 0.0f);
    }
    SDL_PushGPUFragmentUniformData(commands, 2, &fragment_draw,
                                   static_cast<Uint32>(offsetof(TerrainDrawUniforms, data) + draw_size));

    // The material's four textures, the land's color, the terrain's (terrain_bindings.hlsli) and the frame's.
    SDL_GPUTextureSamplerBinding bindings[kLitTextureSlots]{};
    for (int i = 0; i < kLitTextureSlots; ++i) {
        bindings[i].texture = textures[white_texture.id - 1];
        bindings[i].sampler = texture_sampler;
    }
    if (shading.shader.id != 0 && shading.shader_values != nullptr) {
        for (int i = 0; i < kTerrainPathTextures; ++i) {
            bindings[i].texture = GetTexture(shading.shader_values->textures[i], white_texture);
        }
    }
    bindings[4].texture = colored ? textures[color.texture.id - 1] : GetTexture(white_array_texture, white_array_texture);
    bindings[4].sampler = color_map_sampler;
    bindings[5].texture = terrain.height_texture;
    bindings[5].sampler = linear_clamp_sampler;
    bindings[6].texture = GetTexture(textured ? look.colors : white_array_texture, white_array_texture);
    bindings[7].texture = GetTexture(textured && look.normals.id != 0 ? look.normals : flat_normal_array_texture,
                                     flat_normal_array_texture);
    if (IsScenePass(mesh_pass)) {
        FillFrameTextures(ao_on, &bindings[kMaterialTextureSlots]);
    }
    bindings[14].texture = terrain.low_weights != nullptr ? terrain.low_weights : GetTexture(first_layer_weights_array, first_layer_weights_array);
    bindings[14].sampler = linear_clamp_sampler;
    bindings[15].texture = terrain.high_weights != nullptr ? terrain.high_weights : GetTexture(no_weights_array, no_weights_array);
    bindings[15].sampler = linear_clamp_sampler;
    SDL_BindGPUFragmentSamplers(pass, 0, bindings, kLitTextureSlots);
    // After the lights' buffer (bound with the scene pass; here too for the passes that write depth).
    SDL_GPUBuffer* storage[2] = {lights.buffer.buffer, terrain_layer_buffer.buffer};
    SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 2);

    const Mesh& mesh = meshes[batch.mesh_id - 1];
    SDL_GPUBufferBinding vertex_binding{};
    vertex_binding.buffer = mesh.vertex_buffer;
    SDL_BindGPUVertexBuffers(pass, 0, &vertex_binding, 1);
    SDL_GPUBufferBinding index_binding{};
    index_binding.buffer = mesh.index_buffer;
    SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(pass, mesh.index_count, batch.list_count[list], 0, 0, 0);
    ++stats.instance_draw_calls;
}

void Renderer::Impl::DrawImpostorBatch(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, MeshPass mesh_pass, int list, bool ao_on,
                       const InstanceBatch& batch, SDL_GPUGraphicsPipeline*& bound_pipeline) {
    SDL_GPUGraphicsPipeline* pipeline =
        mesh_pass == kDepthPass ? impostor_pipelines[kDepthPass] : ShaderOf(batch.material).impostor[mesh_pass];
    if (pipeline == nullptr) {
        return;  // the shadow pass
    }
    if (pipeline != bound_pipeline) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        bound_pipeline = pipeline;
        SDL_BindGPUVertexStorageBuffers(pass, 0, &instance_buffer, 1);
    }
    const ImpostorData& impostor = impostors[batch.impostor_id - 1];
    ImpostorUniforms vertex_uniforms;
    vertex_uniforms.center_radius = glm::vec4(impostor.center, impostor.radius);
    vertex_uniforms.camera_frames = glm::vec4(0.0f, 0.0f, 0.0f, static_cast<float>(impostor.frames_per_side));  // camera at 0
    vertex_uniforms.batch = glm::vec4(static_cast<float>(batch.list_first[list]), 0.0f, 0.0f, 0.0f);
    SDL_PushGPUVertexUniformData(commands, 1, &vertex_uniforms, sizeof(vertex_uniforms));
    // The impostor's own values (entry_impostor.hlsli, impostor_depth.frag.hlsl).
    DrawUniforms draw = MakeDrawUniforms(batch.material);
    draw.engine = glm::vec4(kImpostorAlphaCutoff, kImpostorRoughness, temporal_noise_offset, impostor.has_occlusion ? 1.0f : 0.0f);
    draw.engine_more = glm::vec4(glm::clamp(batch.options.occlusion_direct, 0.0f, 1.0f), 0.0f, 0.0f, 0.0f);

    SDL_GPUTextureSamplerBinding atlases[kPassTextureSlots]{};
    atlases[0].texture = textures[impostor.color.id - 1];
    atlases[0].sampler = texture_sampler;
    atlases[1].texture = textures[impostor.normal.id - 1];
    atlases[1].sampler = texture_sampler;
    if (IsScenePass(mesh_pass)) {
        // The material's custom values: the third picture, or black (made with every impostor).
        const bool has_custom = (ShaderOf(batch.material).package.flags & kShaderHasCustom) != 0;
        SDL_GPUTextureSamplerBinding custom{};
        if (has_custom) {
            custom.texture = textures[(impostor.custom.id != 0 ? impostor.custom : impostor_custom_fallback).id - 1];
            custom.sampler = texture_sampler;
        }
        BindMaterial(commands, pass, mesh_pass, batch.material, ao_on, draw, atlases, has_custom ? &custom : nullptr);
    } else {
        SDL_PushGPUFragmentUniformData(commands, 2, &draw, sizeof(draw));
        SDL_BindGPUFragmentSamplers(pass, 0, atlases, 1);
    }

    const Mesh& card = meshes[batch.mesh_id - 1];
    SDL_GPUBufferBinding vertex_binding{};
    vertex_binding.buffer = card.vertex_buffer;
    SDL_BindGPUVertexBuffers(pass, 0, &vertex_binding, 1);
    SDL_GPUBufferBinding index_binding{};
    index_binding.buffer = card.index_buffer;
    SDL_BindGPUIndexBuffer(pass, &index_binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(pass, card.index_count, batch.list_count[list], 0, 0, 0);
    ++stats.instance_draw_calls;
}

void Renderer::Impl::CullInstances(const glm::mat4& view_projection, const Cascades* cascades) {
    instance_data.clear();
    ViewVolume volumes[kInstanceListCount];
    volumes[0] = MakeViewVolume(view_projection, true);
    for (int cascade = 0; cascade < kCascadeCount && cascades != nullptr; ++cascade) {
        volumes[1 + cascade] = MakeViewVolume(cascades->light_view_projection[cascade], false);
    }
    for (int spot = 0; spot < lights.shadowed_count; ++spot) {
        volumes[kSpotShadowList + spot] = MakeViewVolume(lights.spot_view_projection[spot], false);
    }
    for (InstanceBatch& batch : instance_batches) {
        // A sphere around the mesh; each instance moves and scales it.
        const Mesh& mesh = meshes[batch.mesh_id - 1];
        glm::vec4 local_center((mesh.bounds_min + mesh.bounds_max) * 0.5f, 1.0f);
        float local_radius = glm::length(mesh.bounds_max - mesh.bounds_min) * 0.5f;
        if (batch.impostor_id != 0) {
            // A card facing the camera stays within the model's sphere.
            const ImpostorData& impostor = impostors[batch.impostor_id - 1];
            local_center = glm::vec4(impostor.center, 1.0f);
            local_radius = impostor.radius;
        }
        // Each instance's sphere is computed once; the lists then only test it.
        instance_spheres.resize(batch.count);
        for (std::uint32_t i = 0; i < batch.count; ++i) {
            const glm::mat4& transform = instance_sources[batch.first_source + i];
            if (batch.terrain_id != 0) {
                // A terrain patch's matrix says: corner, size, and how tall the land in it is.
                const glm::vec3 extent(transform[0].x, transform[1].y, transform[2].z);
                instance_spheres[i] = glm::vec4(glm::vec3(transform[3]) + extent * 0.5f, glm::length(extent) * 0.5f);
                continue;
            }
            const glm::vec3 center = glm::vec3(transform * local_center);
            // xyz only: the fourth floats carry the brightness and the fade, not the size.
            const float radius = local_radius * std::sqrt(glm::max(glm::dot(glm::vec3(transform[0]), glm::vec3(transform[0])),
                                                                   glm::max(glm::dot(glm::vec3(transform[1]), glm::vec3(transform[1])),
                                                                            glm::dot(glm::vec3(transform[2]), glm::vec3(transform[2])))));
            instance_spheres[i] = glm::vec4(center, radius);
        }
        for (int list = 0; list < kInstanceListCount; ++list) {
            batch.list_first[list] = static_cast<std::uint32_t>(instance_data.size());
            batch.list_count[list] = 0;
            // Spot lights take shadows from instanced meshes that cast any, not from terrain or impostors.
            const bool wanted = list == 0                ? batch.options.draw_in_view
                                : list < kSpotShadowList ? cascades != nullptr && (batch.options.shadow_cascades >> (list - 1)) & 1
                                                         : list - kSpotShadowList < lights.shadowed_count && batch.terrain_id == 0 &&
                                                               batch.impostor_id == 0 && batch.options.shadow_cascades != 0;
            if (!wanted) {
                continue;
            }
            const ViewVolume& volume = volumes[list];
            // Visible instances are drawn nearest first: from the camera in the view, from
            // the sun in a cascade. Then the depth test rejects most hidden leaves before
            // their pixels are shaded, which matters most in shadow cascades, where tree
            // crowns overlap many times. Ties keep the instances' order, so the result is
            // the same on every run.
            const glm::mat4& list_projection = list == 0                ? view_projection
                                               : list < kSpotShadowList ? cascades->light_view_projection[list - 1]
                                                                        : lights.spot_view_projection[list - kSpotShadowList];
            // In a cascade, casters wholly behind its focus plane (Environment::shadow_focus_ahead)
            // are left out; terrain always casts.
            const glm::vec4 focus_plane =
                list >= 1 && list < kSpotShadowList && batch.terrain_id == 0 ? cascades->focus_plane[list - 1] : glm::vec4(0.0f);
            const bool focused = glm::vec3(focus_plane) != glm::vec3(0.0f);
            sorted_instances.clear();
            for (std::uint32_t i = 0; i < batch.count; ++i) {
                const glm::vec4& sphere = instance_spheres[i];
                // The mesh's box, turned as the instance is (its sphere is far too large for a
                // tall, thin thing such as a trunk).
                if (focused && IsBoxBehindPlane(instance_sources[batch.first_source + i], mesh.bounds_min, mesh.bounds_max, focus_plane)) {
                    continue;
                }
                if (!IsSphereOutside(volume, glm::vec3(sphere), sphere.w)) {
                    // In the picture, instances an earlier frame's depth hides are left out
                    // (never terrain: it is what hides).
                    if (list == 0 && batch.terrain_id == 0 && occlusion.ready && IsOccluded(glm::vec3(sphere), sphere.w)) {
                        ++stats.occlusion_culled;
                        continue;
                    }
                    const glm::vec4 clip = list_projection * glm::vec4(glm::vec3(sphere), 1.0f);
                    // The view uses distance along the view (w); a cascade, depth from the sun (z).
                    sorted_instances.emplace_back(list == 0 ? clip.w : clip.z, i);
                }
            }
            if (batch.terrain_id == 0) {
                std::sort(sorted_instances.begin(), sorted_instances.end());
            }
            for (const auto& [depth, i] : sorted_instances) {
                instance_data.push_back(instance_sources[batch.first_source + i]);
            }
            batch.list_count[list] = static_cast<std::uint32_t>(sorted_instances.size());
            if (list == 0) {
                stats.instances_drawn += static_cast<int>(batch.list_count[list]);
            } else {
                stats.shadow_instances += static_cast<int>(batch.list_count[list]);
            }
        }
        stats.instances_submitted += static_cast<int>(batch.count);
    }
}

void Renderer::Impl::AddDrawCommand(const DrawCommand& command) {
    if (IsBlended(command.material)) {
        if (current_view_model >= 0) {
            FatalError("Renderer: a view model (BeginViewModel) cannot have a blended material");
        }
        blended_commands.push_back(command);
    } else {
        draw_commands.push_back(command);
        draw_commands.back().view_model = current_view_model;
    }
}

void Renderer::Impl::DrawViewModels(FrameContext& frame, SDL_GPURenderPass* pass, MeshPass mesh_pass, const VertexFrameUniforms& base) {
    if (view_model_commands.empty()) {
        return;
    }
    // In front of everything: depth 1 is the near plane (reversed depth), and the view models'
    // whole range goes into the last thousandth of it.
    SDL_GPUViewport viewport{};
    viewport.w = frame.width;
    viewport.h = frame.height;
    viewport.min_depth = kViewModelDepth;
    viewport.max_depth = 1.0f;
    SDL_SetGPUViewport(pass, &viewport);
    const float aspect_ratio = static_cast<float>(config.width) / static_cast<float>(config.height);
    SDL_GPUGraphicsPipeline* bound_pipeline = nullptr;
    int pushed = -1;
    for (const std::uint32_t command_index : view_model_commands) {
        const DrawCommand& command = draw_commands[command_index];
        if (command.view_model != pushed) {
            const ViewModel& settings = view_models[static_cast<size_t>(command.view_model)];
            const glm::mat4 projection =
                glm::perspective(glm::radians(settings.vertical_fov_degrees), aspect_ratio, settings.far_plane, settings.near_plane);
            glm::mat4 shifted = projection;
            shifted[2][0] += frame.jitter_clip.x;
            shifted[2][1] += frame.jitter_clip.y;
            VertexFrameUniforms uniforms = base;
            uniforms.view_projection = shifted * frame.view;
            // Fixed to the camera: no motion from the camera's own turn or move.
            uniforms.motion_view_projection = projection * frame.view;
            uniforms.previous_view_projection = projection * frame.view;
            SDL_PushGPUVertexUniformData(frame.commands, 0, &uniforms, sizeof(uniforms));
            pushed = command.view_model;
        }
        BindMeshPipeline(pass, mesh_pass, command, bound_pipeline);
        ObjectUniforms object_uniforms = MakeObjectUniforms(command);
        object_uniforms.previous_model = object_uniforms.model;
        SDL_PushGPUVertexUniformData(frame.commands, 1, &object_uniforms, sizeof(object_uniforms));
        BindMaterial(frame.commands, pass, mesh_pass, command.material, false, MakeDrawUniforms(command));
        DrawCommandGeometry(pass, command);
    }
}

} // namespace poligon
