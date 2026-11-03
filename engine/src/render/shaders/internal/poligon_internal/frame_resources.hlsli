// The frame's values and textures as every lit shader reads them: the frame's uniforms (uniform
// buffer 0 of the fragment shader), the shadow images, ambient occlusion, cloud shadow, sky
// occlusion, the sky light map, the point and spot lights (uniform buffer 3 and a storage
// buffer). Private to the engine: shaders use the functions of the public library
// (poligon/frame.hlsli and the headers that include it), never these names.
#ifndef POLIGON_INTERNAL_FRAME_RESOURCES_HLSLI
#define POLIGON_INTERNAL_FRAME_RESOURCES_HLSLI

// Where the frame's textures are bound. A shader that lays its slots out otherwise (the engine's
// terrain, water, decal and particle shaders) defines these before including any lighting
// header; otherwise the material layout holds (docs/en/shaders.md, Bindings): textures 0 to 7
// the material's, 8 to 12 the frame's, 13 to 15 the pass's, then ambient occlusion as a storage
// texture (16) and the lights' storage buffer (17).
#ifndef LIGHTING_SHADOW_BINDING
#define LIGHTING_SHADOW_BINDING 8
#define LIGHTING_SHADOW_T t8
#define LIGHTING_SHADOW_S s8
#define LIGHTING_SPOT_SHADOW_BINDING 9
#define LIGHTING_SPOT_SHADOW_T t9
#define LIGHTING_SPOT_SHADOW_S s9
#define LIGHTING_RADIANCE_BINDING 10
#define LIGHTING_RADIANCE_T t10
#define LIGHTING_RADIANCE_S s10
#define LIGHTING_CLOUD_BINDING 11
#define LIGHTING_CLOUD_T t11
#define LIGHTING_CLOUD_S s11
#define LIGHTING_SKY_BINDING 12
#define LIGHTING_SKY_T t12
#define LIGHTING_SKY_S s12
#define LIGHTING_AO_STORAGE 1
#define LIGHTING_AO_BINDING 16
#define LIGHTING_AO_T t16
#define LIGHTING_LIGHT_DATA_BINDING 17
#define LIGHTING_LIGHT_DATA_T t17
#endif

// All shadow cascades side by side in one depth image (2 x 2 tiles).
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_SHADOW_BINDING, 2)]]
Texture2D<float> shadow_texture : register(LIGHTING_SHADOW_T, space2);
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_SHADOW_BINDING, 2)]]
SamplerComparisonState shadow_sampler : register(LIGHTING_SHADOW_S, space2);

// Ambient occlusion computed from the depth image (XeGTAO, renderer/gtao.cpp), one value per screen pixel.
#ifdef LIGHTING_AO_STORAGE
// Read as a storage texture, with no sampler (SDL GPU binds it as a sampled image without one
// on Vulkan, as a shader resource on Direct3D 12): the material layout, which keeps all sixteen
// texture slots with samplers for the material, the frame and the pass.
[[vk::binding(LIGHTING_AO_BINDING, 2)]]
Texture2D<float> ao_texture : register(LIGHTING_AO_T, space2);
#else
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_AO_BINDING, 2)]]
Texture2D<float> ao_texture : register(LIGHTING_AO_T, space2);
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_AO_BINDING, 2)]]
SamplerState ao_sampler : register(LIGHTING_AO_S, space2);
#endif

// Share of sunlight that gets through the clouds, over the land around the camera
// (cloud_shadow.frag.hlsl).
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_CLOUD_BINDING, 2)]]
Texture2D<float> cloud_shadow_texture : register(LIGHTING_CLOUD_T, space2);
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_CLOUD_BINDING, 2)]]
SamplerState cloud_shadow_sampler : register(LIGHTING_CLOUD_S, space2);

// Share of the sky each place on the land sees (poligon/world/sky_occlusion.h).
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_SKY_BINDING, 2)]]
Texture2D<float> sky_occlusion_texture : register(LIGHTING_SKY_T, space2);
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_SKY_BINDING, 2)]]
SamplerState sky_occlusion_sampler : register(LIGHTING_SKY_S, space2);

// The sky light map: the sky with its clouds in every direction, blurred level by level as
// ever rougher surfaces reflect it (sky_capture and sky_prefilter in shaders/sky).
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_RADIANCE_BINDING, 2)]]
TextureCube<float4> sky_radiance_texture : register(LIGHTING_RADIANCE_T, space2);
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_RADIANCE_BINDING, 2)]]
SamplerState sky_radiance_sampler : register(LIGHTING_RADIANCE_S, space2);

// The shadows of up to four spot lights, 2 x 2 tiles (passes/spot_shadow_pass.cpp).
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_SPOT_SHADOW_BINDING, 2)]]
Texture2D<float> spot_shadow_texture : register(LIGHTING_SPOT_SHADOW_T, space2);
[[vk::combinedImageSampler]][[vk::binding(LIGHTING_SPOT_SHADOW_BINDING, 2)]]
SamplerComparisonState spot_shadow_sampler : register(LIGHTING_SPOT_SHADOW_S, space2);

cbuffer FrameUniforms : register(b0, space3) {
    float4x4 shadow_matrices[4];  // world position -> shadow image coordinates and depth, per cascade
    float4 cascade_far;           // distance from the camera where each cascade ends
    float4 cascade_texel;         // size in meters of one shadow image pixel, per cascade
    float4 camera_position;
    float4 camera_forward;
    float4 light_direction;       // xyz: direction the light travels, normalized
    float4 light_color;
    float4 ambient_sky;           // light arriving from above
    float4 ambient_ground;        // light arriving from below
    float4 sky_zenith;
    float4 sky_horizon;
    float4 sky_ground;
    float4 fog;                   // rgb: color, a: density per meter
    float4 options;               // x: shadows on, y: alpha to coverage on, z: sky reflections on, w: shadow texel size
    float4 screen;                // x: screen-space ambient occlusion on, y: tint by shadow cascade (debug)
    float4 cascade_scale;         // share of its tile's width and height each cascade uses
    float4 cloud_shadow_area;     // xy: world x and z of the cloud shadow image's corner, z: 1 / its size in meters, w: 1 = on
    float4 sky_occlusion_area;    // xy: world x and z of the sky occlusion map's first point, z: 1 / its size in meters, w: 1 = on
    float4 aerial;                // rgb: color of the haze of distance, a: its density per meter (0 = off)
    float4 foliage;               // x: how much sunlight thin leaves let through
    float4 sky_radiance;          // x: the sky light map's level for roughness 1, y: 1 = ambient light and reflections come from it, z: its level for ambient light, w: share of the sky's color in fog and haze
    float4 cascade_depth;         // meters across each cascade's depth range (towards the sun)
    float4 shadow_soft;           // x: penumbra width per meter from the caster (0 = fixed filter), y: widest filter, in filter widths
    // The blend pass : how to work out the volumetric fog in front of
    // a blended surface from the fog walked to the scene behind it.
    float4 blend_fog;             // x: 1 = volumetric fog, y: density at the base height, z: height falloff, w: base height relative to the camera
    float4 blend_screen;          // xy: scene image size in pixels, z: how far the fog was walked
    float4x4 blend_inverse_view_projection;
};

struct LocalLight {
    float4 position_range;   // xyz: relative to the camera, w: no light beyond this distance
    float4 color_spot;       // rgb: color times intensity, w: 1 = spot light
    float4 direction_outer;  // xyz: a spot's axis, w: cosine of its outer angle
    float4 inner_shadow;     // x: cosine of the inner angle, y: shadow tile (-1 = none)
};

cbuffer LightUniforms : register(b3, space3) {
    float4 light_info;            // x: light count, y, z: tiles across and down
    float4 pixel_to_tile;         // xy: tiles per pixel of the image drawn into
    float4x4 spot_shadow_matrices[4];
};

// 64 lights of 64 bytes, then 48 x 27 tiles, two per 16 bytes (xy the first, zw the second).
[[vk::binding(LIGHTING_LIGHT_DATA_BINDING, 2)]]
ByteAddressBuffer light_data : register(LIGHTING_LIGHT_DATA_T, space2);

#endif  // POLIGON_INTERNAL_FRAME_RESOURCES_HLSLI
