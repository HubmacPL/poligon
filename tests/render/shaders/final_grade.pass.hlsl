// A render pass for tests/render/final_pass_test.cpp at RenderPassPoint::BeforeToneMapping: the
// shape of an older game's final image shader (blur towards the frame's edges, local contrast
// against the blurred image, saturation by brightness, a tint), and modes that show what it
// reads: 0 the scene, 1 "bloom", 2 "exposure" as gray, 3 the whole grade.
#define PASS_HAS_PARAMETERS
struct PassParameters {
    float4 edge;        // x: distance from the middle (ndc) where the blur starts, y: over how far it grows, z: its strength
    float4 contrast;    // x: share of detail added where brighter than the blur, y: where darker
    float4 saturation;  // s = clamp(shown brightness * x + y, z, w); color = lerp(brightness, color, s)
    float4 tint;        // rgb: multiplies the result
    int mode;
};
static const PassParameters kPassDefaults = {float4(0.5, 0.6, 0.8, 0.0), float4(0.6, 0.3, 0.0, 0.0), float4(0.8, 0.3, 0.6, 1.3),
                                             float4(1.0, 1.0, 1.0, 0.0), 3};
#include "poligon/pass.hlsli"

POLIGON_PASS_TEXTURE(Texture2D<float4>, scene_color)
POLIGON_PASS_TEXTURE(Texture2D<float4>, bloom)
POLIGON_PASS_TEXTURE(Texture2D<float>, exposure)

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    PassOutput output;
    float3 scene = scene_color.Load(int3(int2(input.position.xy), 0)).rgb;
    float3 blurred = bloom.SampleLevel(bloom_sampler, input.uv, 0.0).rgb;
    float shown = exposure.Load(int3(0, 0, 0));
    if (pass_parameters.mode == 0) {
        output.color = float4(scene, 1.0);
        return output;
    }
    if (pass_parameters.mode == 1) {
        output.color = float4(blurred, 1.0);
        return output;
    }
    if (pass_parameters.mode == 2) {
        output.color = float4(shown, shown, shown, 1.0);
        return output;
    }
    float4 edge = pass_parameters.edge;
    float3 color = lerp(scene, blurred, saturate((length(input.ndc) - edge.x) / edge.y) * edge.z);
    float3 detail = color - blurred;
    color += detail * select(detail > 0.0, pass_parameters.contrast.x, pass_parameters.contrast.y);
    float brightness = dot(color, float3(0.2126, 0.7152, 0.0722));
    float4 saturation = pass_parameters.saturation;
    float s = clamp(brightness * shown * saturation.x + saturation.y, saturation.z, saturation.w);
    color = lerp(brightness.xxx, color, s) * pass_parameters.tint.rgb;
    output.color = float4(color, 1.0);
    return output;
}
