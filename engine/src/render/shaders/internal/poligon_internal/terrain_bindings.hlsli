// The terrain's own resources in the fragment variants of the terrain path (docs/en/shaders.md,
// Bindings): the picture of the land's color in slot 4 (since contract 1.3; a material on this path
// has four textures of its own), its heights, its layers' colors and normal maps in slots 5 to 7, its two weight
// images in slots 14 and 15 (the pass's slots, which the terrain's passes do not use), and its
// layers' repeats after the lights' buffer. A material on the terrain path has five textures of
// its own (slots 0 to 4). The values are in DrawUniforms (material_bindings.hlsli). Private to
// the engine: shaders use SampleTerrainLayers and TerrainSurface (poligon/terrain.hlsli).
#ifndef POLIGON_INTERNAL_TERRAIN_BINDINGS_HLSLI
#define POLIGON_INTERNAL_TERRAIN_BINDINGS_HLSLI

#if defined(POLIGON_PATH_TERRAIN) && !defined(POLIGON_STAGE_VERTEX)
// The land's color (TerrainColorMap): a layer per page, then the background's tiles.
[[vk::combinedImageSampler]][[vk::binding(4, 2)]]
Texture2DArray<float4> terrain_color_texture : register(t4, space2);
[[vk::combinedImageSampler]][[vk::binding(4, 2)]]
SamplerState terrain_color_sampler : register(s4, space2);

[[vk::combinedImageSampler]][[vk::binding(5, 2)]]
Texture2DArray<float> terrain_height_texture : register(t5, space2);
[[vk::combinedImageSampler]][[vk::binding(5, 2)]]
SamplerState terrain_height_sampler : register(s5, space2);

// Layer i's color and normal map are image i of these arrays.
[[vk::combinedImageSampler]][[vk::binding(6, 2)]]
Texture2DArray<float4> terrain_layer_colors : register(t6, space2);
[[vk::combinedImageSampler]][[vk::binding(6, 2)]]
SamplerState terrain_layer_color_sampler : register(s6, space2);
[[vk::combinedImageSampler]][[vk::binding(7, 2)]]
Texture2DArray<float4> terrain_layer_normals : register(t7, space2);
[[vk::combinedImageSampler]][[vk::binding(7, 2)]]
SamplerState terrain_layer_normal_sampler : register(s7, space2);

// Weights of layers 0 to 3 (red, green, blue, alpha) and 4 to 7; in the layer index mode
// four layer numbers (as bytes) and their weights.
[[vk::combinedImageSampler]][[vk::binding(14, 2)]]
Texture2DArray<float4> terrain_low_weights : register(t14, space2);
[[vk::combinedImageSampler]][[vk::binding(14, 2)]]
SamplerState terrain_low_weight_sampler : register(s14, space2);
[[vk::combinedImageSampler]][[vk::binding(15, 2)]]
Texture2DArray<float4> terrain_high_weights : register(t15, space2);
[[vk::combinedImageSampler]][[vk::binding(15, 2)]]
SamplerState terrain_high_weight_sampler : register(s15, space2);

// Per layer of the material, from terrain_layers.x on, 32 bytes each: where its repeat stands
// at the camera (xy at its own size, zw at the far reading's), then 1 / its tile size. Read as
// plain bytes, as SDL GPU gives Direct3D 12 a view without a structure. After the lights' buffer.
[[vk::binding(17, 2)]]
ByteAddressBuffer terrain_layer_data : register(t17, space2);

// The pixel's page (x) and its height of image value 1 (y), set by the entry before Surface.
static float2 poligon_terrain_page = float2(0.0, 0.0);
#endif

#endif  // POLIGON_INTERNAL_TERRAIN_BINDINGS_HLSLI
