// What a lit surface is and how light reaches it: the structs of the shader contract that
// describe a surface point and one light, and the engine's own way of lighting them
// (DefaultLight, DefaultAmbient, HemisphereAmbient), written so that a material can call them whole or in parts.
// docs/en/shaders.md, Level 1. Part of the engine's public HLSL library.
#ifndef POLIGON_SURFACE_HLSLI
#define POLIGON_SURFACE_HLSLI

#include "poligon/brdf.hlsli"
#include "poligon/frame.hlsli"
#include "poligon/lights.hlsli"
#include "poligon/shadows.hlsli"
#include "poligon/sky_light.hlsli"

// The material's own fields that Surface hands to Light (MATERIAL_HAS_CUSTOM); none otherwise.
#ifndef MATERIAL_HAS_CUSTOM
struct MaterialCustom {
};
#endif

// A surface point as Surface describes it and Light and Ambient light it.
struct MaterialSurface {
    float3 base_color;       // linear
    float alpha;             // coverage: compared with the material's cutoff, or mixed in by a blended material
    float3 normal;           // where the surface faces for lighting, normal map applied, world space
    float3 geometric_normal; // without the normal map: shadow lookups are moved off the surface along it
    float metallic;          // 0 = non-metal, 1 = bare metal
    float roughness;         // 0 = mirror-smooth, 1 = matte
    float occlusion;         // shielding from ambient light: 1 = open
    float direct_occlusion;  // what multiplies direct light (sun, point and spot lights): 1 = nothing
    float3 emission;         // light the surface gives off itself, added after lighting
    bool translucent;        // thin leaves: sunlight shines through to the far side
    // The variance per axis of the slopes of relief too fine for a pixel to show (waves
    // smaller than a pixel): it blurs reflections like roughness. 0 for most surfaces; the
    // water path reads it (WaterSurface, contract 1.1).
    float normal_variance;
    MaterialCustom custom;
};

// The length the mean of the normals under a pixel would have (1: they all agree), from
// normal_variance as Toksvig relates them (variance = (1 - length) / length). On impostors,
// where the baked normals of many leaves are averaged before Light runs, `normal * length` is
// that mean: a Light that is not linear in the normal can use it to stay closer to the mesh.
float ImpostorNormalLength(MaterialSurface surface) {
    return 1.0 / (1.0 + max(surface.normal_variance, 0.0));
}

static const uint LIGHT_KIND_SUN = 0;
static const uint LIGHT_KIND_POINT = 1;
static const uint LIGHT_KIND_SPOT = 2;

// One light as it reaches a point.
struct LightInput {
    uint kind;        // LIGHT_KIND_SUN, LIGHT_KIND_POINT or LIGHT_KIND_SPOT
    float3 to_light;  // unit vector from the point towards the light
    float3 color;     // arriving light: color times intensity, distance and cone applied, shadow not
    // The same light as its highlights get it: the sun's DirectionalLight::specular_color when
    // it has one (contract 1.2), otherwise equal to `color`.
    float3 specular_color;
    float shadow;     // 1 = lit; the sun: its cascades times the clouds' shadow; a spot light: its shadow
    float distance;   // meters to the light (the sun: very far)
};

// What every light of one point shares, worked out once per pixel.
struct ShadingContext {
    float3 world_position;  // relative to the camera
    float3 to_camera;       // unit vector from the point towards the camera
    float n_dot_v;          // the surface's normal against to_camera, at least 0.0001
    float3 diffuse_color;   // base color without its metallic part
    float3 specular_color;  // reflectance looking straight at the surface: 4% for non-metals, the base color for metals
    float roughness;        // clamped to 0.045 .. 1
    float occlusion;        // the material's occlusion times screen-space ambient occlusion
    float2 pixel;           // SV_Position.xy
};

// Screen-space ambient occlusion at a pixel (1 when it is off).
float ScreenAmbientOcclusion(float2 pixel) {
    return screen.x > 0.5 ? ao_texture.Load(int3(int2(pixel), 0)) : 1.0;
}

ShadingContext MakeShadingContext(MaterialSurface surface, float3 world_position, float2 pixel) {
    ShadingContext context;
    context.world_position = world_position;
    context.pixel = pixel;
    context.roughness = clamp(surface.roughness, 0.045, 1.0);
    context.occlusion = surface.occlusion;
    if (screen.x > 0.5) {
        context.occlusion *= ao_texture.Load(int3(int2(pixel), 0));
    }
    context.to_camera = normalize(camera_position.xyz - world_position);
    context.n_dot_v = max(dot(surface.normal, context.to_camera), 0.0001);
    context.diffuse_color = surface.base_color * (1.0 - surface.metallic);
    context.specular_color = lerp(float3(0.04, 0.04, 0.04), surface.base_color, surface.metallic);
    return context;
}

// The sun as a LightInput at a point (its color zero when there is no sun).
LightInput SunLight(MaterialSurface surface, float3 world_position) {
    LightInput light;
    light.kind = LIGHT_KIND_SUN;
    light.to_light = -light_direction.xyz;
    light.color = light_color.rgb;
    light.specular_color = light_specular.rgb;
    light.shadow = SunVisibility(world_position, surface.geometric_normal) * CloudShadow(world_position);
    light.distance = 1e9;
    return light;
}

// A point or spot light of the frame as a LightInput at a point.
LightInput LocalLightInput(LocalLight local, float3 world_position, float3 geometric_normal) {
    LightInput light;
    float distance;
    light.color = LocalLightArriving(local, world_position, light.to_light, distance);
    light.specular_color = light.color;
    light.kind = local.color_spot.w > 0.5 ? LIGHT_KIND_SPOT : LIGHT_KIND_POINT;
    light.shadow = local.inner_shadow.y >= 0.0 ? SpotShadow((int)local.inner_shadow.y, world_position, geometric_normal, distance) : 1.0;
    light.distance = distance;
    return light;
}

// Light that shines through thin leaves from the sun behind them: on the near side, in a
// warmer, more saturated green than the lit face (light passes the leaf's color twice), and
// most when the camera looks towards the sun through the leaf. `sun` is the sunlight that
// arrives (shadow and direct occlusion applied).
float3 ThinLeafLight(MaterialSurface surface, ShadingContext context, float3 to_light, float3 sun) {
    float back_light = saturate(dot(-surface.normal, to_light) * 0.6 + 0.4);
    float through = pow(saturate(dot(-context.to_camera, to_light)), 4.0);
    float3 transmitted_color = context.diffuse_color * (0.4 + 0.8 * context.diffuse_color);
    return transmitted_color * sun * foliage.x * (back_light * 0.6 + through * 1.4);
}

// The engine's light of one source without the surface's direct occlusion: GGX with the
// diffuse part, the highlight in the light's specular_color.
float3 DefaultLightReflection(MaterialSurface surface, LightInput light, ShadingContext context) {
    return SurfaceReflectionTwoColors(surface.normal, context.to_camera, light.to_light, context.diffuse_color, context.specular_color,
                                      context.roughness, context.n_dot_v, light.color * light.shadow, light.specular_color * light.shadow);
}

// The engine's light of one source, as a material's Light would return it.
float3 DefaultLight(MaterialSurface surface, LightInput light, ShadingContext context) {
    if (light.kind == LIGHT_KIND_SUN) {
        float3 sun = light.color * light.shadow * surface.direct_occlusion;
        float3 color = SurfaceReflectionTwoColors(surface.normal, context.to_camera, light.to_light, context.diffuse_color,
                                                  context.specular_color, context.roughness, context.n_dot_v, sun,
                                                  light.specular_color * light.shadow * surface.direct_occlusion);
        if (surface.translucent) {
            color += ThinLeafLight(surface, context, light.to_light, sun);
        }
        return color;
    }
    return DefaultLightReflection(surface, light, context) * surface.direct_occlusion;
}

// Ambient light from two given colors, the sky's from above and the ground's from below, as
// the engine's ambient light without the sky light map: a surface facing up gets `sky_color`,
// one facing down `ground_color`, in between a mix; the share of the sky the place sees (the
// sky occlusion map) cuts the sky's color, and the ground's less. Times the surface's diffuse
// color and occlusion. A material's Ambient can call it with colors of its own (shader
// parameters a game changes every frame), whatever the sky model and the sky light map.
float3 HemisphereAmbient(MaterialSurface surface, ShadingContext context, float3 sky_color, float3 ground_color) {
    float sky_amount = surface.normal.y * 0.5 + 0.5;
    float sky_visible = SkyVisibility(context.world_position, surface.normal);
    float3 ambient = lerp(ground_color * lerp(0.6, 1.0, sky_visible), sky_color * sky_visible, sky_amount);
    return context.diffuse_color * ambient * context.occlusion;
}

// The engine's ambient light in its two parts: from the sky and the ground before the surface,
// and the sky's reflection. Hills and tree crowns around a place hide part of the sky
// (large-scale occlusion): the sky's share of the light is cut by what the place sees of it,
// the ground's less.
void DefaultAmbientParts(MaterialSurface surface, ShadingContext context, out float3 diffuse, out float3 specular) {
    float3 normal = surface.normal;
    float sky_amount = normal.y * 0.5 + 0.5;
    float sky_visible = SkyVisibility(context.world_position, normal);
    specular = float3(0.0, 0.0, 0.0);
    if (sky_radiance.y > 0.5) {
        // From the sky light map: the real sky before the surface, with its clouds.
        float visible = lerp(lerp(0.6, 1.0, sky_visible), sky_visible, sky_amount);
        diffuse = context.diffuse_color * SkyIrradiance(normal) * visible * context.occlusion;

        // Reflections of the sky: the direction bent towards the normal as roughness grows,
        // the level of the map for the roughness, nothing from below the surface's horizon,
        // and the split-sum BRDF with the energy rough surfaces would otherwise lose.
        float roughness = context.roughness;
        float3 reflected = reflect(-context.to_camera, normal);
        reflected = normalize(lerp(reflected, normal, roughness * roughness));
        float horizon = saturate(1.0 + dot(reflected, surface.geometric_normal));
        float2 brdf = EnvironmentBrdf(roughness, context.n_dot_v);
        float3 energy = 1.0 + context.specular_color * (1.0 / max(brdf.x + brdf.y, 0.001) - 1.0);
        // Less reflection where the surroundings hide the sky: from ambient occlusion
        // (Lagarde and de Rousiers, "Moving Frostbite to PBR", 2014) and the sky occlusion map.
        float occlusion = context.occlusion;
        float specular_occlusion = saturate(pow(context.n_dot_v + occlusion, exp2(-16.0 * roughness - 1.0)) - 1.0 + occlusion) * sky_visible;
        specular = SkyRadiance(reflected, roughness) * (context.specular_color * brdf.x + brdf.y) * energy * horizon * horizon *
                   specular_occlusion;
    } else {
        // Without the map: two colors, the sky's from above and the ground's from below.
        diffuse = HemisphereAmbient(surface, context, ambient_sky.rgb, ambient_ground.rgb);
    }
}

float3 DefaultAmbient(MaterialSurface surface, ShadingContext context) {
    float3 diffuse;
    float3 specular;
    DefaultAmbientParts(surface, context, diffuse, specular);
    return diffuse + specular;
}

#endif  // POLIGON_SURFACE_HLSLI
