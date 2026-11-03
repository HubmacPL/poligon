// Where a render pass's values and textures are bound in each stage (docs/en/shaders.md,
// Level 3). poligon_shader_tool compiles a pass once to read what it declares
// (POLIGON_REFLECTION: textures by declaration order) and then once per stage, with
// POLIGON_TEXTURE_SLOT_<name> and the register names defined for every texture. SDL GPU's
// layout: fragment stage textures in space2 and uniform buffers in space3; vertex stage storage
// buffers in space0 and uniform buffers in space1; compute stage sampled textures in space0,
// written ones in space1, uniform buffers in space2. Private to the engine.
#ifndef POLIGON_INTERNAL_PASS_BINDINGS_HLSLI
#define POLIGON_INTERNAL_PASS_BINDINGS_HLSLI

#if defined(POLIGON_REFLECTION)
// Sampled textures in set 8, their samplers in set 10, storage textures in set 11, each with
// its order of declaration as its binding. Nothing is drawn with this.
#define POLIGON_PASS_TEXTURE(TYPE, NAME) \
    [[vk::binding(__COUNTER__, 8)]] TYPE NAME; \
    [[vk::binding(__COUNTER__, 10)]] SamplerState NAME##_sampler;
#define POLIGON_PASS_STORAGE_TEXTURE(TYPE, NAME) \
    [[vk::binding(__COUNTER__, 11)]] TYPE NAME;
#define POLIGON_PASS_UNIFORM_SPACE space3
#elif defined(POLIGON_STAGE_VERTEX)
// Only the fragment stage reads textures; unused here, they leave the compiled shader.
#define POLIGON_PASS_TEXTURE(TYPE, NAME) \
    TYPE NAME; \
    SamplerState NAME##_sampler;
#define POLIGON_PASS_STORAGE_TEXTURE(TYPE, NAME) \
    static_assert(false, "POLIGON_PASS_STORAGE_TEXTURE is for compute passes (PASS_KIND_COMPUTE)");
#define POLIGON_PASS_UNIFORM_SPACE space1
#elif defined(POLIGON_STAGE_COMPUTE)
#define POLIGON_PASS_TEXTURE(TYPE, NAME) \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 0)]] \
    TYPE NAME : register(POLIGON_TEXTURE_T_##NAME, space0); \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 0)]] \
    SamplerState NAME##_sampler : register(POLIGON_TEXTURE_S_##NAME, space0);
#define POLIGON_PASS_STORAGE_TEXTURE(TYPE, NAME) \
    [[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 1)]] TYPE NAME : register(POLIGON_TEXTURE_U_##NAME, space1);
#define POLIGON_PASS_UNIFORM_SPACE space2
#else
#define POLIGON_PASS_TEXTURE(TYPE, NAME) \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 2)]] \
    TYPE NAME : register(POLIGON_TEXTURE_T_##NAME, space2); \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 2)]] \
    SamplerState NAME##_sampler : register(POLIGON_TEXTURE_S_##NAME, space2);
#define POLIGON_PASS_STORAGE_TEXTURE(TYPE, NAME) \
    static_assert(false, "POLIGON_PASS_STORAGE_TEXTURE is for compute passes (PASS_KIND_COMPUTE)");
#define POLIGON_PASS_UNIFORM_SPACE space3
#endif

// The frame (uniform buffer 0) and the pass's parameters (1), the same in every stage
// (RenderPassFrameUniforms in engine/src/render/renderer/render_passes.cpp).
cbuffer PassFrameUniforms : register(b0, POLIGON_PASS_UNIFORM_SPACE) {
    float4x4 pass_view_projection;
    float4x4 pass_inverse_view_projection;
    float4x4 pass_unjittered_view_projection;
    float4x4 pass_previous_view_projection;
    float4 pass_projection_info;
    float4 pass_camera;         // xyz: the camera's world position, w: time
    float4 pass_sizes;          // xy: the pass's image size, zw: the scene's drawn size
    float4 pass_output;         // xy: output size, zw: jitter in drawn pixels
    float4 pass_sun_direction;  // xyz, w: frame index
    float4 pass_sun_color;      // rgb, a: 1 = TAA on
    float4 pass_flags;          // x: 1 = histories hold the previous frame
};
cbuffer PassParameterUniforms : register(b1, POLIGON_PASS_UNIFORM_SPACE) {
    PassParameters pass_parameters;
};

#endif  // POLIGON_INTERNAL_PASS_BINDINGS_HLSLI
