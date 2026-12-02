// 2D geometry over the finished picture: texture times color, both premultiplied by alpha and sRGB-encoded
// as they are given (the texture is read without conversion), smoothed in those values as the usual 2D
// libraries do; the result goes to linear light for the sRGB output image, which blends it premultiplied.

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> geometry_texture : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState geometry_sampler : register(s0, space2);

struct FragmentInput {
    float4 clip_position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
};

float3 SrgbToLinear(float3 c) {
    return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float4 main(FragmentInput input) : SV_Target0 {
    float4 color = geometry_texture.Sample(geometry_sampler, input.uv) * input.color;
    if (color.a <= 0.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float3 straight = saturate(color.rgb / color.a);
    return float4(SrgbToLinear(straight) * color.a, color.a);
}
