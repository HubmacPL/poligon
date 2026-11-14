// Contrast adaptive sharpening after tone mapping (PostSettings::adaptive_sharpening): AMD's
// FidelityFX CAS (third_party/fidelityfx_cas, MIT), its 32-bit filter without scaling, run per
// pixel. It reads the tone-mapped picture as linear values 0 to 1 (an sRGB image read as such)
// and writes the output, which the card stores as sRGB again: the case CAS calls "sRGB with
// slightly better quality". It sharpens more where the local contrast is low and less at strong
// edges, so it gives back fine texture without the rings a plain unsharp mask leaves.

#define A_GPU 1
#define A_HLSL 1
#include "../third_party/fidelityfx_cas/ffx_a.h"

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> source_texture : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState source_sampler : register(s0, space2);

cbuffer SharpenUniforms : register(b0, space3) {
    float4 parameters;  // x: sharpness 0 to 1 (CAS's own), yz: the picture's size in pixels
};

AF3 CasLoad(ASU2 p) {
    return source_texture.Load(int3(p, 0)).rgb;
}
void CasInput(inout AF1 r, inout AF1 g, inout AF1 b) {}

#include "../third_party/fidelityfx_cas/ffx_cas.h"

struct FragmentInput {
    float4 clip_position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 ndc : TEXCOORD1;
};

float4 main(FragmentInput input) : SV_Target0 {
    AU4 const0;
    AU4 const1;
    CasSetup(const0, const1, parameters.x, parameters.y, parameters.z, parameters.y, parameters.z);
    AF3 color;
    CasFilter(color.r, color.g, color.b, AU2(input.clip_position.xy), const0, const1, true);
    return float4(color, 1.0);
}
