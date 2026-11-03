// A full-screen pass for render_pass_test: lays `color` over the part of the picture inside
// `region` (uv min xy, max zw), leaving the rest as it is (blended by alpha).
#define PASS_HAS_PARAMETERS
struct PassParameters {
    float4 color;
    float4 region;
};
static const PassParameters kPassDefaults = {float4(1.0, 0.0, 0.0, 1.0), float4(0.0, 0.0, 0.25, 1.0)};
#include "poligon/pass.hlsli"

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    PassOutput output;
    bool inside = all(input.uv >= pass_parameters.region.xy) && all(input.uv <= pass_parameters.region.zw);
    output.color = float4(pass_parameters.color.rgb, inside ? 1.0 : 0.0);
    return output;
}
