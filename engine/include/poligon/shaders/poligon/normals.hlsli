// Normal maps.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_NORMALS_HLSLI
#define POLIGON_NORMALS_HLSLI

// A normal map sample (`map`, already turned from 0..1 into -1..1) applied to a surface
// normal, in world space. The tangent directions are derived from how position and texture
// coordinates change across the pixel, so meshes need no stored tangents.
float3 ApplyNormalMapSample(float3 map, float3 normal, float3 world_position, float2 uv) {
    // Normal maps follow the OpenGL convention: red tilts the surface along u, green towards
    // the top of the image. The frame built below comes out mirrored in our screen space
    // (y runs down the screen), and v runs down the image; together that means the red
    // direction must be negated and the green one kept. tests/render/scene_render_test.cpp checks both.
    map.x = -map.x;

    float3 dp1 = ddx(world_position);
    float3 dp2 = ddy(world_position);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);
    float3 dp2_perp = cross(dp2, normal);
    float3 dp1_perp = cross(normal, dp1);
    float3 tangent = dp2_perp * duv1.x + dp1_perp * duv2.x;
    float3 bitangent = dp2_perp * duv1.y + dp1_perp * duv2.y;
    float scale = max(dot(tangent, tangent), dot(bitangent, bitangent));
    if (scale <= 0.0) {
        return normal;
    }
    float inverse_length = rsqrt(scale);
    return normalize(tangent * (map.x * inverse_length) + bitangent * (map.y * inverse_length) + normal * map.z);
}

#endif  // POLIGON_NORMALS_HLSLI
