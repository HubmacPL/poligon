// A game's render pass (examples/render/custom_pass): a scanner's pulse, a ring of light that
// runs across the land from a point. At RenderPassPoint::AfterWater it reads the scene's depth,
// works out each pixel's place in the world, and adds light where that place lies on the ring.
// It runs before TAA with the jittered camera, so TAA smooths its edges like the scene's.
#define PASS_HAS_PARAMETERS
struct PassParameters {
    float3 center;  // the pulse's starting point, relative to the camera
    float radius;   // meters the ring has run
    float3 color;   // its light (linear, may exceed 1)
    float width;    // meters across the ring
};
static const PassParameters kPassDefaults = {float3(0.0, 0.0, 0.0), 10.0, float3(0.2, 2.0, 3.0), 1.5};
#include "poligon/pass.hlsli"

POLIGON_PASS_TEXTURE(Texture2D<float>, scene_depth)

struct PassOutput {
    float4 light : SV_Target0;
};

PassOutput Pass(PassInput input) {
    PassOutput output;
    float depth = scene_depth.Load(int3(int2(input.position.xy), 0));
    // Reversed depth: 0 is the sky, which the pulse does not light.
    float3 place = WorldPositionFromDepth(input.uv, depth, PassInverseViewProjection());
    float distance = length(place.xz - pass_parameters.center.xz);
    float ring = saturate(1.0 - abs(distance - pass_parameters.radius) / pass_parameters.width);
    // Fainter behind the ring than ahead of it, and nothing on the sky.
    float trail = distance < pass_parameters.radius ? 0.15 * saturate(1.0 - (pass_parameters.radius - distance) / 20.0) : 0.0;
    output.light = float4(pass_parameters.color * (ring * ring + trail) * (depth > 0.0 ? 1.0 : 0.0), 1.0);
    return output;
}
