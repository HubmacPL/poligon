// Lighting shared by the engine's fragment shaders that draw a lit surface outside the material
// shaders (decals, ground strips, particles, the fog and the sky passes): the frame's uniforms, the sun with
// its shadows and the shadows of clouds, ambient light from the sky (darkened where hills
// and tree crowns hide it) and the ground, light shining through thin leaves, a faint
// reflection of the sky, fog and the haze of distance (aerial perspective).
//
// A shader that includes this file first says which texture slots the shadow image, the
// ambient occlusion image, the cloud shadow image and the sky occlusion map use, because its
// own textures come before them:
//     #define LIGHTING_SHADOW_BINDING 3   // and LIGHTING_SHADOW_T t3, LIGHTING_SHADOW_S s3
//     #define LIGHTING_AO_BINDING 4       // and LIGHTING_AO_T t4, LIGHTING_AO_S s4
//     #define LIGHTING_CLOUD_BINDING 5    // and LIGHTING_CLOUD_T t5, LIGHTING_CLOUD_S s5
//     #define LIGHTING_SKY_BINDING 6      // and LIGHTING_SKY_T t6, LIGHTING_SKY_S s6
//     #define LIGHTING_RADIANCE_BINDING 7 // and LIGHTING_RADIANCE_T t7, LIGHTING_RADIANCE_S s7
//     #define LIGHTING_SPOT_SHADOW_BINDING 8 // and LIGHTING_SPOT_SHADOW_T t8, LIGHTING_SPOT_SHADOW_S s8
//     #define LIGHTING_LIGHT_DATA_BINDING 10 // and LIGHTING_LIGHT_DATA_T t10: the lights' storage buffer, after all textures
// The frame's uniforms are always uniform buffer 0 of the fragment shader, the point and
// spot lights (lights.hlsli) uniform buffer 3.
#include "common.hlsli"
#include "poligon/brdf.hlsli"
#include "poligon/fog.hlsli"
#include "poligon/frame.hlsli"
#include "poligon/lights.hlsli"
#include "poligon/shadows.hlsli"
#include "poligon/sky_light.hlsli"

// A surface point as the lighting needs it.
struct Surface {
    float3 base_color;
    float metallic;
    float roughness;
    // Ambient occlusion from the material: 1 = open, 0 = fully shielded from ambient light.
    float occlusion;
    // What multiplies direct light (sun, point and spot lights): 1, or part of the material's
    // occlusion (Material::occlusion_direct).
    float direct_occlusion;
    // Direction the surface faces for lighting (with the normal map applied) ...
    float3 normal;
    // ... and without it, for placing shadow lookups.
    float3 surface_normal;
    float3 world_position;
    // SV_Position.xy of the pixel.
    float2 pixel;
    // Thin foliage lets some sunlight through to the far side.
    bool thin_foliage;
    // Light the surface gives off itself; added before fog and haze.
    float3 emission;
};

// The point and spot lights listed for a pixel's tile, reflected by a surface.
float3 LocalLightsOnSurface(float2 pixel, float3 position, float3 surface_normal, float3 normal, float3 to_camera,
                            float3 diffuse_color, float3 specular_color, float roughness, float n_dot_v) {
    float3 total = float3(0.0, 0.0, 0.0);
    uint2 mask = LightMask(pixel);
    [loop] for (int part = 0; part < 2; ++part) {
        uint bits = part == 0 ? mask.x : mask.y;
        [loop] while (bits != 0u) {
            uint bit = firstbitlow(bits);
            bits &= bits - 1u;
            // A tile lists every light whose reach may touch it; many of its pixels still lie
            // beyond the reach or behind the surface: those read only the light's position.
            int index = part * 32 + (int)bit;
            float4 position_range = LoadLightPosition(index);
            float3 offset = position_range.xyz - position;
            if (dot(offset, offset) >= position_range.w * position_range.w || dot(offset, normal) <= 0.0) {
                continue;
            }
            LocalLight light = LoadLocalLight(index);
            float3 to_local;
            float3 arriving = LocalLightWithShadow(light, position, surface_normal, to_local);
            if (all(arriving <= 0.0)) {
                continue;
            }
            total += SurfaceReflection(normal, to_camera, to_local, diffuse_color, specular_color, roughness, n_dot_v) * arriving;
        }
    }
    return total;
}

// The color of a surface point under the frame's light, in linear wide-range values.
float3 ShadeSurface(Surface surface) {
    float3 base_color = surface.base_color;
    float metallic = surface.metallic;
    float roughness = clamp(surface.roughness, 0.045, 1.0);
    float occlusion = surface.occlusion;
    if (screen.x > 0.5) {
        occlusion *= ao_texture.Load(int3(int2(surface.pixel), 0));
    }
    float3 normal = surface.normal;

    float3 to_camera = normalize(camera_position.xyz - surface.world_position);
    float3 to_light = -light_direction.xyz;
    float n_dot_l = saturate(dot(normal, to_light));
    float n_dot_v = max(dot(normal, to_camera), 0.0001);

    float3 diffuse_color = base_color * (1.0 - metallic);
    // Reflectance when looking straight at the surface: 4% for non-metals, the base color for metals.
    float3 specular_color = lerp(float3(0.04, 0.04, 0.04), base_color, metallic);

    float3 color = float3(0.0, 0.0, 0.0);

    // --- Sun ---
    if (dot(light_color.rgb, light_color.rgb) + dot(light_specular.rgb, light_specular.rgb) > 0.0) {
        float visibility = SunVisibility(surface.world_position, surface.surface_normal) * CloudShadow(surface.world_position);
        float3 sun = light_color.rgb * visibility * surface.direct_occlusion;

        color += SurfaceReflectionTwoColors(normal, to_camera, to_light, diffuse_color, specular_color, roughness, n_dot_v, sun,
                                            light_specular.rgb * visibility * surface.direct_occlusion);

        // Thin foliage lets light through: a leaf lit from behind glows on the near side, in
        // a warmer, more saturated green than its lit face (light passes the leaf's color
        // twice), and most when the camera looks towards the sun through it.
        if (surface.thin_foliage) {
            float back_light = saturate(dot(-normal, to_light) * 0.6 + 0.4);
            float through = pow(saturate(dot(-to_camera, to_light)), 4.0);
            float3 transmitted_color = diffuse_color * (0.4 + 0.8 * diffuse_color);
            color += transmitted_color * sun * foliage.x * (back_light * 0.6 + through * 1.4);
        }
    }

    // --- Point and spot lights listed for this pixel's tile ---
    color += LocalLightsOnSurface(surface.pixel, surface.world_position, surface.surface_normal, normal, to_camera, diffuse_color,
                                  specular_color, roughness, n_dot_v) *
             surface.direct_occlusion;

    // --- Ambient light: from the sky above and the ground below ---
    // Hills and tree crowns around a place hide part of the sky (large-scale occlusion): the
    // sky's share of the light is cut by what the place sees of it, the ground's less.
    float sky_amount = normal.y * 0.5 + 0.5;
    float sky_visible = SkyVisibility(surface.world_position, normal);
    if (sky_radiance.y > 0.5) {
        // From the sky light map: the real sky before the surface, with its clouds.
        float visible = lerp(lerp(0.6, 1.0, sky_visible), sky_visible, sky_amount);
        color += diffuse_color * SkyIrradiance(normal) * visible * occlusion;

        // Reflections of the sky: the direction bent towards the normal as roughness grows,
        // the level of the map for the roughness, nothing from below the surface's horizon,
        // and the split-sum BRDF with the energy rough surfaces would otherwise lose.
        float3 reflected = reflect(-to_camera, normal);
        reflected = normalize(lerp(reflected, normal, roughness * roughness));
        float horizon = saturate(1.0 + dot(reflected, surface.surface_normal));
        float2 brdf = EnvironmentBrdf(roughness, n_dot_v);
        float3 energy = 1.0 + specular_color * (1.0 / max(brdf.x + brdf.y, 0.001) - 1.0);
        // Less reflection where the surroundings hide the sky: from ambient occlusion
        // (Lagarde and de Rousiers, "Moving Frostbite to PBR", 2014) and the sky occlusion map.
        float specular_occlusion = saturate(pow(n_dot_v + occlusion, exp2(-16.0 * roughness - 1.0)) - 1.0 + occlusion) * sky_visible;
        color += SkyRadiance(reflected, roughness) * (specular_color * brdf.x + brdf.y) * energy * horizon * horizon * specular_occlusion;
    } else {
        // Without the map: two colors, the sky's from above and the ground's from below.
        float3 ambient = lerp(ambient_ground.rgb * lerp(0.6, 1.0, sky_visible), ambient_sky.rgb * sky_visible, sky_amount);
        color += diffuse_color * ambient * occlusion;
    }

    color += surface.emission;

    // Debug aid: show which shadow cascade shades each pixel.
    if (screen.y > 0.5) {
        static const float3 kCascadeTints[5] = {float3(1.0, 0.35, 0.35), float3(0.35, 1.0, 0.35), float3(0.4, 0.4, 1.0),
                                                float3(1.0, 1.0, 0.35), float3(1.0, 1.0, 1.0)};
        float view_depth;
        color *= kCascadeTints[CascadeAt(surface.world_position, view_depth)];
    }

    return ApplyDistanceFog(color, surface.world_position);
}
