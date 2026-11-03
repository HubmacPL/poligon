// A material shader for tests/render/material_shader_test.cpp that reads the extra vertex stream
// (MeshVertexExtra): its color is the stream's color (times the material's) plus data0's x in
// blue, so a test can see both values arrive per vertex.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_VARYINGS
#define MATERIAL_VERTEX_EXTRA

struct MaterialVaryings {
    float data;
};

#include "poligon/material.hlsli"

void Vertex(inout VertexState vertex, VertexContext context) {
    vertex.varyings.data = vertex.extra0.x;
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    surface.base_color = input.color.rgb + float3(0.0, 0.0, input.varyings.data);
    return surface;
}
