// Six textures on the terrain path, which has five: the build must stop and say so.
#define MATERIAL_PATHS MATERIAL_PATH_TERRAIN
#define MATERIAL_HAS_SURFACE

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, a)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, b)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, c)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, d)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, e)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, f)

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = TerrainSurface(input);
    surface.base_color *= a.Sample(a_sampler, input.uv0).rgb * b.Sample(b_sampler, input.uv0).rgb *
                          c.Sample(c_sampler, input.uv0).rgb * d.Sample(d_sampler, input.uv0).rgb *
                          e.Sample(e_sampler, input.uv0).rgb * f.Sample(f_sampler, input.uv0).rgb;
    return surface;
}
