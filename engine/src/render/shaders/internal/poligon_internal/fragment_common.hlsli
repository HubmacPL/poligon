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

// The light of a surface point under the frame: the sun, the point and spot lights its screen
// tile lists, ambient light, emission, then fog and the haze of distance (unless the material
// does its own: MATERIAL_OWN_FOG). Without the material's Light and Ambient this is, operation
// for operation, the engine's lighting of every lit surface.
float3 ShadeMaterialSurface(MaterialSurface surface, float3 world_position, float2 pixel) {
    ShadingContext context = MakeShadingContext(surface, world_position, pixel);
    float3 color = float3(0.0, 0.0, 0.0);

    // --- Sun ---
    if (dot(light_color.rgb, light_color.rgb) > 0.0) {
        LightInput sun = SunLight(surface, world_position);
#ifdef MATERIAL_HAS_LIGHT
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
#ifdef MATERIAL_HAS_LIGHT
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
    color += Ambient(surface, context);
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
