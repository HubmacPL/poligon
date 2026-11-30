// The editor's outline, second half: a line of two pixels around the white of the mask.
#define PASS_HAS_PARAMETERS
struct PassParameters {
    float3 color;
};
static const PassParameters kPassDefaults = {float3(1.0, 0.45, 0.05)};
#include "poligon/pass.hlsli"

POLIGON_PASS_TEXTURE(Texture2D<float4>, mask)

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    int2 pixel = int2(input.position.xy);
    int2 last = int2(PassOutputSize()) - 1;
    float inside = mask.Load(int3(pixel, 0)).r;
    float around = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            if (x * x + y * y <= 5) {
                around = max(around, mask.Load(int3(clamp(pixel + int2(x, y), int2(0, 0), last), 0)).r);
            }
        }
    }
    PassOutput output;
    output.color = float4(pass_parameters.color, saturate(around - inside));
    return output;
}
