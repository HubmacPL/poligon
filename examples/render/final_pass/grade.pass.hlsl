// A game's own final grade of the picture (examples/render/final_pass), in the shape of an older
// game's last shader: at RenderPassPoint::BeforeToneMapping, on the linear scene before the
// exposure and the tone curve, it blurs the picture towards the frame's edges, adds local
// contrast against the blurred picture, changes saturation by the brightness the picture will
// be shown at, and tints it. It reads the engine's "bloom" (the scene blurred over many sizes,
// made for it even with PostSettings::bloom_strength 0, which then adds none) and "exposure"
// (the multiplier tone mapping applies next, automatic exposure included).
#define PASS_HAS_PARAMETERS
struct PassParameters {
    float4 edge;        // x: distance from the middle (-1..1 across) where the blur starts, y: over how far it grows, z: its strength
    float4 contrast;    // x: share of detail added where brighter than the blur, y: where darker
    float4 saturation;  // s = clamp(shown brightness * x + y, z, w); color = lerp(brightness, color, s)
    float4 tint;        // rgb: multiplies the result
};
static const PassParameters kPassDefaults = {float4(0.45, 0.5, 1.0, 0.0), float4(0.8, 0.4, 0.0, 0.0), float4(2.5, 0.6, 0.7, 1.4),
                                             float4(1.0, 0.97, 1.1, 0.0)};
#include "poligon/pass.hlsli"

POLIGON_PASS_TEXTURE(Texture2D<float4>, scene_color)
POLIGON_PASS_TEXTURE(Texture2D<float4>, bloom)
POLIGON_PASS_TEXTURE(Texture2D<float>, exposure)

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    float3 scene = scene_color.Load(int3(int2(input.position.xy), 0)).rgb;
    float3 blurred = bloom.SampleLevel(bloom_sampler, input.uv, 0.0).rgb;
    float shown = exposure.Load(int3(0, 0, 0));
    float4 edge = pass_parameters.edge;
    float3 color = lerp(scene, blurred, saturate((length(input.ndc) - edge.x) / edge.y) * edge.z);
    float3 detail = color - blurred;
    color += detail * select(detail > 0.0, pass_parameters.contrast.x, pass_parameters.contrast.y);
    float brightness = dot(color, float3(0.2126, 0.7152, 0.0722));
    float4 saturation = pass_parameters.saturation;
    float s = clamp(brightness * shown * saturation.x + saturation.y, saturation.z, saturation.w);
    PassOutput output;
    output.color = float4(lerp(brightness.xxx, color, s) * pass_parameters.tint.rgb, 1.0);
    return output;
}
