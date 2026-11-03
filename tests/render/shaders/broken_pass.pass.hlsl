// A pass shader that must not build: a full-screen pass that declares a storage texture.
#include "poligon/pass.hlsli"

POLIGON_PASS_STORAGE_TEXTURE(RWTexture2D<float4>, result)

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    PassOutput output;
    output.color = 1.0;
    return output;
}
