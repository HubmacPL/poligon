// The terrain's look as functions (docs/en/shaders.md, Terrain path): the ground's direction from
// the height image, the ground layers mixed by the terrain's weight images, the bare color of
// steep slopes. A material on the terrain path (MATERIAL_PATH_TERRAIN) calls TerrainSurface for
// the engine's ground and changes it (wet ground, snow, a road painted by its own map), or
// SampleTerrainLayers for the parts. On the terrain path SurfaceInput::uv0 is the pixel's place
// on the height map in points. POLIGON_PATH_TERRAIN is defined in the terrain path's variants;
// in other variants (and in the vertex stage) these functions give a flat, white ground.
// Included by poligon/material.hlsli. Part of the engine's public HLSL library.
#ifndef POLIGON_TERRAIN_HLSLI
#define POLIGON_TERRAIN_HLSLI

#include "poligon_internal/terrain_bindings.hlsli"

// The ground at a pixel, before lighting.
struct TerrainLayers {
    float3 base_color;     // the layers' colors mixed, the steep color laid over, then the land's color picture (if any)
    float3 normal;         // the ground's direction with the layers' normal maps
    float3 ground_normal;  // the ground's direction from the heights alone
    float roughness;       // TerrainMaterial::roughness
    float steep;           // 0 to 1: how much of the steep color shows
    float far;             // 0 to 0.75: how much the far, larger reading of the layers took over
    float photo;           // 0 to 1: how much the picture of the land's color took over (0 without one; contract 1.3)
};

#if defined(POLIGON_PATH_TERRAIN) && !defined(POLIGON_STAGE_VERTEX)
float PoligonTerrainHash(float2 p) {
    return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}

// Smooth noise: random values at whole coordinates, blended in between.
float PoligonTerrainValueNoise(float2 p) {
    float2 cell = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(PoligonTerrainHash(cell), PoligonTerrainHash(cell + float2(1.0, 0.0)), f.x),
                lerp(PoligonTerrainHash(cell + float2(0.0, 1.0)), PoligonTerrainHash(cell + float2(1.0, 1.0)), f.x), f.y);
}

float PoligonTerrainHeightAt(float2 point_position) {
    return terrain_height_texture.SampleLevel(terrain_height_sampler,
                                              float3((point_position + 0.5) * terrain_map_heights.zw, poligon_terrain_page.x), 0.0) *
           poligon_terrain_page.y;
}

// Layers that may show at a pixel: up to eight (layer, weight) pairs, weight 0 = unused.
#define POLIGON_TERRAIN_CANDIDATES 8

// The layer index mode: the four map points around `weight_uv` each name four layers with
// weights. Equal layers are merged, the points weighed by distance (bilinearly), and the
// four strongest layers kept, their weights adding up to 1. Points are read without
// filtering: blending layer numbers would make up others.
void PoligonGatherIndexedLayers(float2 weight_uv, float weight_layer, int layer_count, out int found[POLIGON_TERRAIN_CANDIDATES],
                                out float amounts[POLIGON_TERRAIN_CANDIDATES]) {
    uint width;
    uint height;
    uint elements;
    terrain_low_weights.GetDimensions(width, height, elements);
    float2 texel = weight_uv * float2(width, height) - 0.5;
    float2 cell = floor(texel);
    float2 f = texel - cell;
    int2 last = int2(width, height) - 1;

    // Up to 16 different layers from four points of four.
    int merged_layers[16];
    float merged[16];
    [unroll] for (int m = 0; m < 16; ++m) {
        merged_layers[m] = -1;
        merged[m] = 0.0;
    }
    [unroll] for (int corner = 0; corner < 4; ++corner) {
        int2 offset = int2(corner & 1, corner >> 1);
        int2 at = clamp(int2(cell) + offset, int2(0, 0), last);
        float share = (offset.x == 1 ? f.x : 1.0 - f.x) * (offset.y == 1 ? f.y : 1.0 - f.y);
        float4 numbers = terrain_low_weights.Load(int4(at, (int)weight_layer, 0));
        float4 point_amounts = terrain_high_weights.Load(int4(at, (int)weight_layer, 0));
        point_amounts *= share / max(dot(point_amounts, float4(1.0, 1.0, 1.0, 1.0)), 0.0001);
        [unroll] for (int c = 0; c < 4; ++c) {
            int layer = (int)(numbers[c] * 255.0 + 0.5);
            float amount = point_amounts[c];
            if (amount > 0.0 && layer < layer_count) {
                // Into the slot already holding this layer, or else the first free one.
                bool placed = false;
                [unroll] for (int k = 0; k < corner * 4 + c + 1; ++k) {
                    if (!placed && (merged_layers[k] == layer || merged_layers[k] < 0)) {
                        merged_layers[k] = layer;
                        merged[k] += amount;
                        placed = true;
                    }
                }
            }
        }
    }

    // The four strongest.
    float total = 0.0;
    [unroll] for (int pick = 0; pick < POLIGON_TERRAIN_CANDIDATES; ++pick) {
        found[pick] = 0;
        amounts[pick] = 0.0;
        if (pick < 4) {
            float best = 0.0;
            int best_layer = -1;
            [unroll] for (int k = 0; k < 16; ++k) {
                if (merged[k] > best) {
                    best = merged[k];
                    best_layer = merged_layers[k];
                }
            }
            [unroll] for (int j = 0; j < 16; ++j) {
                merged[j] = merged_layers[j] == best_layer ? 0.0 : merged[j];
            }
            found[pick] = max(best_layer, 0);
            amounts[pick] = best;
            total += best;
        }
    }
    [unroll] for (int n = 0; n < 4; ++n) {
        amounts[n] /= max(total, 0.0001);
    }
}

struct PoligonTerrainLayer {
    float4 phases;
    float scale;
};

PoligonTerrainLayer PoligonLoadTerrainLayer(int layer) {
    uint start = ((uint)terrain_layers.x + (uint)layer) * 32u;
    PoligonTerrainLayer loaded;
    loaded.phases = asfloat(terrain_layer_data.Load4(start));
    loaded.scale = asfloat(terrain_layer_data.Load(start + 16u));
    return loaded;
}

// The picture of the land's color at a pixel, premultiplied by its coverage (alpha: 0 where it has none):
// the page's layer where the terrain has pages and it covers the pixel, else the background's tile.
struct PoligonTerrainColor {
    float3 color;
    float coverage;
};

PoligonTerrainColor PoligonSampleTerrainColor(float2 point_position, float2 world_xz, float2 place_dx, float2 place_dy) {
    PoligonTerrainColor result;
    result.color = float3(0.0, 0.0, 0.0);
    result.coverage = 0.0;
    float margin = terrain_color_background_more.y;
    float covered = terrain_color_background_more.z;
    // The page's layer (a layer of its own: no tile arithmetic).
    if (terrain_color_background_more.w > 0.5) {
        float2 uv = point_position * terrain_color_page.xy + terrain_color_page.zw;
        float2 per_meter = terrain_color_page.xy / terrain_map.z;
        float4 page = terrain_color_texture.SampleGrad(terrain_color_sampler, float3(uv, poligon_terrain_page.x), place_dx * per_meter, place_dy * per_meter);
        result.color = page.rgb;
        result.coverage = page.a;
    }
    if (result.coverage < 0.999) {
        // The background's tile: meters from the land's first point, its tile, the place in it.
        float2 land = world_xz + terrain_color_background.xy;
        float2 tile_position = land * terrain_color_background.z;
        float2 tile = clamp(floor(tile_position), float2(0.0, 0.0), float2(terrain_color_background.w, terrain_color_look.x) - 1.0);
        float tile_layer = terrain_color_background_more.x + tile.y * terrain_color_background.w + tile.x;
        float2 uv = (tile_position - tile) * covered + margin;
        float per_meter = terrain_color_background.z * covered;
        float4 background = terrain_color_texture.SampleGrad(terrain_color_sampler, float3(uv, tile_layer), place_dx * per_meter, place_dy * per_meter);
        // Outside the tiles: none.
        float inside = all(land >= 0.0) && all(tile_position < float2(terrain_color_background.w, terrain_color_look.x)) ? 1.0 : 0.0;
        result.color += background.rgb * (1.0 - result.coverage) * inside;
        result.coverage += background.a * (1.0 - result.coverage) * inside;
    }
    return result;
}

// The ground at the pixel of `input`. Up to 256 ground textures (layers, kept in two texture
// arrays) are mixed by two images stretched over the whole land (the weights of layers 0 to 7,
// or four layer numbers per point and their weights), with a plain color on slopes too steep
// for anything to grow. Where layers meet, the one whose texture is brighter there (stones,
// the tops of clumps) wins over a short distance ("height blending"), so a border looks like
// one material poking through another rather than a fade. The direction of the ground comes
// from the height image, per pixel, so it does not get coarser where distant patches have few
// vertices. Call it outside branches that differ from pixel to pixel (it takes derivatives).
TerrainLayers SampleTerrainLayers(SurfaceInput input) {
    float2 point_position = input.uv0;
    // The direction of the ground, from the heights one point to each side.
    float3 ground_normal = normalize(float3(PoligonTerrainHeightAt(point_position - float2(1.0, 0.0)) - PoligonTerrainHeightAt(point_position + float2(1.0, 0.0)),
                                            2.0 * terrain_map.z,
                                            PoligonTerrainHeightAt(point_position - float2(0.0, 1.0)) - PoligonTerrainHeightAt(point_position + float2(0.0, 1.0))));
    float2 place = input.world_position.xz;
    // Texture reads below happen inside branches that differ from pixel to pixel, so the
    // rate of change that picks the mipmap is worked out here, outside them.
    float2 place_dx = ddx(place);
    float2 place_dy = ddy(place);

    // Each texture is read twice: at its own size, and far_scale times larger. Far from the
    // camera the large reading takes over, which hides the repetition of the small one.
    float far_scale = terrain_layers.y;
    float distance_to_camera = length(camera_position.xyz - input.world_position);
    float far_share = saturate((distance_to_camera - 25.0) / 90.0) * 0.75;

    float2 weight_uv = point_position * terrain_weight_map.xy + terrain_weight_map.zw;
    // terrain_map_heights.x: 1 = every page has its own weights, 0 = one weight image for all.
    float weight_layer = terrain_map_heights.x > 0.5 ? poligon_terrain_page.x : 0.0;
    int layer_count = (int)terrain_steep.z;

    // The layers that may show here, found one of two ways (terrain_map_heights.y).
    int layer_numbers[POLIGON_TERRAIN_CANDIDATES];
    float weights[POLIGON_TERRAIN_CANDIDATES];
    if (terrain_map_heights.y > 0.5) {
        PoligonGatherIndexedLayers(weight_uv, weight_layer, layer_count, layer_numbers, weights);
    } else {
        float4 low = terrain_low_weights.SampleLevel(terrain_low_weight_sampler, float3(weight_uv, weight_layer), 0.0);
        float4 high = terrain_high_weights.SampleLevel(terrain_high_weight_sampler, float3(weight_uv, weight_layer), 0.0);
        float layer_weights[8] = {low.x, low.y, low.z, low.w, high.x, high.y, high.z, high.w};
        [unroll] for (int w = 0; w < POLIGON_TERRAIN_CANDIDATES; ++w) {
            layer_numbers[w] = w;
            weights[w] = w < layer_count ? layer_weights[w] : 0.0;
        }
    }

    // Their colors, and how high each stands (its weight plus how bright its texture is at
    // this spot).
    float3 colors[POLIGON_TERRAIN_CANDIDATES];
    float heights[POLIGON_TERRAIN_CANDIDATES];
    float highest = -1.0;
    [unroll] for (int i = 0; i < POLIGON_TERRAIN_CANDIDATES; ++i) {
        colors[i] = float3(1.0, 1.0, 1.0);
        heights[i] = -1.0;
        if (weights[i] > 0.004) {
            if (terrain_steep.w > 0.5) {
                int layer = layer_numbers[i];
                PoligonTerrainLayer data = PoligonLoadTerrainLayer(layer);
                float scale = data.scale;
                float2 uv = place * scale + data.phases.xy;
                float2 far_uv = place * scale / far_scale + data.phases.zw;
                float3 near_color = terrain_layer_colors.SampleGrad(terrain_layer_color_sampler, float3(uv, layer), place_dx * scale, place_dy * scale).rgb;
                float3 far_color = terrain_layer_colors.SampleGrad(terrain_layer_color_sampler, float3(far_uv, layer), place_dx * scale / far_scale,
                                                                   place_dy * scale / far_scale).rgb;
                colors[i] = lerp(near_color, far_color, far_share);
            }
            heights[i] = weights[i] + dot(colors[i], float3(0.3, 0.59, 0.11)) * 0.6;
            highest = max(highest, heights[i]);
        }
    }
    if (highest < 0.0) {
        // No weight anywhere (outside the weight image's layers): layer 0.
        layer_numbers[0] = 0;
        heights[0] = 1.0;
        highest = 1.0;
        if (terrain_steep.w > 0.5) {
            PoligonTerrainLayer first = PoligonLoadTerrainLayer(0);
            colors[0] = terrain_layer_colors.SampleGrad(terrain_layer_color_sampler, float3(place * first.scale + first.phases.xy, 0.0),
                                                        place_dx * first.scale, place_dy * first.scale).rgb;
        }
    }

    // Only layers within a short step of the highest one show, sharing by how far above
    // that step they stand.
    float3 base_color = float3(0.0, 0.0, 0.0);
    float3 detail = float3(0.0, 0.0, 0.0);
    float total = 0.0;
    [unroll] for (int j = 0; j < POLIGON_TERRAIN_CANDIDATES; ++j) {
        float share = max(heights[j] - (highest - 0.2), 0.0);
        if (share > 0.0) {
            base_color += colors[j] * share;
            if (terrain_steep.w > 0.5) {
                int layer = layer_numbers[j];
                PoligonTerrainLayer data = PoligonLoadTerrainLayer(layer);
                float scale = data.scale;
                float3 layer_normal = terrain_layer_normals.SampleGrad(terrain_layer_normal_sampler, float3(place * scale + data.phases.xy, layer),
                                                                       place_dx * scale, place_dy * scale).xyz;
                float2 normal_xy = layer_normal.xy * 2.0 - 1.0;  // z rebuilt: two-channel maps hold none
                detail += float3(normal_xy, sqrt(saturate(1.0 - dot(normal_xy, normal_xy)))) * share;
            }
            total += share;
        }
    }
    base_color /= max(total, 0.0001);
    detail = terrain_steep.w > 0.5 ? detail / max(total, 0.0001) : float3(0.0, 0.0, 1.0);

    // Steep slopes show bare earth, slightly mottled.
    // Not in the layer index mode, whose maps say what lies on steep ground too.
    float steep_share = terrain_map_heights.y > 0.5 ? 0.0 : saturate((terrain_steep.x - ground_normal.y) / max(terrain_steep.x - terrain_steep.y, 0.001));
    float mottle = 0.8 + 0.4 * PoligonTerrainValueNoise((place + terrain_shift.xy) * 0.7);
    base_color = lerp(base_color, terrain_steep_color.rgb * mottle, steep_share);

    // Fine relief from the normal maps. Texture u runs along world x, v along world z, and a
    // normal map's green points to the top of the image, which is -z here. The relief fades
    // with distance, where it would only flicker.
    float relief = (1.0 - steep_share * 0.6) * (1.0 - far_share);

    // The picture of the land's color (TerrainColorMap): far from the camera it is the ground's color; near,
    // the layers keep their detail (their color over their own average) and take its color, by the tint.
    float photo = 0.0;
    if (terrain_color_look.x > 0.5) {  // x: the background's tiles along z, 0 = no picture
        PoligonTerrainColor picture = PoligonSampleTerrainColor(point_position, input.world_position.xz, place_dx, place_dy);
        if (picture.coverage > 0.0) {
            float3 shown = picture.color / picture.coverage;
            // The layers' own average color: each shown layer's smallest mipmap, shared as they are.
            float3 average = float3(0.0, 0.0, 0.0);
            float average_total = 0.0;
            if (terrain_steep.w > 0.5) {
                [unroll] for (int k = 0; k < POLIGON_TERRAIN_CANDIDATES; ++k) {
                    float share = max(heights[k] - (highest - 0.2), 0.0);
                    if (share > 0.0) {
                        average += terrain_layer_colors.SampleLevel(terrain_layer_color_sampler, float3(0.5, 0.5, layer_numbers[k]), 16.0).rgb * share;
                        average_total += share;
                    }
                }
            }
            average = average_total > 0.0 ? average / average_total : base_color;
            average = lerp(average, terrain_steep_color.rgb, steep_share);
            float3 tinted = lerp(base_color, shown * base_color / max(average, float3(0.02, 0.02, 0.02)), terrain_color_look.w);
            float far_picture = smoothstep(terrain_color_look.y, terrain_color_look.z, distance_to_camera);
            float3 with_picture = lerp(tinted, shown, far_picture);
            photo = picture.coverage * far_picture;
            base_color = lerp(base_color, with_picture, picture.coverage);
            relief *= 1.0 - photo;
        }
    }

    TerrainLayers result;
    result.base_color = base_color;
    result.normal = normalize(ground_normal + float3(detail.x, 0.0, -detail.y) * relief);
    result.ground_normal = ground_normal;
    result.roughness = terrain_steep_color.a;
    result.steep = steep_share;
    result.far = far_share;
    result.photo = photo;
    return result;
}
#else
TerrainLayers SampleTerrainLayers(SurfaceInput input) {
    TerrainLayers result;
    result.base_color = float3(1.0, 1.0, 1.0);
    result.normal = float3(0.0, 1.0, 0.0);
    result.ground_normal = float3(0.0, 1.0, 0.0);
    result.roughness = 0.95;
    result.steep = 0.0;
    result.far = 0.0;
    result.photo = 0.0;
    return result;
}
#endif

// The engine's ground: the layers as a matte, non-metal surface, colored by the material's
// color (SurfaceInput::color). What the terrain path draws for a material without Surface.
MaterialSurface TerrainSurface(SurfaceInput input) {
    TerrainLayers ground = SampleTerrainLayers(input);
    MaterialSurface surface;
    surface.base_color = ground.base_color * input.color.rgb;
    surface.alpha = 1.0;
    surface.normal = ground.normal;
    surface.geometric_normal = ground.ground_normal;
    surface.metallic = 0.0;
    surface.roughness = ground.roughness;
    surface.occlusion = 1.0;
    surface.direct_occlusion = 1.0;
    surface.emission = float3(0.0, 0.0, 0.0);
    surface.translucent = false;
    surface.normal_variance = 0.0;
    surface.custom = (MaterialCustom)0;
    return surface;
}

#endif  // POLIGON_TERRAIN_HLSLI
