// A full-screen pass for render_pass_test: shows a texture the game sets on the call.
#include "poligon/pass.hlsli"

POLIGON_PASS_TEXTURE(Texture2D<float4>, picture)

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    PassOutput output;
    output.color = float4(picture.SampleLevel(picture_sampler, input.uv, 0.0).rgb, 1.0);
    return output;
}
