// The shader contract of a material (docs/en/shaders.md, Level 1). A material shader defines
// its switches and structs, includes this file, declares its textures and writes the
// functions it needs:
//
//     #define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED)
//     #define MATERIAL_HAS_PARAMETERS
//     struct MaterialParameters { float3 tint; };
//     static const MaterialParameters kMaterialDefaults = {float3(1.0, 1.0, 1.0)};
//     #include "poligon/material.hlsli"
//     POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)
//     MaterialSurface Surface(SurfaceInput input) { ... }
//
// Switches: MATERIAL_PATHS (draw paths to compile for; MATERIAL_PATH_MESH by default),
// MATERIAL_HAS_VERTEX, MATERIAL_HAS_SURFACE, MATERIAL_HAS_LIGHT, MATERIAL_HAS_AMBIENT (the
// functions it defines), MATERIAL_HAS_PARAMETERS, MATERIAL_HAS_DRAW_DATA, MATERIAL_HAS_VARYINGS,
// MATERIAL_HAS_CUSTOM (the structs it defines, before this file), MATERIAL_BLEND (always
// blended), MATERIAL_BLEND_OPTIONAL (solid, cut out or blended, as the Material says when drawn),
// MATERIAL_READS_SCENE, MATERIAL_VERTEX_EXTRA, MATERIAL_OWN_FOG, MATERIAL_HAS_WATER (defines Water, for
// the water path: poligon/water.hlsli). The terrain path's ground is in poligon/terrain.hlsli.
// Part of the engine's public HLSL library.
#ifndef POLIGON_MATERIAL_HLSLI
#define POLIGON_MATERIAL_HLSLI

#define POLIGON_SHADER_CONTRACT_VERSION_MAJOR 1
#define POLIGON_SHADER_CONTRACT_VERSION_MINOR 3

#define MATERIAL_PATH_MESH 1
#define MATERIAL_PATH_SKINNED 2
#define MATERIAL_PATH_INSTANCED 4
#define MATERIAL_PATH_IMPOSTOR 8
#define MATERIAL_PATH_TERRAIN 16
#define MATERIAL_PATH_WATER 32
#ifndef MATERIAL_PATHS
#define MATERIAL_PATHS MATERIAL_PATH_MESH
#endif

// The structs a material leaves out are empty.
#ifndef MATERIAL_HAS_PARAMETERS
struct MaterialParameters {
};
static const MaterialParameters kMaterialDefaults = (MaterialParameters)0;
#endif
#ifndef MATERIAL_HAS_DRAW_DATA
struct MaterialDrawData {
};
static const MaterialDrawData kDrawDataDefaults = (MaterialDrawData)0;
#endif
#ifndef MATERIAL_HAS_VARYINGS
struct MaterialVaryings {
};
#endif

#include "poligon/frame.hlsli"
#include "poligon_internal/material_bindings.hlsli"
#include "poligon/color.hlsli"
#include "poligon/depth.hlsli"
#include "poligon/fog.hlsli"
#include "poligon/geometry.hlsli"
#include "poligon/noise.hlsli"
#include "poligon/normals.hlsli"
#include "poligon/surface.hlsli"
#include "poligon/wind.hlsli"

// The instance a vertex or pixel belongs to. Draws of single meshes have one, at their origin.
struct InstanceData {
    float3 foot;        // the instance's origin, relative to the camera
    float brightness;   // SetInstanceBrightness (1 = unchanged)
    float fade;         // the dithered fade between levels of detail (see KeptByFade)
    float random;       // 0 to 1, fixed for the instance (from its foot's position in the world)
};

// A vertex before the engine places it in the world. Vertex changes it.
struct VertexState {
    float3 object_position;  // the mesh's own coordinates (after skinning, for skinned meshes)
    float3 object_normal;
    float4 object_tangent;   // w: the bitangent's sign; zero without the extra vertex stream
    float2 uv0;              // the mesh's texture coordinates (not yet scaled by Material::uv_scale)
    float2 uv1;
    float4 color;            // the extra stream's color, or 1
    float4 extra0;           // the extra stream's free data, or 0
    float4 extra1;
    float3 world_offset;     // meters, added after the transform, the wind and trampling
    MaterialVaryings varyings;
};

// What a vertex shader knows besides the vertex.
struct VertexContext {
    float time;              // Environment::wind_time (the game's own time, seconds)
    float4 wind;             // xy: direction (world x, z), z: strength, w: time; as ApplyWind takes it
    float2 wind_response;    // Material::wind_bend, wind_flutter
    float3 noise_shift;      // added to camera-relative positions gives world-fixed ones (ApplyWind)
    InstanceData instance;
    float3 axis_x;           // the instance's (or object's) transform: its columns, camera-relative origin
    float3 axis_y;
    float3 axis_z;
    float3 origin;
    MaterialDrawData draw;   // the draw's own data (the previous frame's while `previous`)
    bool previous;           // true while the engine works out where the vertex was a frame ago
};

// A pixel of a surface as Surface gets it.
struct SurfaceInput {
    float2 uv0;              // times Material::uv_scale
    float2 uv1;              // as it is
    float4 color;            // the material's color times the instance's brightness (times the extra stream's color)
    float3 world_normal;     // interpolated, not normalized
    float4 world_tangent;    // from the extra stream (w: sign), or zero
    float3 world_position;   // relative to the camera
    float3 absolute_position; // in the world, in floats (about 1 mm at 16 km)
    float3 to_camera;        // unit vector towards the camera
    float2 pixel;            // SV_Position.xy
    bool is_front_face;
    float time;              // Environment::wind_time
    InstanceData instance;
    MaterialDrawData draw;
    MaterialVaryings varyings;
};

// A surface of the vertex alone: its color, alpha, normal (turned for the back of a triangle),
// matte, not metallic.
MaterialSurface DefaultSurface(SurfaceInput input) {
    MaterialSurface surface;
    surface.base_color = input.color.rgb;
    surface.alpha = input.color.a;
    surface.geometric_normal = normalize(input.world_normal) * (input.is_front_face ? 1.0 : -1.0);
    surface.normal = surface.geometric_normal;
    surface.metallic = 0.0;
    surface.roughness = 0.8;
    surface.occlusion = 1.0;
    surface.direct_occlusion = 1.0;
    surface.emission = float3(0.0, 0.0, 0.0);
    surface.translucent = false;
    surface.normal_variance = 0.0;
    surface.custom = (MaterialCustom)0;
    return surface;
}

// A normal map sample applied to `normal`: `encoded` is the map's red and green as sampled
// (0..1); blue is rebuilt (two-channel compressed maps hold none). The map's frame comes from
// the extra stream's tangent when the mesh has one, otherwise from how position and `uv`
// change across the pixel. Normal maps follow the OpenGL convention.
float3 ApplyNormalMap(SurfaceInput input, float3 normal, float2 encoded, float2 uv) {
    float2 map_xy = encoded * 2.0 - 1.0;
    float3 map = float3(map_xy, sqrt(saturate(1.0 - dot(map_xy, map_xy))));
    // Worked out whether used or not: derivatives must not sit in a branch that varies by pixel.
    float3 derived = ApplyNormalMapSample(map, normal, input.world_position, uv);
    if (input.world_tangent.w != 0.0) {
        float3 tangent = normalize(input.world_tangent.xyz - normal * dot(normal, input.world_tangent.xyz));
        float3 bitangent = cross(normal, tangent) * input.world_tangent.w;
        return normalize(tangent * map.x + bitangent * map.y + normal * map.z);
    }
    return derived;
}

#include "poligon/terrain.hlsli"
#include "poligon/water.hlsli"

#endif  // POLIGON_MATERIAL_HLSLI
