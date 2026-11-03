// Point and spot lights (Renderer::DrawLight): what one light brings to a point, and the lights
// a pixel's screen tile lists. The screen is cut into tiles; each holds a 64-bit mask of the
// lights that may reach it, so a pixel only visits the lights its tile lists. A shader that has
// its own light data (the volumetric fog) defines LIGHTS_NO_UNIFORMS and gets only the struct
// and LocalLightArriving.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_LIGHTS_HLSLI
#define POLIGON_LIGHTS_HLSLI

#ifdef LIGHTS_NO_UNIFORMS
struct LocalLight {
    float4 position_range;   // xyz: relative to the camera, w: no light beyond this distance
    float4 color_spot;       // rgb: color times intensity, w: 1 = spot light
    float4 direction_outer;  // xyz: a spot's axis, w: cosine of its outer angle
    float4 inner_shadow;     // x: cosine of the inner angle, y: shadow tile (-1 = none)
};
#else
#include "poligon/shadows.hlsli"
#endif

// The light of one point or spot light arriving at `position` (no shadow), and the way to it.
// It falls with the square of the distance (a white matte surface facing the light from 1 m
// shows its color times intensity) and fades smoothly to nothing at its range (the window of
// Karis, "Real Shading in Unreal Engine 4", 2013); a spot fades from its inner to its outer angle.
float3 LocalLightArriving(LocalLight light, float3 position, out float3 to_light, out float distance) {
    float3 offset = light.position_range.xyz - position;
    float distance_squared = dot(offset, offset);
    distance = sqrt(distance_squared);
    to_light = offset / max(distance, 1e-4);
    float ratio = distance / light.position_range.w;
    float window = saturate(1.0 - ratio * ratio * ratio * ratio);
    float3 arriving = light.color_spot.rgb * (window * window / max(distance_squared, 0.01));
    if (light.color_spot.w > 0.5) {
        arriving *= smoothstep(light.direction_outer.w, light.inner_shadow.x, dot(-to_light, light.direction_outer.xyz));
    }
    return arriving;
}

#ifndef LIGHTS_NO_UNIFORMS
// Only a light's position and range (enough to know whether it reaches a point).
float4 LoadLightPosition(int index) {
    return asfloat(light_data.Load4((uint)index * 64u));
}

LocalLight LoadLocalLight(int index) {
    uint start = (uint)index * 64u;
    LocalLight light;
    light.position_range = asfloat(light_data.Load4(start));
    light.color_spot = asfloat(light_data.Load4(start + 16u));
    light.direction_outer = asfloat(light_data.Load4(start + 32u));
    light.inner_shadow = asfloat(light_data.Load4(start + 48u));
    return light;
}

// The lights that may reach a pixel of the image drawn into, as two 32-bit masks.
uint2 LightMask(float2 pixel) {
    int2 tile = clamp(int2(pixel * pixel_to_tile.xy), int2(0, 0), int2(light_info.yz) - 1);
    int index = tile.y * (int)light_info.y + tile.x;
    uint4 pair = light_data.Load4(4096u + (uint)(index >> 1) * 16u);
    return (index & 1) != 0 ? pair.zw : pair.xy;
}

// One point or spot light as it arrives at a point, with its shadow for a spot light that has one.
float3 LocalLightWithShadow(LocalLight light, float3 position, float3 shadow_normal, out float3 to_local) {
    float local_distance;
    float3 arriving = LocalLightArriving(light, position, to_local, local_distance);
    if (light.inner_shadow.y >= 0.0) {
        arriving *= SpotShadow((int)light.inner_shadow.y, position, shadow_normal, local_distance);
    }
    return arriving;
}

// Point and spot light on a particle lit the simple way: all that arrives, whatever its facing.
float3 LocalLightsSimple(float2 pixel, float3 position) {
    float3 total = float3(0.0, 0.0, 0.0);
    uint2 mask = LightMask(pixel);
    [loop] for (int part = 0; part < 2; ++part) {
        uint bits = part == 0 ? mask.x : mask.y;
        [loop] while (bits != 0u) {
            uint bit = firstbitlow(bits);
            bits &= bits - 1u;
            float3 to_local;
            total += LocalLightWithShadow(LoadLocalLight(part * 32 + (int)bit), position, float3(0.0, 0.0, 0.0), to_local);
        }
    }
    return total;
}
#endif

#endif  // POLIGON_LIGHTS_HLSLI
