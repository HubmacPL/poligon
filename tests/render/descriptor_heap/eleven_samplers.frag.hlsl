// A material as the engine binds one, 11 textures: slot 0 has the color, the others white.
#define SLOT(n)                                                                  \
    [[vk::combinedImageSampler]][[vk::binding(n, 2)]]                            \
    Texture2D<float4> texture##n : register(t##n, space2);                       \
    [[vk::combinedImageSampler]][[vk::binding(n, 2)]]                            \
    SamplerState sampler##n : register(s##n, space2);

SLOT(0) SLOT(1) SLOT(2) SLOT(3) SLOT(4) SLOT(5) SLOT(6) SLOT(7) SLOT(8) SLOT(9) SLOT(10)

#define READ(n) texture##n.SampleLevel(sampler##n, float2(0.5, 0.5), 0.0)

float4 main() : SV_Target {
    return READ(0) * READ(1) * READ(2) * READ(3) * READ(4) * READ(5) * READ(6) * READ(7) * READ(8) *
           READ(9) * READ(10);
}
