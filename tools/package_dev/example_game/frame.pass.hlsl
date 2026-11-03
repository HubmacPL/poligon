// The example game's render pass: a black frame around the picture, after tone mapping.
#define PASS_HAS_PARAMETERS
struct PassParameters {
    float border;  // share of the picture's width and height
};
static const PassParameters kPassDefaults = {0.1};
#include "poligon/pass.hlsli"

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    float2 edge = min(input.uv, 1.0 - input.uv);
    PassOutput output;
    output.color = float4(0.0, 0.0, 0.0, any(edge < pass_parameters.border) ? 1.0 : 0.0);
    return output;
}
