// Colors: sRGB encoding and brightness.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_COLOR_HLSLI
#define POLIGON_COLOR_HLSLI

// Linear color to the sRGB encoding 8-bit color images use.
float3 LinearToSrgb(float3 color) {
    float3 low = color * 12.92;
    float3 high = 1.055 * pow(max(color, 0.0), 1.0 / 2.4) - 0.055;
    return lerp(high, low, step(color, 0.0031308));
}

// The sRGB encoding of 8-bit color images back to linear color (the exact curve, as the
// graphics card decodes sRGB textures).
float3 SrgbToLinear(float3 color) {
    float3 low = color / 12.92;
    float3 high = pow(max((color + 0.055) / 1.055, 0.0), 2.4);
    return lerp(high, low, step(color, 0.04045));
}

// Brightness of a linear color as the eye weighs it (Rec. 709).
float Luminance(float3 color) {
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

#endif  // POLIGON_COLOR_HLSLI
