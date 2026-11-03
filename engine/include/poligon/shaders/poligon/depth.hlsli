// Depth images: distances and positions from the camera's reversed depth.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_DEPTH_HLSLI
#define POLIGON_DEPTH_HLSLI

// Distance in front of the camera (meters) for a value from the depth image. The camera's
// depth runs from 1 at the near plane to 0 far away (reversed depth); the formula holds for
// either direction, since it only uses the projection matrix.
// projection_info: x = projection[2][2], y = projection[3][2], z = 1 / projection[0][0],
// w = 1 / projection[1][1] of the camera's projection matrix.
float ViewDistance(float depth, float4 projection_info) {
    return projection_info.y / (depth + projection_info.x);
}

// Position relative to the camera (x right, y up, -z forward) of the point seen at `uv`
// ((0, 0) top-left) with the given depth image value.
float3 ViewPosition(float2 uv, float depth, float4 projection_info) {
    float distance = ViewDistance(depth, projection_info);
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    return float3(ndc * projection_info.zw * distance, -distance);
}

// World position of the point seen at `uv` ((0, 0) top-left) with the given depth image value,
// from the inverse of the camera's view-projection matrix (water, decals, particles).
float3 WorldPositionFromDepth(float2 uv, float depth, float4x4 inverse_view_projection) {
    float4 world = mul(inverse_view_projection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return world.xyz / world.w;
}

// How much of a translucent surface shows where the opaque scene lies `behind` meters
// behind it: 0 where they meet, rising to 1 over `distance` meters (the water's shore,
// particles' soft edges).
float SoftFade(float behind, float distance) {
    return saturate(behind / max(distance, 0.0001));
}

#endif  // POLIGON_DEPTH_HLSLI
