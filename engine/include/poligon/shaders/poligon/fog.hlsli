// Fog and the haze of distance.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_FOG_HLSLI
#define POLIGON_FOG_HLSLI

#include "poligon/frame.hlsli"
#include "poligon/sky_light.hlsli"

float3 ApplyAerialPerspective(float3 color, float3 world_position) {
    if (aerial.a <= 0.0) {
        return color;
    }
    float3 view = world_position - camera_position.xyz;
    float distance_to_camera = length(view);
    float3 direction = view / max(distance_to_camera, 0.001);
    float towards_sun = pow(saturate(dot(direction, -light_direction.xyz)), 6.0);
    float3 haze_color = aerial.rgb;
    if (sky_radiance.w > 0.0) {
        haze_color = lerp(haze_color, HorizonSky(direction), sky_radiance.w);
    }
    float3 haze = lerp(haze_color, haze_color * 0.5 + light_color.rgb * 0.35, towards_sun);
    return lerp(color, haze, 1.0 - exp(-distance_to_camera * aerial.a));
}

// Fog (Environment::fog_density; distant things fade into the fog color) and the haze of
// distance, for a point of a lit surface or a particle.
float3 ApplyDistanceFog(float3 color, float3 world_position) {
    if (fog.a > 0.0) {
        float distance_to_camera = length(camera_position.xyz - world_position);
        float fog_amount = 1.0 - exp(-distance_to_camera * fog.a);
        float3 fog_color = fog.rgb;
        if (sky_radiance.w > 0.0) {
            fog_color = lerp(fog_color, HorizonSky(world_position - camera_position.xyz), sky_radiance.w);
        }
        color = lerp(color, fog_color, fog_amount);
    }
    return ApplyAerialPerspective(color, world_position);
}

#endif  // POLIGON_FOG_HLSLI
