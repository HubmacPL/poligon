// What every fragment entry of a material shares: the SurfaceInput of a pixel, the call of the
// material's Surface (or DefaultSurface), and lighting a surface with the material's Light and
// Ambient (or the engine's). Private to the engine.
#ifndef POLIGON_INTERNAL_FRAGMENT_COMMON_HLSLI
#define POLIGON_INTERNAL_FRAGMENT_COMMON_HLSLI

#include "poligon_internal/interpolants.hlsli"

SurfaceInput MakeSurfaceInput(MaterialInterpolants input, bool is_front_face) {
    SurfaceInput surface_input;
    surface_input.uv0 = input.uv;
    surface_input.uv1 = input.uv1;
    surface_input.color = input.color;
    surface_input.world_normal = input.world_normal;
    surface_input.world_tangent = input.world_tangent;
    surface_input.world_position = input.world_position;
    surface_input.absolute_position = input.world_position + camera_absolute.xyz;
    surface_input.to_camera = normalize(camera_position.xyz - input.world_position);
    surface_input.pixel = input.clip_position.xy;
    surface_input.is_front_face = is_front_face;
    surface_input.time = frame_time.x;
    surface_input.instance.foot = input.foot;
    surface_input.instance.brightness = input.instance.x;
    surface_input.instance.fade = input.fade;
    surface_input.instance.random = input.instance.y;
    surface_input.draw = poligon_draw;
    surface_input.varyings = input.varyings;
#ifdef POLIGON_PATH_TERRAIN
    poligon_terrain_page = input.terrain_page;
#endif
    return surface_input;
}

// The material's Surface, or the path's own surface without it (the terrain's ground on the
// terrain path, the water's waves on the water path, the vertex's color elsewhere).
MaterialSurface CallSurface(SurfaceInput surface_input) {
#if defined(MATERIAL_HAS_SURFACE)
    return Surface(surface_input);
#elif defined(POLIGON_PATH_TERRAIN)
    return TerrainSurface(surface_input);
#elif defined(POLIGON_PATH_WATER)
    return WaterSurface(surface_input);
#else
    return DefaultSurface(surface_input);
#endif
}

// The debug views of what a material's Light gets (DebugView::LightNormal and on; `view` is
// frame uniform screen.z, 1 to 4), as a color. `own_share` is the share of the pixel the
// material's own parts made (on a mesh: 1 for a material shader with MaterialCustom, else 0).
float3 LightInputsView(MaterialSurface surface, float3 world_position, float own_share, int view) {
    if (view == 1) {
        return surface.normal * 0.5 + 0.5;
    }
    if (view == 2) {
        return ImpostorNormalLength(surface).xxx;
    }
    if (view == 3) {
        return float3(saturate(PoligonPackCustom(surface.custom).xy), own_share);
    }
    LightInput sun = SunLight(surface, world_position);
    return float3(sun.shadow, surface.direct_occlusion, surface.translucent ? 1.0 : 0.0);
}

#ifdef POLIGON_IMPOSTOR_SHARE
// On a material's impostors: the share of the pixel that parts drawn by a material shader with
// MaterialCustom made when it was baked, from the third picture (the rest came from other
// materials' parts, which the engine's own light lights); 1 without a third picture. Set by the
// impostor's entry.
static float poligon_own_share = 1.0;
#endif

// The light of a surface point under the frame: the sun, the point and spot lights its screen
// tile lists, ambient light, emission, then fog and the haze of distance (unless the material
// does its own: MATERIAL_OWN_FOG). Without the material's Light and Ambient this is, operation
// for operation, the engine's lighting of every lit surface.
float3 ShadeMaterialSurface(MaterialSurface surface, float3 world_position, float2 pixel) {
    ShadingContext context = MakeShadingContext(surface, world_position, pixel);
    float3 color = float3(0.0, 0.0, 0.0);

    // --- Sun ---
    if (dot(light_color.rgb, light_color.rgb) + dot(light_specular.rgb, light_specular.rgb) > 0.0) {
        LightInput sun = SunLight(surface, world_position);
#if defined(MATERIAL_HAS_LIGHT) && defined(POLIGON_IMPOSTOR_SHARE)
        float3 own = Light(surface, sun, context);
        color += poligon_own_share < 1.0 ? lerp(DefaultLight(surface, sun, context), own, poligon_own_share) : own;
#elif defined(MATERIAL_HAS_LIGHT)
        color += Light(surface, sun, context);
#else
        color += DefaultLight(surface, sun, context);
#endif
    }

    // --- Point and spot lights listed for this pixel's tile ---
    float3 local_total = float3(0.0, 0.0, 0.0);
    uint2 mask = LightMask(pixel);
    [loop] for (int part = 0; part < 2; ++part) {
        uint bits = part == 0 ? mask.x : mask.y;
        [loop] while (bits != 0u) {
            uint bit = firstbitlow(bits);
            bits &= bits - 1u;
            // A tile lists every light whose reach may touch it; many of its pixels still lie
            // beyond the reach or (for the engine's light) behind the surface: those read
            // only the light's position.
            int index = part * 32 + (int)bit;
            float4 position_range = LoadLightPosition(index);
            float3 offset = position_range.xyz - world_position;
            if (dot(offset, offset) >= position_range.w * position_range.w) {
                continue;
            }
#ifndef MATERIAL_HAS_LIGHT
            if (dot(offset, surface.normal) <= 0.0) {
                continue;
            }
#endif
            LightInput light = LocalLightInput(LoadLocalLight(index), world_position, surface.geometric_normal);
            if (all(light.color * light.shadow <= 0.0)) {
                continue;
            }
#if defined(MATERIAL_HAS_LIGHT) && defined(POLIGON_IMPOSTOR_SHARE)
            float3 own_local = Light(surface, light, context);
            local_total += poligon_own_share < 1.0
                               ? lerp(DefaultLightReflection(surface, light, context) * surface.direct_occlusion, own_local,
                                      poligon_own_share)
                               : own_local;
#elif defined(MATERIAL_HAS_LIGHT)
            local_total += Light(surface, light, context);
#else
            local_total += DefaultLightReflection(surface, light, context);
#endif
        }
    }
#ifdef MATERIAL_HAS_LIGHT
    color += local_total;
#else
    color += local_total * surface.direct_occlusion;
#endif

    // --- Ambient light: from the sky above and the ground below ---
#ifdef MATERIAL_HAS_AMBIENT
    float3 own_ambient = Ambient(surface, context);
#ifdef POLIGON_IMPOSTOR_SHARE
    if (poligon_own_share < 1.0) {
        float3 default_diffuse;
        float3 default_specular;
        DefaultAmbientParts(surface, context, default_diffuse, default_specular);
        own_ambient = lerp(default_diffuse + default_specular, own_ambient, poligon_own_share);
    }
#endif
    color += own_ambient;
#else
    float3 ambient_diffuse;
    float3 ambient_specular;
    DefaultAmbientParts(surface, context, ambient_diffuse, ambient_specular);
    color += ambient_diffuse;
    color += ambient_specular;
#endif

    color += surface.emission;

    // Debug aid: show which shadow cascade shades each pixel.
    if (screen.y > 0.5) {
        static const float3 kCascadeTints[5] = {float3(1.0, 0.35, 0.35), float3(0.35, 1.0, 0.35), float3(0.4, 0.4, 1.0),
                                                float3(1.0, 1.0, 0.35), float3(1.0, 1.0, 1.0)};
        float view_depth;
        color *= kCascadeTints[CascadeAt(world_position, view_depth)];
    }

#ifdef MATERIAL_OWN_FOG
    return color;
#else
    return ApplyDistanceFog(color, world_position);
#endif
}

#endif  // POLIGON_INTERNAL_FRAGMENT_COMMON_HLSLI
