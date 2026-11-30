// The editor's outline of what is selected, first half: the selected meshes drawn white into an image of
// their own, whatever is in front of them.
#define PASS_KIND PASS_KIND_MESH
#include "poligon/pass.hlsli"

struct PassVaryings {
    float4 position : SV_Position;
};
struct PassOutput {
    float4 mask : SV_Target0;
};

PassVaryings PassVertex(PassVertexInput input) {
    PassVaryings output;
    output.position = mul(PassViewProjection(), mul(input.transform, float4(input.position, 1.0)));
    return output;
}

PassOutput Pass(PassVaryings input) {
    PassOutput output;
    output.mask = float4(1.0, 1.0, 1.0, 1.0);
    return output;
}
