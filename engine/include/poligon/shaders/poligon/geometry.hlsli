// Directions: cards facing the camera, cube map faces.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_GEOMETRY_HLSLI
#define POLIGON_GEOMETRY_HLSLI

// The right and up of a card facing back along `direction` (towards the camera, for an
// impostor or a particle), with up as close to the world's up as possible.
void FacingAxes(float3 direction, out float3 right, out float3 up) {
    float3 side = cross(float3(0.0, 1.0, 0.0), direction);
    float side_length = length(side);
    right = side_length > 0.0001 ? side / side_length : float3(1.0, 0.0, 0.0);
    up = cross(direction, right);
}

// The world direction through a point of one face of a cube map: `face` 0..5 is +x, -x,
// +y, -y, +z, -z, and `uv` runs from (0, 0) at the face image's top-left to (1, 1), in the
// layout cube map sampling uses on both Direct3D 12 and Vulkan.
float3 CubeFaceDirection(int face, float2 uv) {
    float2 p = uv * 2.0 - 1.0;
    float3 direction;
    if (face == 0) {
        direction = float3(1.0, -p.y, -p.x);
    } else if (face == 1) {
        direction = float3(-1.0, -p.y, p.x);
    } else if (face == 2) {
        direction = float3(p.x, 1.0, p.y);
    } else if (face == 3) {
        direction = float3(p.x, -1.0, -p.y);
    } else if (face == 4) {
        direction = float3(p.x, -p.y, 1.0);
    } else {
        direction = float3(-p.x, -p.y, -1.0);
    }
    return normalize(direction);
}

#endif  // POLIGON_GEOMETRY_HLSLI
