// The fragment shader of a material in the passes that write depth only: the shadow pass
// (POLIGON_VARIANT_FRAGMENT_SHADOW, seen from the sun or a spot light) and the depth pass
// (POLIGON_VARIANT_FRAGMENT_DEPTH, seen from the camera, which also writes each pixel's motion
// on screen since the previous frame). Cut-out materials keep their visible shape (the alpha
// Surface gives; the rest of Surface is left out of this shader by the compiler), and plants
// fading between levels of detail fade here too. Private to the engine.
#include "poligon_internal/fragment_common.hlsli"

#ifdef POLIGON_VARIANT_FRAGMENT_DEPTH
float2 main(MaterialInterpolants input, bool is_front_face : SV_IsFrontFace) : SV_Target0 {
#else
void main(MaterialInterpolants input, bool is_front_face : SV_IsFrontFace) {
#endif
    if (!KeptByFade(input.fade, input.clip_position.xy + float2(material_engine.w, 0.0))) {
        discard;
    }
    if (material_engine.x > 0.0) {
        float alpha = CallSurface(MakeSurfaceInput(input, is_front_face)).alpha;
        if (alpha < material_engine.x) {
            discard;
        }
    }
#ifdef POLIGON_VARIANT_FRAGMENT_DEPTH
    if (input.motion_clip.w <= 0.0 || input.previous_clip.w <= 0.0) {
        return float2(4.0, 4.0);  // no motion worked out (see kNoMotion in renderer_internal.h)
    }
    float2 now = input.motion_clip.xy / input.motion_clip.w;
    float2 before = input.previous_clip.xy / input.previous_clip.w;
    return float2(before.x - now.x, now.y - before.y) * 0.5;
#endif
}
