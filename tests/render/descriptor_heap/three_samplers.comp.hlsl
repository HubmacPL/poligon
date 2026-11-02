// Writes one cell of the picture with the color of texture 0. The output is bound once, with the
// pipeline, and goes stale when SDL changes heaps during a dispatch.
#define SLOT(n)                                                                  \
    [[vk::combinedImageSampler]][[vk::binding(n, 0)]]                            \
    Texture2D<float4> texture##n : register(t##n, space0);                       \
    [[vk::combinedImageSampler]][[vk::binding(n, 0)]]                            \
    SamplerState sampler##n : register(s##n, space0);

SLOT(0) SLOT(1) SLOT(2)

[[vk::image_format("rgba8")]][[vk::binding(0, 1)]]
RWTexture2D<unorm float4> picture : register(u0, space1);

[[vk::binding(0, 2)]]
cbuffer DispatchUniforms : register(b0, space2) {
    uint2 cell_corner;
};

#define READ(n) texture##n.SampleLevel(sampler##n, float2(0.5, 0.5), 0.0)

[numthreads(4, 4, 1)]
void main(uint3 thread : SV_DispatchThreadID) {
    picture[cell_corner + thread.xy] = READ(0) * READ(1) * READ(2);
}
