// A mesh pass for render_pass_test: instances of a mesh in one color, writing the scene's
// depth (so the scene in front hides them and they hide what is drawn behind them later).
#define PASS_KIND PASS_KIND_MESH
#define PASS_WRITES_DEPTH
#define PASS_HAS_PARAMETERS
struct PassParameters {
    float4 color;
};
static const PassParameters kPassDefaults = {float4(0.0, 1.0, 0.0, 1.0)};
#include "poligon/pass.hlsli"

struct PassVaryings {
    float4 position : SV_Position;
};

struct PassOutput {
    float4 color : SV_Target0;
};

PassVaryings PassVertex(PassVertexInput input) {
    PassVaryings output;
    output.position = mul(PassViewProjection(), mul(input.transform, float4(input.position, 1.0)));
    return output;
}

PassOutput Pass(PassVaryings input) {
    PassOutput output;
    output.color = pass_parameters.color;
    return output;
}
