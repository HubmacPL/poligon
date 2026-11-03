// A full-screen pass for render_pass_test with two outputs: its own target `count`, which adds
// 1/16 to its history every frame (starting again at 1/16 without one), and the scene, which
// shows the count as gray.
#include "poligon/pass.hlsli"

POLIGON_PASS_TEXTURE(Texture2D<float>, count_history)

struct PassOutput {
    float4 scene : SV_Target0;
    float count : SV_Target1;
};

PassOutput Pass(PassInput input) {
    float previous = PassHasHistory() ? count_history.Load(int3(int2(input.position.xy), 0)) : 0.0;
    PassOutput output;
    output.count = previous + 1.0 / 16.0;
    output.scene = float4(output.count.xxx, 1.0);
    return output;
}
