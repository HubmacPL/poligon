// Where a material's own values and textures are bound in each stage (docs/en/shaders.md,
// Bindings). poligon_shader_tool compiles a material once to read what it declares
// (POLIGON_REFLECTION: textures by declaration order) and then once per variant, with
// POLIGON_TEXTURE_SLOT_<name>, POLIGON_TEXTURE_T_<name> and POLIGON_TEXTURE_S_<name> defined for
// every texture. Private to the engine.
#ifndef POLIGON_INTERNAL_MATERIAL_BINDINGS_HLSLI
#define POLIGON_INTERNAL_MATERIAL_BINDINGS_HLSLI

#if defined(POLIGON_REFLECTION)
// Each texture with its order of declaration as its binding: fragment textures in set 8,
// vertex textures in set 9, their samplers in set 10. Nothing is drawn with this.
#define POLIGON_MATERIAL_TEXTURE(TYPE, NAME) \
    [[vk::binding(__COUNTER__, 8)]] TYPE NAME; \
    [[vk::binding(__COUNTER__, 10)]] SamplerState NAME##_sampler;
#define POLIGON_MATERIAL_VERTEX_TEXTURE(TYPE, NAME) \
    [[vk::binding(__COUNTER__, 9)]] TYPE NAME; \
    [[vk::binding(__COUNTER__, 10)]] SamplerState NAME##_sampler;
#elif defined(POLIGON_STAGE_VERTEX)
// Fragment textures are declared but not bound (only the fragment stage reads them; unused,
// they leave the compiled shader); vertex textures take slots 0 to 3 of the vertex stage.
#define POLIGON_MATERIAL_TEXTURE(TYPE, NAME) \
    TYPE NAME; \
    SamplerState NAME##_sampler;
#define POLIGON_MATERIAL_VERTEX_TEXTURE(TYPE, NAME) \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 0)]] \
    TYPE NAME : register(POLIGON_TEXTURE_T_##NAME, space0); \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 0)]] \
    SamplerState NAME##_sampler : register(POLIGON_TEXTURE_S_##NAME, space0);
#else
// Fragment textures take slots 0 to 7 of the fragment stage.
#define POLIGON_MATERIAL_TEXTURE(TYPE, NAME) \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 2)]] \
    TYPE NAME : register(POLIGON_TEXTURE_T_##NAME, space2); \
    [[vk::combinedImageSampler]][[vk::binding(POLIGON_TEXTURE_SLOT_##NAME, 2)]] \
    SamplerState NAME##_sampler : register(POLIGON_TEXTURE_S_##NAME, space2);
#define POLIGON_MATERIAL_VERTEX_TEXTURE(TYPE, NAME) \
    TYPE NAME; \
    SamplerState NAME##_sampler;
#endif

// The material's values: the engine's part, then MaterialParameters. The draw's own data: the
// engine's part, then MaterialDrawData (in the vertex stage also the previous frame's).
// material_engine: x the alpha cutoff (0: none), y unused, z unused, w the frame's noise offset.
// draw_engine: what an engine path passes per draw (impostors: their cutoff, roughness, noise,
// occlusion; see entry_impostor.hlsli).
#ifdef POLIGON_STAGE_VERTEX
cbuffer MaterialUniforms : register(b2, space1) {
    float4 material_engine;
    MaterialParameters material;
};
cbuffer DrawUniforms : register(b3, space1) {
    float4 draw_engine;
    float4 draw_engine_more;
    MaterialDrawData poligon_draw;
    MaterialDrawData poligon_previous_draw;
};
#else
cbuffer MaterialUniforms : register(b1, space3) {
    float4 material_engine;
    MaterialParameters material;
};
cbuffer DrawUniforms : register(b2, space3) {
    float4 draw_engine;
    float4 draw_engine_more;
#ifdef POLIGON_PATH_TERRAIN
    // The terrain's look (TerrainMaterial), read by SampleTerrainLayers (poligon/terrain.hlsli).
    float4 terrain_map;            // z: meters between points
    float4 terrain_map_heights;    // x: 1 = every page has its own weights, y: 1 = layer index mode, zw: 1 / number of points along x and z (of a page)
    float4 terrain_steep;          // x, y: cosine of the slope where the steep color starts and where it is complete, z: number of layers, w: 1 = layer textures given
    float4 terrain_steep_color;    // rgb: color of steep slopes, a: roughness of the whole terrain
    float4 terrain_weight_map;     // xy: height map point -> weight image coordinate scale, zw: offset
    float4 terrain_layers;         // x: the material's first entry in terrain_layer_data, y: far tile scale
    float4 terrain_shift;          // xy: camera-relative x, z -> the terrain's own (for the mottling)
    // The picture of the land's color (TerrainColorMap), read by SampleTerrainLayers:
    float4 terrain_color_look;             // x: the background's tiles along z (0 = no picture), y, z: near and far distance, w: tint
    float4 terrain_color_page;             // xy: page point -> layer coordinate scale, zw: offset
    float4 terrain_color_background;       // xy: camera-relative x, z -> meters from the land's first point, z: 1 / meters of a tile, w: tiles along x
    float4 terrain_color_background_more;  // x: first background layer, y: margin / layer pixels, z: covered / layer pixels, w: 1 = paged
#endif
#ifdef POLIGON_PATH_WATER
    // The water's look (WaterMaterial) and the frame's water settings, read by poligon/water.hlsli.
    float4x4 water_view_projection;
    float4x4 water_inverse_view_projection;
    float4 water_absorption;    // rgb: share of light lost per meter of water, a: how fast the water's own color takes over per meter
    float4 water_color;         // rgb: color of the light the water scatters back, a: roughness of the surface
    float4 water_waves;         // x: size of the waves in meters, y: their strength, z: time in seconds, w: refraction strength
    float4 water_wind;          // xy: wind direction, z: wind strength, w: water depth over which the shore fades in, meters
    float4 water_screen;        // xy: size of the drawn image, z: reflection steps (0 = sky only), w: longest reflection, meters
    float4 water_noise_shift;   // xyz: added to camera-relative positions for world-fixed waves
    float4 water_sky_mirror;    // x: 1 = the sky comes from the sky mirror map
    float4 water_sky_exposure;  // see SkyExposureScale
    float4 water_far_color;     // rgb: color of deep water far away (lit as water_color), a: how much it takes over in full
    float4 water_reflect;       // x: share of reflection kept, y: distance at which far_color starts, z: the sky mirror map's last level, w: 1 = small waves become roughness
#endif
    MaterialDrawData poligon_draw;
};
#endif

#if (defined(MATERIAL_BLEND) || defined(POLIGON_VARIANT_FRAGMENT_BLEND)) && !defined(POLIGON_STAGE_VERTEX)
// A material in the blend pass: the volumetric fog image (rgb: light the fog adds in front of
// the scene, a: the part of the scene let through) and the scene's depth (the depth pass's
// image), slots 14 and 15; with MATERIAL_READS_SCENE the scene's color behind the surface in
// slot 7, the material's last (such a material has seven textures of its own).
[[vk::combinedImageSampler]][[vk::binding(14, 2)]]
Texture2D<float4> fog_texture : register(t14, space2);
[[vk::combinedImageSampler]][[vk::binding(14, 2)]]
SamplerState fog_sampler : register(s14, space2);

[[vk::combinedImageSampler]][[vk::binding(15, 2)]]
Texture2D<float> scene_depth_texture : register(t15, space2);
[[vk::combinedImageSampler]][[vk::binding(15, 2)]]
SamplerState scene_depth_sampler : register(s15, space2);

#ifdef MATERIAL_READS_SCENE
[[vk::combinedImageSampler]][[vk::binding(7, 2)]]
Texture2D<float4> scene_color_texture : register(t7, space2);
[[vk::combinedImageSampler]][[vk::binding(7, 2)]]
SamplerState scene_color_sampler : register(s7, space2);
#endif

#ifdef MATERIAL_READS_SCENE
// The scene behind a blended surface as it is before the blend pass (opaque things, water,
// fog), at a point of the screen given in texture coordinates ((0, 0) top-left), and its depth
// at a pixel (reversed: 1 near, 0 the sky). For refraction: read a little off the pixel's own
// place where the surface bends the view.
float3 SceneColor(float2 uv) {
    return scene_color_texture.SampleLevel(scene_color_sampler, uv, 0.0).rgb;
}
float SceneDepth(float2 pixel) {
    return scene_depth_texture.Load(int3(int2(pixel), 0));
}
// The screen's size in pixels (the drawn size, which is smaller than the output with upscaling).
float2 SceneSize() {
    return blend_screen.xy;
}
#endif
#endif

#endif  // POLIGON_INTERNAL_MATERIAL_BINDINGS_HLSLI
