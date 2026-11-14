// Shadows: the sun's cascades, spot lights, clouds. They read the frame's shadow images.
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_SHADOWS_HLSLI
#define POLIGON_SHADOWS_HLSLI

#include "poligon/frame.hlsli"

// Share of sunlight the clouds let through at a place (1 without clouds).
float CloudShadow(float3 world_position) {
    if (cloud_shadow_area.w < 0.5) {
        return 1.0;
    }
    float2 uv = (world_position.xz - cloud_shadow_area.xy) * cloud_shadow_area.z;
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return 1.0;
    }
    return cloud_shadow_texture.SampleLevel(cloud_shadow_sampler, uv, 0.0);
}

// For a tent filter 5 shadow pixels wide centered `offset` pixels past a pixel center: the
// filter's weight on each of the six pixels it can touch (pixel -2 to pixel 3), folded into
// three pairs that one bilinear fetch each can read. `weights` are the pairs' weights,
// `positions` where to fetch, in pixels from the center pixel.
// Share of the tent (half width 2.5, height 1, area 6.25) that lies left of x.
float TentIntegral(float x) {
    x = clamp(x, -2.5, 2.5);
    float from_edge = 2.5 - abs(x);
    float corner = from_edge * from_edge * 0.08;  // 0.5 / 6.25
    return x < 0.0 ? corner : 1.0 - corner;
}

void TentWeights(float offset, out float3 weights, out float3 positions) {
    // The seven pixel edges from -2.5 to 3.5, relative to the tent's center.
    float integrals[7];
    [unroll] for (int edge = 0; edge < 7; ++edge) {
        integrals[edge] = TentIntegral(float(edge) - 2.5 - offset);
    }
    [unroll] for (int pair = 0; pair < 3; ++pair) {
        float a = integrals[pair * 2 + 1] - integrals[pair * 2];
        float b = integrals[pair * 2 + 2] - integrals[pair * 2 + 1];
        weights[pair] = a + b;
        positions[pair] = float(pair * 2 - 2) + b / max(a + b, 0.0001);
    }
}

// Meters from a shadow lookup to what blocks the sun there, from the average depth of the
// blockers among 9 reads 3 shadow pixels apart; false when nothing blocks it.
bool BlockerDistance(int cascade, float3 shadow_position, float2 tile_min, float2 tile_max, float texel, out float distance) {
    int2 base = int2(shadow_position.xy / texel);
    int2 lowest = int2(tile_min / texel);
    int2 highest = int2(tile_max / texel);
    float blocker_sum = 0.0;
    float blockers = 0.0;
    [unroll] for (int by = -1; by <= 1; ++by) {
        [unroll] for (int bx = -1; bx <= 1; ++bx) {
            float stored = shadow_texture.Load(int3(clamp(base + int2(bx, by) * 3, lowest, highest), 0));
            if (stored < shadow_position.z - 0.0002) {
                blocker_sum += stored;
                blockers += 1.0;
            }
        }
    }
    distance = blockers > 0.0 ? (shadow_position.z - blocker_sum / blockers) * cascade_depth[cascade] : 0.0;
    return blockers > 0.0;
}

// Shadow lookup in one cascade: 1 = lit, 0 = in shadow.
float CascadeVisibility(int cascade, float3 world_position, float3 normal) {
    // Move the lookup point off the surface by two and a half shadow pixels (the filter's
    // reach), so that a surface does not shadow itself. Fine cascades need (and get) a much
    // smaller shift than coarse ones.
    float3 offset_position = world_position + normal * (cascade_texel[cascade] * 2.5);
    float4 shadow_position = mul(shadow_matrices[cascade], float4(offset_position, 1.0));
    float texel = options.w;
    float2 tile_min = float2(cascade & 1, cascade >> 1) * 0.5 + texel * 0.5;
    float2 tile_max = tile_min + 0.5 * cascade_scale[cascade] - texel;

    // Shadows soften with distance from their caster (percentage-closer soft shadows,
    // Fernando 2005, without the usual random sampling, so that the picture stays still):
    // the average depth of what blocks the sun around the point (9 reads, 3 pixels apart)
    // gives the distance to the caster, the sun's size the penumbra, and the filter below
    // is stretched to match, from its own width up to shadow_soft.y times it.
    float scale = 1.0;
    if (shadow_soft.x > 0.0) {
        int2 base = int2(shadow_position.xy / texel);
        int2 lowest = int2(tile_min / texel);
        int2 highest = int2(tile_max / texel);
        float receiver = shadow_position.z;
        float blocker_sum = 0.0;
        float blockers = 0.0;
        [unroll] for (int by = -1; by <= 1; ++by) {
            [unroll] for (int bx = -1; bx <= 1; ++bx) {
                float stored = shadow_texture.Load(int3(clamp(base + int2(bx, by) * 3, lowest, highest), 0));
                if (stored < receiver - 0.0002) {
                    blocker_sum += stored;
                    blockers += 1.0;
                }
            }
        }
        if (blockers > 0.0) {
            float caster_distance = (receiver - blocker_sum / blockers) * cascade_depth[cascade];
            float penumbra_pixels = caster_distance * shadow_soft.x / cascade_texel[cascade];
            scale = clamp(penumbra_pixels / 5.0, 1.0, shadow_soft.y);
            // The wider filter reaches further; move the point off the surface to match.
            offset_position = world_position + normal * (cascade_texel[cascade] * 2.5 * scale);
            shadow_position = mul(shadow_matrices[cascade], float4(offset_position, 1.0));
        }
    }

    // A tent filter 5 pixels wide (5 x scale), read with 9 bilinear comparisons: soft edges
    // without the steps a box of single pixels shows. The fetches stay inside the cascade's tile.
    float stretched = texel * scale;
    float2 pixel = shadow_position.xy / stretched;
    float2 center = floor(pixel - 0.5) + 0.5;
    float2 offset = pixel - center;
    float3 weights_x, positions_x, weights_y, positions_y;
    TentWeights(offset.x, weights_x, positions_x);
    TentWeights(offset.y, weights_y, positions_y);
    float depth = shadow_position.z - 0.0002;
    float lit = 0.0;
    [unroll] for (int y = 0; y < 3; ++y) {
        [unroll] for (int x = 0; x < 3; ++x) {
            float2 uv = clamp((center + float2(positions_x[x], positions_y[y])) * stretched, tile_min, tile_max);
            lit += weights_x[x] * weights_y[y] * shadow_texture.SampleCmpLevelZero(shadow_sampler, uv, depth);
        }
    }
    // Shadows focused ahead (Environment::shadow_focus_ahead): casters are cut off at the
    // cascade's focus plane; the shadow of what lies just past it fades in over focus_fade.x
    // meters, so the cut leaves no line. Where the caster is: towards the sun, as far as the
    // blockers' depth says. (A search of its own, so that the lookup above stays as it is.)
    [branch] if (focus_fade.x > 0.0 && any(focus_plane[cascade].xyz != 0.0)) {
        float caster_distance;
        if (BlockerDistance(cascade, shadow_position.xyz, tile_min, tile_max, texel, caster_distance)) {
            float3 caster = world_position - light_direction.xyz * caster_distance;
            float past = dot(focus_plane[cascade].xyz, caster) + focus_plane[cascade].w;
            lit = lerp(1.0, lit, saturate(past / focus_fade.x));
        }
    }
    return lit;
}

// The shadow cascade that covers a point: 0 to 3, or 4 beyond the shadow distance.
int CascadeAt(float3 world_position, out float view_depth) {
    view_depth = dot(world_position - camera_position.xyz, camera_forward.xyz);
    int cascade = 4;
    for (int i = 3; i >= 0; --i) {
        if (view_depth < cascade_far[i]) {
            cascade = i;
        }
    }
    return cascade;
}

// Part of the sun's light that reaches this point: 1 = fully lit, 0 = in shadow.
float SunVisibility(float3 world_position, float3 normal) {
    if (options.x < 0.5) {
        return 1.0;
    }
    float view_depth;
    int cascade = CascadeAt(world_position, view_depth);
    if (cascade == 4) {
        return 1.0;  // beyond the shadow distance
    }

    float lit = CascadeVisibility(cascade, world_position, normal);
    // Over the last tenth of a cascade's range, fade into the next (coarser) one, so that
    // no line shows on the ground where shadows change sharpness; the last cascade fades
    // into full light, so that the end of the shadow range is not a line either.
    float fade = saturate((view_depth - cascade_far[cascade] * 0.9) / (cascade_far[cascade] * 0.1));
    if (fade > 0.0) {
        lit = lerp(lit, cascade < 3 ? CascadeVisibility(cascade + 1, world_position, normal) : 1.0, fade);
    }
    return lit;
}

// Share of a spot light's light reaching a point past what its shadow image holds: 3 x 3
// comparisons one shadow pixel apart, the point moved off the surface along its normal by
// about a shadow pixel's size at that distance.
float SpotShadow(int tile, float3 world_position, float3 normal, float distance) {
    float4 position = mul(spot_shadow_matrices[tile], float4(world_position + normal * (distance * 0.003 + 0.01), 1.0));
    float3 shadow_position = position.xyz / position.w;
    const float texel = 1.0 / 2048.0;
    float lit = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            lit += spot_shadow_texture.SampleCmpLevelZero(spot_shadow_sampler, shadow_position.xy + float2(x, y) * texel, shadow_position.z);
        }
    }
    return lit / 9.0;
}

#endif  // POLIGON_SHADOWS_HLSLI
