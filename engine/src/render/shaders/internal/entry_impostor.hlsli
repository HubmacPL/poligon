// The fragment shader of a material's impostors in the scene pass (and the scene pass after
// the depth pass, POLIGON_VARIANT_FRAGMENT_IMPOSTOR_AFTER_DEPTH): blends four baked frames and
// lights the result with the material's Light and Ambient, so a distant forest follows the sun,
// the sky and the fog as the near one does. The vertex shader is the engine's
// (vegetation/impostor.vert.hlsl). The baked pictures take the pass's slots 14 and 15, and with
// MATERIAL_HAS_CUSTOM the third one, the material's MaterialCustom, slot 7 (such a material has
// seven textures of its own); the material's own textures stay bound, its Surface is not called.
// The third picture's first two values are the material's, the third the share of the pixel its
// own parts made (the rest is lit by the engine's light), the fourth whether it is translucent.
// Private to the engine.
#define POLIGON_IMPOSTOR_SHARE
#include "poligon_internal/fragment_common.hlsli"
#define IMPOSTOR_FRAGMENT
#define IMPOSTOR_NORMALS
#define IMPOSTOR_COLOR_BINDING 14
#define IMPOSTOR_COLOR_T t14
#define IMPOSTOR_COLOR_S s14
#define IMPOSTOR_NORMAL_BINDING 15
#define IMPOSTOR_NORMAL_T t15
#define IMPOSTOR_NORMAL_S s15
#ifdef MATERIAL_HAS_CUSTOM
#define IMPOSTOR_CUSTOM
#define IMPOSTOR_CUSTOM_BINDING 7
#define IMPOSTOR_CUSTOM_T t7
#define IMPOSTOR_CUSTOM_S s7
#endif
#include "poligon_internal/impostor.hlsli"

// The impostor's own values (draw_engine): x the alpha cutoff, y the roughness, z the frame's
// noise offset, w 1 = the normal picture's alpha is occlusion; draw_engine_more.x the share of the
// occlusion on direct light (InstanceOptions::occlusion_direct).

struct ImpostorInterpolants {
    float4 clip_position : SV_Position;
    float4 atlas_uv01 : TEXCOORD0;  // frames 0 and 1: position in the atlas
    float4 atlas_uv23 : TEXCOORD1;  // frames 2 and 3
    float4 frame_uv01 : TEXCOORD2;  // frames 0 and 1: position within the frame
    float4 frame_uv23 : TEXCOORD3;  // frames 2 and 3
    float3 world_position : TEXCOORD4;
    float3 axis_x : TEXCOORD5;      // the instance's rotation, to turn baked normals
    float3 axis_y : TEXCOORD6;
    float3 axis_z : TEXCOORD7;
    float4 blend_fade : TEXCOORD8;  // xy: weights between the frames, z: fade, w: brightness
};

#ifdef POLIGON_VARIANT_FRAGMENT_IMPOSTOR_AFTER_DEPTH
[earlydepthstencil]
#endif
float4 main(ImpostorInterpolants input) : SV_Target0 {
    if (!KeptByFade(input.blend_fade.z, input.clip_position.xy + float2(draw_engine.z, 0.0))) {
        discard;
    }
    float2 atlas_uv[4] = {input.atlas_uv01.xy, input.atlas_uv01.zw, input.atlas_uv23.xy, input.atlas_uv23.zw};
    float2 frame_uv[4] = {input.frame_uv01.xy, input.frame_uv01.zw, input.frame_uv23.xy, input.frame_uv23.zw};
    ImpostorTexel texel = SampleImpostor(atlas_uv, frame_uv, input.blend_fade.xy);
    if (texel.color.a < draw_engine.x) {
        discard;
    }

    float3 local_normal = texel.normal;
    float3 normal = normalize(input.axis_x * local_normal.x + input.axis_y * local_normal.y + input.axis_z * local_normal.z);
    // The baked normals blended here (filtering, smaller copies, four frames) are of many
    // leaves: the shorter their mean, the wider they spread (Toksvig: variance = (1 - l) / l).
    float normal_length = clamp(length(local_normal) / max(texel.color.a, 0.0001), 0.001, 1.0);
    MaterialSurface surface;
    surface.base_color = texel.color.rgb * input.blend_fade.w;
    surface.alpha = 1.0;
    surface.metallic = 0.0;
    surface.roughness = draw_engine.y;
    surface.occlusion = draw_engine.w > 0.5 ? texel.occlusion : 1.0;
    surface.direct_occlusion = lerp(1.0, surface.occlusion, draw_engine_more.x);
    surface.normal = normal;
    surface.geometric_normal = normal;
#ifdef MATERIAL_HAS_CUSTOM
    surface.translucent = texel.custom.w > 0.5;
    poligon_own_share = saturate(texel.custom.z);
#else
    surface.translucent = true;
#endif
    surface.emission = float3(0.0, 0.0, 0.0);
    surface.normal_variance = (1.0 - normal_length) / normal_length;
    surface.custom = PoligonUnpackCustom(texel.custom);
    if (screen.z > 0.5) {
        return float4(LightInputsView(surface, input.world_position, poligon_own_share, (int)screen.z), 1.0);
    }
    return float4(ShadeMaterialSurface(surface, input.world_position, input.clip_position.xy), 1.0);
}
