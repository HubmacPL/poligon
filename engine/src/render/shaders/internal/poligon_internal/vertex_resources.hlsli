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
};

cbuffer ObjectUniforms : register(b1, space1) {
    float4x4 model;           // unused for instances: every instance has its own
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
[[vk::binding(5, 0)]]
ByteAddressBuffer instance_matrices : register(t5, space0);

#endif  // POLIGON_INTERNAL_VERTEX_RESOURCES_HLSLI
