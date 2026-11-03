// The engine's wind as functions, as every vertex shader of plants applies it.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_WIND_HLSLI
#define POLIGON_WIND_HLSLI

// Wind (Environment::wind_*, Material::wind_*). `wind`: xy = the direction it blows towards
// (world x and z), z = strength, w = time in seconds. `response`: x = how much the plant
// bends, y = how much its leaves flutter. `foot` is the plant's base (the model's origin),
// `local` the vertex in the model's own coordinates. Positions are relative to the camera;
// `noise_shift` added to them gives world-fixed ones for the gusts (see NoiseShift in
// renderer_internal.h). Returns the moved position.
// Smooth noise in 0..1 with features about one unit apart: random values at whole
// coordinates, blended in between. A small change of `place` changes the value a little
// (a hash of `place` itself would jump), so float rounding of positions cannot show.
float WindNoise(float2 place) {
    float2 cell = floor(place);
    float2 f = place - cell;
    f = f * f * (3.0 - 2.0 * f);
    float a = frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
    float b = frac(sin(dot(cell + float2(1.0, 0.0), float2(12.9898, 78.233))) * 43758.5453);
    float c = frac(sin(dot(cell + float2(0.0, 1.0), float2(12.9898, 78.233))) * 43758.5453);
    float d = frac(sin(dot(cell + float2(1.0, 1.0), float2(12.9898, 78.233))) * 43758.5453);
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float3 ApplyWind(float3 world_position, float3 foot, float3 local, float4 wind, float2 response, float3 noise_shift) {
    if (wind.z <= 0.0 || (response.x <= 0.0 && response.y <= 0.0)) {
        return world_position;  // no wind, or a material that does not move (rock, bark of a stump)
    }
    float2 direction = wind.xy;
    float height = max(world_position.y - foot.y, 0.0);
    // Gusts travel over the land as two waves; every plant starts them at a slightly
    // different moment, so that a forest does not move as one: the moment comes from smooth
    // noise over the land (two turns over a few meters), so it does not depend on how the
    // plant's position was rounded.
    float2 fixed_foot = foot.xz + noise_shift.xz;
    float phase = WindNoise(fixed_foot * 0.45) * 12.566;
    float along = dot(fixed_foot, direction);
    float gust = (0.5 + 0.5 * sin(along * 0.08 - wind.w * 1.2 + phase)) *
                 (0.7 + 0.3 * sin(along * 0.31 - wind.w * 2.7 + phase * 2.0));
    // Bending: the whole plant leans downwind, the more the higher up a point is.
    float bend = response.x * wind.z * gust * height * 0.03;
    float3 moved = world_position + float3(direction.x, 0.0, direction.y) * bend;
    // A bent stem does not get longer: the top comes down a little.
    moved.y -= 0.5 * bend * bend / max(height, 0.5);
    // Flutter: leaves and blades shiver each on their own, more towards the tips. Bark and
    // trunks (flutter 0) skip the three extra sines.
    if (response.y > 0.0) {
        float seed = dot(local, float3(7.13, 3.71, 5.29));
        float amplitude = response.y * wind.z * (0.3 + 0.7 * gust) * 0.04 * saturate(height * 2.0);
        moved += float3(sin(wind.w * 9.0 + seed), 0.5 * sin(wind.w * 7.3 + seed * 1.7), cos(wind.w * 8.1 + seed * 2.3)) * amplitude;
    }
    return moved;
}

#endif  // POLIGON_WIND_HLSLI
