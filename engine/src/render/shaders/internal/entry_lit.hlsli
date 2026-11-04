// The fragment shader of a material in the lit passes: the scene pass (with multisampling),
// the scene pass after the depth pass (POLIGON_VARIANT_FRAGMENT_SCENE_AFTER_DEPTH: the depth
// test runs before the shader, so only the surface a pixel finally shows is lit) and the blend
// pass (POLIGON_VARIANT_FRAGMENT_BLEND: over the finished scene, testing the depth pass's image
// itself, with the fog in front of the surface). The render target is linear and wide-range;
// tone mapping happens in a later pass. Private to the engine.
#include "poligon_internal/fragment_common.hlsli"

#ifdef POLIGON_VARIANT_FRAGMENT_BLEND
// How much fog lies between the camera (at 0) and `distance` along `direction`: the
// density of fog.frag.hlsl summed in eight steps.
float FogOpticalDepth(float3 direction, float distance) {
    float step_length = distance / 8.0;
    float total = 0.0;
    for (int i = 0; i < 8; ++i) {
        float height = direction.y * (float(i) + 0.5) * step_length;
        total += blend_fog.y * exp(-max(height - blend_fog.w, 0.0) * blend_fog.z) * step_length;
    }
    return total;
}

// The volumetric fog in front of a blended surface, taken from the fog walked to the scene
// behind it: along one ray the part let through to the surface is the part let through to
// the scene raised to the share of fog that lies before the surface, and the fog's light
// grows with the part it blocks. Mixed over the fogged scene by alpha, this gives the same
// result as fogging the mix (the fog's light cancels out).
float3 ApplyFogInFront(float3 color, float3 world_position, float2 pixel) {
    if (blend_fog.x < 0.5) {
        return color;
    }
    float2 uv = pixel / blend_screen.xy;
    float4 behind = fog_texture.SampleLevel(fog_sampler, uv, 0.0);
    float depth = scene_depth_texture.Load(int3(int2(pixel), 0));
    float surface_distance = length(world_position);
    float3 direction = world_position / max(surface_distance, 0.0001);
    float behind_distance = blend_screen.z;
    if (depth > 0.0) {
        behind_distance = min(length(WorldPositionFromDepth(uv, depth, blend_inverse_view_projection)), blend_screen.z);
    }
    float near = FogOpticalDepth(direction, min(surface_distance, blend_screen.z));
    float far = FogOpticalDepth(direction, behind_distance);
    float share = far > 1e-6 ? saturate(near / far) : 0.0;
    float let_through = pow(max(behind.a, 1e-6), share);
    float blocked_behind = 1.0 - behind.a;
    float3 added = behind.rgb * (blocked_behind > 1e-4 ? (1.0 - let_through) / blocked_behind : share);
    return color * let_through + added;
}
#endif

#ifdef POLIGON_VARIANT_FRAGMENT_SCENE_AFTER_DEPTH
// The depth pass has drawn the final depth; test it before running the shader. Discards
// below then only drop color (depth is not written in this pass).
[earlydepthstencil]
#endif
float4 main(MaterialInterpolants input, bool is_front_face : SV_IsFrontFace) : SV_Target0 {
    if (!KeptByFade(input.fade, input.clip_position.xy + float2(material_engine.w, 0.0))) {
        discard;
    }
#ifdef POLIGON_VARIANT_FRAGMENT_BLEND
    // Behind what the scene shows here (reversed depth: larger is nearer).
    if (input.clip_position.z < scene_depth_texture.Load(int3(int2(input.clip_position.xy), 0))) {
        discard;
    }
#endif
    MaterialSurface surface = CallSurface(MakeSurfaceInput(input, is_front_face));
    float alpha = surface.alpha;

    // Alpha cutout: pixels below the cutoff are not drawn (leaves, fences). With multisampling
    // the edge is smoothed by covering only some of the pixel's samples ("alpha to coverage").
    // Blended materials have no cutoff (0).
    float alpha_cutoff = material_engine.x;
    float coverage = 1.0;
    if (alpha_cutoff > 0.0) {
        if (options.y > 0.5) {
            coverage = saturate((alpha - alpha_cutoff) / max(fwidth(alpha), 0.0001) + 0.5);
            if (coverage <= 0.0) {
                discard;
            }
        } else if (alpha < alpha_cutoff) {
            discard;
        }
    }

#ifndef POLIGON_VARIANT_FRAGMENT_BLEND
    if (screen.z > 0.5) {
#ifdef MATERIAL_HAS_CUSTOM
        const float own_share = 1.0;
#else
        const float own_share = 0.0;
#endif
        return float4(LightInputsView(surface, input.world_position, own_share, (int)screen.z), coverage);
    }
#endif
    float3 color = ShadeMaterialSurface(surface, input.world_position, input.clip_position.xy);
#ifdef POLIGON_VARIANT_FRAGMENT_BLEND
#ifndef MATERIAL_OWN_FOG
    color = ApplyFogInFront(color, input.world_position, input.clip_position.xy);
#endif
    return float4(color, saturate(alpha));
#else
    return float4(color, coverage);
#endif
}
