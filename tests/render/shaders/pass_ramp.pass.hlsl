// A compute pass for render_pass_test: writes a ramp across its own target, red rising from left
// to right, green the thread group's row parity.
#define PASS_KIND PASS_KIND_COMPUTE
#define PASS_THREADS_X 8
#define PASS_THREADS_Y 4
#include "poligon/pass.hlsli"

POLIGON_PASS_STORAGE_TEXTURE(RWTexture2D<float4>, ramp)

void PassCompute(uint3 id) {
    if (any(id.xy >= (uint2)PassSize())) {
        return;
    }
    ramp[id.xy] = float4((id.x + 0.5) / PassSize().x, 0.0, 0.0, 1.0);
}
