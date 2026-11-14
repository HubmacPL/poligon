// What a material's vertex shader hands its fragment shaders. Locations follow the order of
// declaration on Vulkan and the semantic on Direct3D 12, so both stages use this one struct.
// Private to the engine.
#ifndef POLIGON_INTERNAL_INTERPOLANTS_HLSLI
#define POLIGON_INTERNAL_INTERPOLANTS_HLSLI

struct MaterialInterpolants {
    float4 clip_position : SV_Position;
    // Below 0 the card cuts the triangle off there, pixel by pixel: the shadow pass's focus plane
    // (Environment::shadow_focus_ahead); 0 in every other pass.
    float clip_distance : SV_ClipDistance0;
    float3 world_normal : TEXCOORD0;
    float4 color : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 world_position : TEXCOORD3;
    float fade : TEXCOORD4;            // see KeptByFade
    float4 motion_clip : TEXCOORD5;    // without the camera's shift (motion vectors, depth pass only)
    float4 previous_clip : TEXCOORD6;  // where the vertex was in the previous frame
    float2 uv1 : TEXCOORD7;            // the second set, not scaled by uv_scale
    float4 world_tangent : TEXCOORD8;  // from the extra vertex stream (w: sign), or zero
    float2 instance : TEXCOORD9;       // x: the instance's brightness, y: its random number
    float3 foot : TEXCOORD10;          // the instance's origin, relative to the camera
#ifdef POLIGON_PATH_TERRAIN
    nointerpolation float2 terrain_page : TEXCOORD11;  // x: the page of the terrain's height and weight arrays, y: its height of image value 1
    MaterialVaryings varyings : TEXCOORD12;
#else
    MaterialVaryings varyings : TEXCOORD11;
#endif
};

#endif  // POLIGON_INTERNAL_INTERPOLANTS_HLSLI
