// What the vertex shaders of materials read besides the material: the frame's camera and wind
// (uniform buffer 0), the object (uniform buffer 1), the trample map (texture 4) and the
// instance or joint matrices (storage buffer 0, after the five texture slots). Must match
// VertexFrameUniforms and ObjectUniforms in renderer_internal.h. Private to the engine.
#ifndef POLIGON_INTERNAL_VERTEX_RESOURCES_HLSLI
#define POLIGON_INTERNAL_VERTEX_RESOURCES_HLSLI

cbuffer VertexFrameUniforms : register(b0, space1) {
    float4x4 view_projection;
    float4 wind;     // see ApplyWind in poligon/wind.hlsli
    float4 trample;  // xy: world x and z of the trample map's corner, z: 1 / its size in meters, w: 1 = on
    // Motion vectors (depth pass only, motion.x = 1): where each vertex is without the
    // camera's sub-pixel shift, and where it was in the previous frame.
    float4x4 motion_view_projection;    // this frame's camera without its shift
    float4x4 previous_view_projection;  // the previous frame's, without its shift
    float4 previous_wind;               // the previous frame's wind
    float4 motion;                      // x: 1 = work out the motion
    // The shadow pass: a cascade's focus plane (Environment::shadow_focus_ahead), (normal, distance)
    // relative to the camera; what lies behind it is cut off. Zero elsewhere: nothing is cut.
    float4 shadow_clip_plane;
};

cbuffer ObjectUniforms : register(b1, space1) {
#ifdef POLIGON_PATH_TERRAIN
    // The terrain's values in the place of the model's transform, which the terrain has none of.
    float4 terrain_map;          // z: meters between points, w: 1 = skirts hang down, 0 = they stay on the surface (shadow pass)
    float4 terrain_map_heights;  // zw: index of the last point along x and z (of every page)
    float4 object_unused[2];
#else
    float4x4 model;           // unused for instances: every instance has its own
#endif
    float4 object_color;
    // xy: multiplier for texture coordinates; z: where this draw's instance matrices (instanced)
    // or joint matrices (skinned) start; w: where the previous frame's joints start (skinned).
    float4 uv_scale;
    float4 wind_response;     // x: bend, y: flutter (see ApplyWind), z: fade between levels of detail (KeptByFade)
    float4x4 previous_model;  // the transform in the previous frame (motion vectors)
    float4x4 normal_matrix;   // inverse transpose of the model's 3 x 3 part: normals under any scale
    float4 noise_shift;       // xyz: added to camera-relative positions for world-fixed wind gusts
};

// Where plants have been walked over (Renderer::SetTrampleMap): 0 untouched, 1 flat. Slot 4,
// after the material's four vertex textures.
[[vk::combinedImageSampler]][[vk::binding(4, 0)]]
Texture2D<float> trample_texture : register(t4, space0);
[[vk::combinedImageSampler]][[vk::binding(4, 0)]]
SamplerState trample_sampler : register(s4, space0);

// Read as plain bytes: SDL GPU gives Direct3D 12 a view of the buffer without a structure,
// which a StructuredBuffer cannot read (it silently returns zeros). Each matrix is 64 bytes:
// its four columns, four floats each. Instances: the last float of each matrix, 1 in an
// ordinary transform, carries the instance's fade between levels of detail, and the first
// column's last its brightness minus 1 (SetInstanceBrightness).
#ifdef POLIGON_PATH_TERRAIN
// The terrain's heights (Renderer::CreateTerrain, CreateTerrainPages): one page per patch of
// the world, read point by point. Slot 5, after the trample map; the patches come after it.
[[vk::combinedImageSampler]][[vk::binding(5, 0)]]
Texture2DArray<float> terrain_height_texture : register(t5, space0);
[[vk::combinedImageSampler]][[vk::binding(5, 0)]]
SamplerState terrain_height_sampler : register(s5, space0);

// One matrix per patch, as entry_vertex_terrain.hlsli reads it.
[[vk::binding(6, 0)]]
ByteAddressBuffer instance_matrices : register(t6, space0);
#else
[[vk::binding(5, 0)]]
ByteAddressBuffer instance_matrices : register(t5, space0);
#endif

#endif  // POLIGON_INTERNAL_VERTEX_RESOURCES_HLSLI
