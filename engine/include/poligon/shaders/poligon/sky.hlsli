// The simple sky gradient and the sky's own brightness.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_SKY_HLSLI
#define POLIGON_SKY_HLSLI

// Color of the sky in a given direction: zenith straight up, horizon at eye level, ground below.
// The same function draws the sky and lights objects from it, so the two always agree.
float3 SkyColor(float3 direction, float3 zenith, float3 horizon, float3 ground) {
    float height = direction.y;
    if (height >= 0.0) {
        // The sky pales quickly towards the horizon, hence the square root.
        return lerp(horizon, zenith, sqrt(saturate(height)));
    }
    return lerp(horizon, ground, saturate(-height * 5.0));
}

// What the drawn sky, its clouds and their mirror image in water are multiplied by, so that
// they reach the screen at Environment::sky_brightness whatever the scene's exposure (the
// tone mapping pass multiplies everything by the exposure afterwards). sky_exposure: x the
// brightness over the fixed exposure; y, z, w automatic exposure's target, lowest and
// highest multiplier (y 0: off). adapted: the brightness automatic exposure is adapted to,
// as the tone mapping pass reads it. (1, 0, 0, 0) gives 1: the sky exposed with the scene.
float SkyExposureScale(float4 sky_exposure, float adapted) {
    if (sky_exposure.y <= 0.0) {
        return sky_exposure.x;
    }
    return sky_exposure.x / clamp(sky_exposure.y / max(adapted, 0.0001), sky_exposure.z, sky_exposure.w);
}

#endif  // POLIGON_SKY_HLSLI
