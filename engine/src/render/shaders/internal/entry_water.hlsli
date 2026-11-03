// The fragment shader of a material on the water path (Renderer::DrawWater), drawn after the
// scene over its single-sample image, testing and writing depth: the material's Surface (the
// engine's WaterSurface without it), then its Water (DefaultWater without it), the distance
// fog and haze, and at the shore, where the water is only centimeters deep, a fade into the
// ground under it, so the edge is soft. Private to the engine.
#include "poligon_internal/fragment_common.hlsli"

float4 main(MaterialInterpolants input, bool is_front_face : SV_IsFrontFace) : SV_Target0 {
    SurfaceInput surface_input = MakeSurfaceInput(input, is_front_face);
    MaterialSurface surface = CallSurface(surface_input);
    WaterInput water = MakeWaterInput(surface_input);
#ifdef MATERIAL_HAS_WATER
    float3 color = Water(surface, water);
#else
    float3 color = DefaultWater(surface, water);
#endif

#ifndef MATERIAL_OWN_FOG
    // Distance fog in its own color, then the haze of distance (volumetric fog is laid over later).
    if (fog.a > 0.0) {
        color = lerp(color, fog.rgb, 1.0 - exp(-water.distance * fog.a));
    }
    color = ApplyAerialPerspective(color, water.position);
#endif

    float shore = SoftFade(water.depth, water_wind.w) * saturate(surface.alpha);
    return float4(lerp(WaterSceneColor(water.uv), color, shore), 1.0);
}
