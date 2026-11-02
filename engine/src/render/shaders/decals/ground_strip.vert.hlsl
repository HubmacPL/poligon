// Ground strips (Renderer::DrawGroundStrip): an ordinary mesh, in positions relative to the
// camera. The fragment shader works from the point of the scene behind each of its pixels.

cbuffer GroundStripVertexUniforms : register(b0, space1) {
    float4x4 view_projection;
    float4x4 model;
};

struct VertexInput {
    float3 position : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
};

struct VertexOutput {
    float4 clip_position : SV_Position;
    float3 world_position : TEXCOORD0;
    float3 world_normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
};

VertexOutput main(VertexInput input) {
    VertexOutput output;
    float4 world = mul(model, float4(input.position, 1.0));
    output.clip_position = mul(view_projection, world);
    output.world_position = world.xyz;
    output.world_normal = mul((float3x3)model, input.normal);
    output.uv = input.uv;
    return output;
}
