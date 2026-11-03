// The water's own resources in the water path's fragment variant (docs/en/shaders.md, Bindings):
// the brightness automatic exposure is adapted to and the sky mirror map in slots 6 and 7, the
// scene as drawn before the water and its depth (copies: the water writes depth) in slots 14
// and 15. A material on the water path has six textures of its own (slots 0 to 5). The values
// are in DrawUniforms (material_bindings.hlsli). Private to the engine: shaders use the
// functions of poligon/water.hlsli.
#ifndef POLIGON_INTERNAL_WATER_BINDINGS_HLSLI
#define POLIGON_INTERNAL_WATER_BINDINGS_HLSLI

#if defined(POLIGON_PATH_WATER) && !defined(POLIGON_STAGE_VERTEX)
// The brightness automatic exposure is adapted to (white without it), and the sky as drawn.
[[vk::combinedImageSampler]][[vk::binding(6, 2)]]
Texture2D<float> water_luminance_texture : register(t6, space2);
[[vk::combinedImageSampler]][[vk::binding(6, 2)]]
SamplerState water_luminance_sampler : register(s6, space2);
[[vk::combinedImageSampler]][[vk::binding(7, 2)]]
TextureCube<float4> water_sky_mirror_texture : register(t7, space2);
[[vk::combinedImageSampler]][[vk::binding(7, 2)]]
SamplerState water_sky_mirror_sampler : register(s7, space2);

// The scene as drawn before the water, and its depth.
[[vk::combinedImageSampler]][[vk::binding(14, 2)]]
Texture2D<float4> water_scene_texture : register(t14, space2);
[[vk::combinedImageSampler]][[vk::binding(14, 2)]]
SamplerState water_scene_sampler : register(s14, space2);
[[vk::combinedImageSampler]][[vk::binding(15, 2)]]
Texture2D<float> water_scene_depth_texture : register(t15, space2);
[[vk::combinedImageSampler]][[vk::binding(15, 2)]]
SamplerState water_scene_depth_sampler : register(s15, space2);
#endif

#endif  // POLIGON_INTERNAL_WATER_BINDINGS_HLSLI
