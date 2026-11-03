// A full-screen pass for render_pass_test: reads the scene's color and writes it back with red
// and blue swapped (the engine reads from a copy while the pass writes the scene).
#include "poligon/pass.hlsli"

POLIGON_PASS_TEXTURE(Texture2D<float4>, scene_color)

struct PassOutput {
    float4 color : SV_Target0;
};

PassOutput Pass(PassInput input) {
    PassOutput output;
    float4 scene = scene_color.Load(int3(int2(input.position.xy), 0));
    output.color = float4(scene.b, scene.g, scene.r, 1.0);
    return output;
}
