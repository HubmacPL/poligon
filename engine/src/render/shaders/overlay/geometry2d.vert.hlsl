// 2D geometry over the finished picture (Renderer::DrawGeometry2D): the triangles of one draw sit in the
// frame's buffer of 2D vertices, 32 bytes each (Geometry2DVertex in overlay_state.h): position in pixels,
// texture coordinates, color premultiplied by alpha (as given, sRGB-encoded). The draw's own translation
// and transform (a 4 x 4 matrix in pixels, as RmlUi gives it) are applied before the pixels become clip space.

[[vk::binding(0, 0)]]
ByteAddressBuffer vertices : register(t0, space0);

cbuffer Geometry2DUniforms : register(b0, space1) {
    float4x4 transform;  // pixels to pixels, homogeneous
    float4 screen;       // xy: output size in pixels, z: index of this draw's first vertex
    float4 translation;  // xy: added to every position before the transform
};

struct VertexOutput {
    float4 clip_position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
};

VertexOutput main(uint vertex_index : SV_VertexID) {
    uint address = ((uint)screen.z + vertex_index) * 32;
    float2 position = asfloat(vertices.Load2(address));
    float2 uv = asfloat(vertices.Load2(address + 8));
    float4 color = asfloat(vertices.Load4(address + 16));
    float4 pixel = mul(transform, float4(position + translation.xy, 0.0, 1.0));
    VertexOutput output;
    output.clip_position = float4(pixel.x * 2.0 / screen.x - pixel.w, pixel.w - pixel.y * 2.0 / screen.y, 0.0, pixel.w);
    output.uv = uv;
    output.color = color;
    return output;
}
