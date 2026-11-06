// Water surfaces as functions (docs/en/shaders.md, Water path), the steps of Renderer::DrawWater:
// 1. WaterSurface: small waves tilt the surface by moving noise (three sizes, drifting
//    downwind), so it ripples without any geometry. With WaterMaterial::
//    far_waves_as_roughness, waves smaller than a pixel are taken out of the direction and kept
//    as MaterialSurface::normal_variance instead (in the way of Toksvig's and LEAN mapping):
//    far water, whose waves no pixel can show, still reflects as a rough surface.
// 2. WaterRefraction: what lies under the water, the scene read a little off to the side
//    where waves bend the view, dimmed by how far light travels through the water (each color
//    lost at its own rate per meter, red fastest), while the water's own color (the surface's
//    base_color), lit by sky and sun, takes over with depth.
// 3. WaterReflection: a ray reflected off the surface walked through the depth image
//    (screen-space reflections); where it meets something on screen, that is mirrored;
//    elsewhere the sky.
// 4. WaterFresnel and WaterSunHighlight: the share of each by Fresnel's law for the rough
//    surface, plus the sun's highlight, shadowed like everything else.
// DefaultWater puts them together; a material defining Water (MATERIAL_HAS_WATER) replaces it
// and may call them in parts. The engine then adds fog and fades the surface into the ground
// at the shore (times the surface's alpha). POLIGON_PATH_WATER is defined in the water path's
// fragment variant; elsewhere these functions give plain values and the scene functions black.
// Included by poligon/material.hlsli. Part of the engine's public HLSL library.
#ifndef POLIGON_WATER_HLSLI
#define POLIGON_WATER_HLSLI

#include "poligon/depth.hlsli"
#include "poligon/shadows.hlsli"
#include "poligon/sky.hlsli"
#include "poligon/sky_light.hlsli"
#include "poligon_internal/water_bindings.hlsli"

// What lies under a pixel of water, worked out once (MakeWaterInput).
struct WaterInput {
    float3 position;        // the surface, relative to the camera
    float3 to_camera;       // unit vector towards the camera
    float2 uv;              // the pixel on screen, (0, 0) top-left
    float3 ground;          // what the scene shows straight under the pixel (far below for the sky)
    float depth;            // meters of water above that ground
    float distance;         // meters to the camera
    float sun_visibility;   // the sun's shadows and the clouds' at the surface
};

#if defined(POLIGON_PATH_WATER) && !defined(POLIGON_STAGE_VERTEX)
// The scene as drawn before the water at a point of the screen, and its depth (reversed: 1 near,
// 0 the sky).
float3 WaterSceneColor(float2 uv) {
    return water_scene_texture.SampleLevel(water_scene_sampler, uv, 0.0).rgb;
}
float WaterSceneDepth(float2 uv) {
    return water_scene_depth_texture.SampleLevel(water_scene_depth_sampler, uv, 0.0);
}

// Random value for a whole-number position, from integer arithmetic (stays exact far from
// the origin, where sin-based hashes break up).
float PoligonWaterHashPoint(float2 cell) {
    uint2 q = uint2(int2(cell) + int2(32768, 32768));
    uint h = q.x * 0x8DA6B343u ^ q.y * 0xD8163841u;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    return float(h & 0xFFFFFFu) / 16777216.0;
}

// Smooth noise and how fast it changes along x and y.
float3 PoligonWaterNoiseWithSlope(float2 p) {
    float2 cell = floor(p);
    float2 f = p - cell;
    float2 u = f * f * (3.0 - 2.0 * f);
    float2 du = 6.0 * f * (1.0 - f);
    float a = PoligonWaterHashPoint(cell);
    float b = PoligonWaterHashPoint(cell + float2(1.0, 0.0));
    float c = PoligonWaterHashPoint(cell + float2(0.0, 1.0));
    float d = PoligonWaterHashPoint(cell + float2(1.0, 1.0));
    float k = a - b - c + d;
    float value = a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y;
    float2 slope = du * float2(b - a + k * u.y, c - a + k * u.x);
    return float3(value, slope);
}

// The variance of the noise's slope along one axis, for values spread evenly over 0..1
// (computed numerically: 0.1487).
static const float kWaterNoiseSlopeVariance = 0.1487;

// The slope of the water surface at a place (world-fixed: camera-relative plus the noise
// shift): three sizes of noise drifting downwind, each WaterMaterial::wave_size / 2.3^octave
// wide, not yet scaled by the waves' strength. `footprint` is the width of water one pixel
// covers there: a size of waves narrower than about a pixel is faded out of the slope, and the
// variance of its slopes (per axis) is returned in `hidden_variance` instead.
float2 WaterWaveSlope(float2 place, float footprint, out float hidden_variance) {
    float size = max(water_waves.x, 0.05);
    float2 drift = water_wind.xy * (0.4 + water_wind.z) * water_waves.z;
    float2 slope = float2(0.0, 0.0);
    float amplitude = 1.0;
    float scale = 1.0 / size;
    hidden_variance = 0.0;
    [unroll] for (int octave = 0; octave < 3; ++octave) {
        float2 offset = drift * (1.0 + octave * 0.6) + float2(octave * 17.0, octave * 31.0);
        // Seen whole while a pixel is under a quarter of the waves' width, gone at a whole width.
        float hidden = smoothstep(0.25, 1.0, footprint * scale);
        float weight = amplitude * scale * size;
        slope += PoligonWaterNoiseWithSlope(place * scale + offset * scale).yz * weight * (1.0 - hidden);
        hidden_variance += kWaterNoiseSlopeVariance * weight * weight * hidden;
        amplitude *= 0.45;
        scale *= 2.3;
    }
    return slope;
}

// The engine's water surface at a pixel: the waves (WaterMaterial::wave_size, wave_strength,
// the wind), WaterMaterial::color as the color of the light the water scatters back,
// WaterMaterial::roughness. What the water path draws for a material without Surface. Call it
// outside branches that differ from pixel to pixel (it takes derivatives).
MaterialSurface WaterSurface(SurfaceInput input) {
    float3 position = input.world_position;
    // Waves are fixed in the world: positions here are relative to the camera. A pixel's
    // footprint is its longer side on the water (stretched along the view at a grazing angle).
    float footprint = max(length(ddx(position.xz)), length(ddy(position.xz))) * water_reflect.w;
    float hidden_variance;
    float wave_scale = water_waves.y * (0.5 + 0.5 * water_wind.z);
    float2 slope = WaterWaveSlope(position.xz + water_noise_shift.xz, footprint, hidden_variance) * wave_scale;
    MaterialSurface surface;
    surface.base_color = water_color.rgb;
    surface.alpha = 1.0;
    surface.normal = normalize(float3(-slope.x, 1.0, -slope.y));
    surface.geometric_normal = float3(0.0, 1.0, 0.0);
    surface.metallic = 0.0;
    surface.roughness = water_color.a;
    surface.occlusion = 1.0;
    surface.direct_occlusion = 1.0;
    surface.emission = float3(0.0, 0.0, 0.0);
    surface.translucent = false;
    // The variance per axis of the slopes the pixel averages over (sigma squared).
    surface.normal_variance = hidden_variance * wave_scale * wave_scale;
    surface.custom = (MaterialCustom)0;
    return surface;
}

WaterInput MakeWaterInput(SurfaceInput input) {
    WaterInput water;
    water.position = input.world_position;
    water.to_camera = normalize(camera_position.xyz - water.position);
    water.uv = input.pixel / water_screen.xy;
    // Depth 0 is the sky: treat it as very deep water.
    float ground_depth = water_scene_depth_texture.Load(int3(int2(input.pixel), 0));
    water.ground = ground_depth > 0.0 ? WorldPositionFromDepth(water.uv, ground_depth, water_inverse_view_projection)
                                      : water.position - water.to_camera * 1000.0;
    water.depth = max(water.position.y - water.ground.y, 0.0);
    water.distance = length(camera_position.xyz - water.position);
    water.sun_visibility = SunVisibility(water.position, float3(0.0, 1.0, 0.0)) * CloudShadow(water.position);
    return water;
}

// The light reaching the water's own color: the sky's and part of the sun's.
float3 WaterLightInWater(WaterInput water) {
    float3 to_light = -light_direction.xyz;
    return ambient_sky.rgb + light_color.rgb * saturate(to_light.y) * water.sun_visibility * 0.35;
}

// What is seen through the surface: the scene under it bent by the waves, dimmed by the water
// (WaterMaterial::absorption), the surface's base_color taking over with depth
// (WaterMaterial::scattering) and, far away, WaterMaterial::far_color.
float3 WaterRefraction(MaterialSurface surface, WaterInput water) {
    float3 position = water.position;
    float2 bent_uv = water.uv + surface.normal.xz * water_waves.w * saturate(water.depth * 0.5);
    float bent_depth = WaterSceneDepth(bent_uv);
    float3 bent_ground = bent_depth > 0.0 ? WorldPositionFromDepth(bent_uv, bent_depth, water_inverse_view_projection)
                                          : position - water.to_camera * 1000.0;
    if (bent_ground.y > position.y - 0.01) {
        // The bent view lands on something above the water (a shore stone, a reed): look straight.
        bent_uv = water.uv;
        bent_ground = water.ground;
    }
    float path = length(bent_ground - position);
    float3 under = WaterSceneColor(bent_uv);
    float3 transmitted = exp(-water_absorption.rgb * path);
    float3 light_in_water = WaterLightInWater(water);
    float scattered = 1.0 - exp(-water_absorption.a * path);
    float3 refracted = under * transmitted + surface.base_color * light_in_water * scattered;
    float far = water_far_color.a * smoothstep(water_reflect.y, 2.0 * water_reflect.y, water.distance);
    return lerp(refracted, water_far_color.rgb * light_in_water, far);
}

// What the surface mirrors: the sky (from the sky light map, or the sky mirror map with the
// sky's own brightness), or what a reflected ray meets on screen (Environment::
// water_reflection_steps).
float3 WaterReflection(MaterialSurface surface, WaterInput water) {
    float3 position = water.position;
    float3 reflected_direction = reflect(-water.to_camera, surface.normal);
    reflected_direction.y = abs(reflected_direction.y);  // waves never mirror the ground under the water
    // Waves too small to see: the facets that face the viewer tilt the reflection upwards,
    // on average by twice their mean slope (0.8 sigma), and blur it like a surface of GGX
    // roughness alpha = sqrt(2) sigma (Beckmann's slope variance is alpha^2 / 2 per axis).
    float sigma = sqrt(surface.normal_variance);
    float wave_alpha = sqrt(2.0 * surface.normal_variance);
    if (sigma > 0.0) {
        reflected_direction.y = max(reflected_direction.y, 1.6 * sigma);
        reflected_direction = normalize(reflected_direction);
    }
    // The sky with its clouds from the sky light map (its level for that roughness, perceptual
    // roughness being sqrt(alpha)); without it, the sky's colors.
    float3 reflection = sky_radiance.y > 0.5 ? SkyRadiance(reflected_direction, sqrt(wave_alpha))
                                             : SkyColor(reflected_direction, sky_zenith.rgb, sky_horizon.rgb, sky_ground.rgb);
    if (water_sky_mirror.x > 0.5) {
        // The mirror map's smaller levels are plain averages: the level whose pixels are as
        // wide as the reflection's spread (about 1.3 alpha, the lobe's width at half height);
        // a pixel of level 0 spans 90 degrees / 64.
        float mirror_level = clamp(log2(max(1.3 * wave_alpha / (1.5708 / 64.0), 1.0)), 0.0, water_reflect.z);
        reflection = water_sky_mirror_texture.SampleLevel(water_sky_mirror_sampler, reflected_direction, mirror_level).rgb *
                     SkyExposureScale(water_sky_exposure, water_luminance_texture.Load(int3(0, 0, 0)));
    }
    int steps = (int)water_screen.z;
    if (steps > 0) {
        float travelled = 0.0;
        float step_length = max(0.5, length(camera_position.xyz - position) * 0.02);
        float growth = pow(max(water_screen.w / (step_length * steps), 1.0), 1.0 / steps);
        [loop] for (int i = 0; i < steps; ++i) {
            travelled += step_length;
            step_length *= growth;
            float3 ray = position + reflected_direction * travelled;
            float4 clip = mul(water_view_projection, float4(ray, 1.0));
            if (clip.w <= 0.0) {
                break;
            }
            float2 ray_uv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
            if (any(ray_uv < 0.0) || any(ray_uv > 1.0)) {
                break;
            }
            float scene_depth = WaterSceneDepth(ray_uv);
            float ray_depth = clip.z / clip.w;
            // Reversed depth: the ray is behind what the screen shows when its depth is smaller.
            if (scene_depth > 0.0 && ray_depth < scene_depth) {
                float3 hit = WorldPositionFromDepth(ray_uv, scene_depth, water_inverse_view_projection);
                float behind = length(ray - camera_position.xyz) - length(hit - camera_position.xyz);
                if (behind < step_length * 1.5 + 0.3) {
                    float2 edge = saturate(min(ray_uv, 1.0 - ray_uv) * 12.0);
                    float fade = edge.x * edge.y * (1.0 - (float)i / steps);
                    reflection = lerp(reflection, WaterSceneColor(ray_uv), fade);
                }
                break;
            }
        }
    }
    return reflection;
}

// The share reflected, by Fresnel's law. Over a rough surface the facets facing the viewer see
// it less grazing: the cosine is taken as sqrt(n.v^2 + sigma^2).
float WaterFresnel(MaterialSurface surface, WaterInput water) {
    float n_dot_v = saturate(dot(surface.normal, water.to_camera));
    float facet_n_dot_v = saturate(sqrt(n_dot_v * n_dot_v + surface.normal_variance));
    return 0.02 + 0.98 * pow(1.0 - facet_n_dot_v, 5.0);
}

// The sun's highlight on the waves, `strength` times (DefaultWater: WaterMaterial::reflection),
// its roughness the surface's with the hidden waves': alpha^2 = alpha_water^2 + 2 sigma^2.
float3 WaterSunHighlight(MaterialSurface surface, WaterInput water, float fresnel, float strength) {
    float3 to_light = -light_direction.xyz;
    float base_alpha = max(surface.roughness, 0.02) * max(surface.roughness, 0.02);
    float roughness = sqrt(sqrt(base_alpha * base_alpha + 2.0 * surface.normal_variance));
    float3 half_vector = normalize(to_light + water.to_camera);
    float n_dot_h = saturate(dot(surface.normal, half_vector));
    float n_dot_l = saturate(dot(surface.normal, to_light));
    float a2 = roughness * roughness * roughness * roughness;
    float denominator = n_dot_h * n_dot_h * (a2 - 1.0) + 1.0;
    float distribution = a2 / (kPi * denominator * denominator);
    return light_specular.rgb * water.sun_visibility * distribution * fresnel * strength * n_dot_l * 0.25;
}

// The engine's water: refraction and reflection mixed by Fresnel's law, the reflected part and
// the sun's highlight times WaterMaterial::reflection, plus the surface's emission.
float3 DefaultWater(MaterialSurface surface, WaterInput water) {
    float3 refracted = WaterRefraction(surface, water);
    float3 reflection = WaterReflection(surface, water);
    float fresnel = WaterFresnel(surface, water);
    float3 color = refracted * (1.0 - fresnel) + reflection * fresnel * water_reflect.x;
    color += WaterSunHighlight(surface, water, fresnel, water_reflect.x);
    return color + surface.emission;
}
#else
// Outside the water path's variant (the water path's vertex shader, other paths of the same
// material): plain values, so that a material's Surface and Water compile everywhere.
float3 WaterSceneColor(float2 uv) { return float3(0.0, 0.0, 0.0); }
float WaterSceneDepth(float2 uv) { return 0.0; }
float2 WaterWaveSlope(float2 place, float footprint, out float hidden_variance) {
    hidden_variance = 0.0;
    return float2(0.0, 0.0);
}
MaterialSurface WaterSurface(SurfaceInput input) { return DefaultSurface(input); }
WaterInput MakeWaterInput(SurfaceInput input) {
    WaterInput water = (WaterInput)0;
    water.position = input.world_position;
    water.to_camera = input.to_camera;
    return water;
}
float3 WaterLightInWater(WaterInput water) { return float3(0.0, 0.0, 0.0); }
float3 WaterRefraction(MaterialSurface surface, WaterInput water) { return float3(0.0, 0.0, 0.0); }
float3 WaterReflection(MaterialSurface surface, WaterInput water) { return float3(0.0, 0.0, 0.0); }
float WaterFresnel(MaterialSurface surface, WaterInput water) { return 0.0; }
float3 WaterSunHighlight(MaterialSurface surface, WaterInput water, float fresnel, float strength) { return float3(0.0, 0.0, 0.0); }
float3 DefaultWater(MaterialSurface surface, WaterInput water) { return surface.emission; }
#endif

#endif  // POLIGON_WATER_HLSLI
