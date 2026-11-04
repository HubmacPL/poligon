// The fragment shader of a material when Renderer::BakeImpostor photographs it: writes what the
// surface is, not how it is lit. Target 0: base color (sRGB-encoded) and coverage; target 1:
// the surface's facing in the model's own coordinates, as 0..1 per axis, and its ambient
// occlusion in alpha; target 2: the material's MaterialCustom, packed into two values of 0 to 1
// by the tool (PoligonPackCustom; zero without MATERIAL_HAS_CUSTOM), then 1 for a material shader
// with MaterialCustom (0 for any other: on the impostor the engine's light lights those pixels)
// and whether the surface is translucent. Cut-out pixels are dropped
// as in the lit passes. A material's Surface sees POLIGON_BAKING defined. Private to the engine.
#include "poligon_internal/fragment_common.hlsli"

struct BakeOutput {
    float4 color : SV_Target0;
    float4 normal : SV_Target1;
    float4 custom : SV_Target2;
};

BakeOutput main(MaterialInterpolants input, bool is_front_face : SV_IsFrontFace) {
    MaterialSurface surface = CallSurface(MakeSurfaceInput(input, is_front_face));
    if (material_engine.x > 0.0 && surface.alpha < material_engine.x) {
        discard;
    }
    BakeOutput output;
    output.color = float4(LinearToSrgb(saturate(surface.base_color)), 1.0);
    output.normal = float4(surface.normal * 0.5 + 0.5, surface.occlusion);
    output.custom = saturate(PoligonPackCustom(surface.custom));
#ifdef MATERIAL_HAS_CUSTOM
    output.custom.z = 1.0;
#else
    output.custom.z = 0.0;
#endif
    output.custom.w = surface.translucent ? 1.0 : 0.0;
    return output;
}
