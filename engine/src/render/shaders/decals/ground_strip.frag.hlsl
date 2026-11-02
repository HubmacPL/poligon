// Ground strips: a mesh lying on the land, painted onto what the scene shows there. The depth
// image gives the point of the scene behind this pixel. The strip shows when that point does
// not rise above the strip's surface by more than a tolerance. Measured along the surface's
// normal, this does not depend on the angle of view as an offset of depth would, and as only
// the strip's front faces are drawn, whatever stands between the camera and the strip lies above
// its surface, so nothing shows through a hill. The point of the scene is what is lit, so the
// strip has the same shadows as the ground, even where the mesh runs a little under it.
#define LIGHTING_SHADOW_BINDING 2
#define LIGHTING_SHADOW_T t2
#define LIGHTING_SHADOW_S s2
#define LIGHTING_AO_BINDING 3
#define LIGHTING_AO_T t3
#define LIGHTING_AO_S s3
#define LIGHTING_CLOUD_BINDING 4
#define LIGHTING_CLOUD_T t4
#define LIGHTING_CLOUD_S s4
#define LIGHTING_SKY_BINDING 5
#define LIGHTING_SKY_T t5
#define LIGHTING_SKY_S s5
#define LIGHTING_RADIANCE_BINDING 6
#define LIGHTING_RADIANCE_T t6
#define LIGHTING_RADIANCE_S s6
#define LIGHTING_SPOT_SHADOW_BINDING 7
#define LIGHTING_SPOT_SHADOW_T t7
#define LIGHTING_SPOT_SHADOW_S s7
// The lights' storage buffer comes after the 8 textures.
#define LIGHTING_LIGHT_DATA_BINDING 8
#define LIGHTING_LIGHT_DATA_T t8
#include "lighting.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> strip_texture : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState strip_sampler : register(s0, space2);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
Texture2D<float> depth_texture : register(t1, space2);
[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
SamplerState depth_sampler : register(s1, space2);

cbuffer GroundStripUniforms : register(b1, space3) {
    float4x4 inverse_view_projection;
    float4 strip_screen;  // xy: drawn size in pixels, z: tolerance, w: tolerance per meter
    float4 strip_color;   // linear color and alpha
    float4 strip_surface; // x: metallic, y: roughness, z: cosine of the largest angle
};

struct FragmentInput {
    float4 clip_position : SV_Position;
    float3 world_position : TEXCOORD0;
    float3 world_normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
};

float3 WorldAt(int2 pixel) {
    pixel = clamp(pixel, int2(0, 0), int2(strip_screen.xy) - 1);
    float depth = depth_texture.Load(int3(pixel, 0));
    return WorldPositionFromDepth((float2(pixel) + 0.5) / strip_screen.xy, depth, inverse_view_projection);
}

// The shorter of two steps to neighbors; at the picture's edge one of them is empty.
float3 Nearer(float3 a, float3 b) {
    float a_length = dot(a, a);
    float b_length = dot(b, b);
    if (a_length <= 0.0) {
        return b;
    }
    return b_length <= 0.0 || a_length < b_length ? a : b;
}

float4 main(FragmentInput input) : SV_Target0 {
    int2 pixel = int2(input.clip_position.xy);
    float depth = depth_texture.Load(int3(pixel, 0));
    if (depth <= 0.0) {
        discard;  // sky: no ground to lie on
    }
    float3 world = WorldPositionFromDepth((float2(pixel) + 0.5) / strip_screen.xy, depth, inverse_view_projection);
    float3 strip_normal = normalize(input.world_normal);
    float tolerance = strip_screen.z + length(world - camera_position.xyz) * strip_screen.w;
    if (dot(world - input.world_position, strip_normal) > tolerance) {
        discard;
    }

    // The surface's direction from neighboring depths, as decals find it: the side of a crate
    // standing on the strip is low enough to pass the test above, but it faces away.
    float3 left = world - WorldAt(pixel + int2(-1, 0));
    float3 right = WorldAt(pixel + int2(1, 0)) - world;
    float3 up = world - WorldAt(pixel + int2(0, -1));
    float3 down = WorldAt(pixel + int2(0, 1)) - world;
    float3 along_x = Nearer(left, right);
    float3 along_y = Nearer(up, down);
    float3 scene_normal = normalize(cross(along_y, along_x));
    if (dot(scene_normal, camera_position.xyz - world) < 0.0) {
        scene_normal = -scene_normal;
    }
    if (dot(scene_normal, strip_normal) < strip_surface.z) {
        discard;
    }

    float4 texel = strip_texture.Sample(strip_sampler, input.uv) * strip_color;
    if (texel.a < 0.002) {
        discard;
    }

    Surface surface;
    surface.base_color = texel.rgb;
    surface.metallic = strip_surface.x;
    surface.roughness = strip_surface.y;
    surface.occlusion = 1.0;
    surface.direct_occlusion = 1.0;
    surface.surface_normal = strip_normal;
    surface.normal = strip_normal;
    surface.world_position = world;
    surface.pixel = input.clip_position.xy;
    surface.thin_foliage = false;
    surface.emission = float3(0.0, 0.0, 0.0);
    return float4(ShadeSurface(surface), texel.a);
}
