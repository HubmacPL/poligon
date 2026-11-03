// A game's ground for material_terrain_water_test: the engine's terrain tinted by a parameter and
// darkened by a texture laid over the height map, lifted by Vertex. Built for the terrain path and
// the mesh path, where TerrainSurface gives a white ground.
#define MATERIAL_PATHS (MATERIAL_PATH_TERRAIN | MATERIAL_PATH_MESH)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_PARAMETERS

struct MaterialParameters {
    float3 tint;
    float lift;          // meters the ground is raised by
    float map_points;    // the height map's points along x (marks span them)
};
static const MaterialParameters kMaterialDefaults = {float3(1.0, 1.0, 1.0), 0.0, 1.0};

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, marks)

void Vertex(inout VertexState vertex, VertexContext context) {
    vertex.world_offset.y += material.lift;
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = TerrainSurface(input);
    float2 marks_uv = input.uv0 / max(material.map_points - 1.0, 1.0);
#ifndef POLIGON_PATH_TERRAIN
    marks_uv = input.uv0;
#endif
    surface.base_color *= material.tint * marks.Sample(marks_sampler, marks_uv).rgb;
    return surface;
}
