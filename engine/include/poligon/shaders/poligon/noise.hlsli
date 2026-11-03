// Noise for pixels: spreading banding into fine grain, and the dithered fade between levels of detail.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_NOISE_HLSLI
#define POLIGON_NOISE_HLSLI

// A different value in 0..1 for every pixel, evenly spread over neighbors (Jorge Jimenez).
// Used to turn the banding of low sample counts into fine noise that a blur then removes.
float InterleavedGradientNoise(float2 pixel) {
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

// Fading between two levels of detail: while a plant changes level, both levels are drawn
// and each keeps the pixels the other drops, by a fixed per-pixel threshold ("dithered
// fade"). `fade` comes with each instance: 1 = drawn whole; between 0 and 1 = fading in,
// that share of pixels kept; between -1 and 0 = fading out, that share of pixels dropped.
bool KeptByFade(float fade, float2 pixel) {
    if (fade >= 1.0) {
        return true;
    }
    float threshold = InterleavedGradientNoise(pixel);
    return fade > 0.0 ? threshold < fade : threshold >= -fade;
}

#endif  // POLIGON_NOISE_HLSLI
