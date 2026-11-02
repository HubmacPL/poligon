// One cell of the test picture. Both of its tables are bound once and left alone by the draws that
// follow, so they are the ones that go stale when SDL changes heaps: the wrong descriptors move
// the cell or lose it.
[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
Texture2D<float> size_texture : register(t0, space0);
[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
SamplerState size_sampler : register(s0, space0);

[[vk::binding(1, 0)]]
ByteAddressBuffer cells : register(t1, space0);  // per cell: corner xy, size xy, as SDL binds buffers as bytes

cbuffer DrawUniforms : register(b0, space1) {
    uint cell;
};

float4 main(uint vertex_id : SV_VertexID) : SV_Position {
    const float2 corner = float2(vertex_id & 1, vertex_id >> 1);
    const float size = size_texture.SampleLevel(size_sampler, float2(0.5, 0.5), 0.0);
    const float4 place = asfloat(cells.Load4(cell * 16));
    return float4(place.xy + corner * place.zw * size, 0.0, 1.0);
}
