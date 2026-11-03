// Light from the sky: the sky light map, the share of the sky a place sees.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_SKY_LIGHT_HLSLI
#define POLIGON_SKY_LIGHT_HLSLI

#include "poligon/frame.hlsli"

// The sky light map in a direction, as a surface of the given roughness (0..1) reflects it.
float3 SkyRadiance(float3 direction, float roughness) {
    return sky_radiance_texture.SampleLevel(sky_radiance_sampler, direction, roughness * sky_radiance.x).rgb;
}

// The light a matte surface facing `normal` gets from the whole sky (and ground) before it.
float3 SkyIrradiance(float3 normal) {
    return sky_radiance_texture.SampleLevel(sky_radiance_sampler, normal, sky_radiance.z).rgb;
}

// Share of the sky a place sees (1 without a map). The map holds the ground's view; a point
// higher up (a tree's crown) gets the same value, which darkens crowns a little too much.
float SkyVisibility(float3 world_position, float3 normal) {
    if (sky_occlusion_area.w < 0.5) {
        return 1.0;
    }
    float2 uv = (world_position.xz - sky_occlusion_area.xy) * sky_occlusion_area.z;
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return 1.0;
    }
    return sky_occlusion_texture.SampleLevel(sky_occlusion_sampler, uv, 0.0);
}

// Distant things fade into the haze: bluish away from the sun, warm and bright towards it.
// The sky a little above the horizon in the direction's bearing, somewhat blurred (the
// level for roughness 1/3, which still leaves the ground below the horizon out): the color
// fog and haze take far away, from the sky light map, so with its clouds.
float3 HorizonSky(float3 direction) {
    float2 bearing = normalize(direction.xz + float2(0.0, 1e-4));
    return sky_radiance_texture.SampleLevel(sky_radiance_sampler, normalize(float3(bearing.x, 0.15, bearing.y)), sky_radiance.x / 3.0).rgb;
}

#endif  // POLIGON_SKY_LIGHT_HLSLI
