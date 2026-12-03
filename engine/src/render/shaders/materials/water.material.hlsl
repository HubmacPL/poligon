// The engine's water (WaterMaterial in poligon/render/renderer.h): waves made by noise,
// refraction of the scene under it, reflections of what is on screen and of the sky, Fresnel's
// law and the sun's highlight, a soft shore. A material shader like a game's
// (docs/en/shaders.md, Water path); its surface is WaterSurface and its light DefaultWater of
// poligon/water.hlsli, which the water path draws for a material without Surface and Water.
#define MATERIAL_PATHS MATERIAL_PATH_WATER
#define MATERIAL_HAS_VERTEX

#include "poligon/material.hlsli"

// A river's ribbon (poligon/world/water.h, WaterPatchSource): its normal has y 0 and in x, z the way to its bank times
// -1 to 1 across, uv1.x its half width. Where it is narrower than about a pixel and a half it is widened to that, so a
// narrow river seen from high up neither shimmers nor breaks up; the water path's draw_engine.x is the meters a pixel
// spans per meter of distance. Lakes' meshes (normal up) stay as they are.
void Vertex(inout VertexState vertex, VertexContext context) {
#ifdef POLIGON_STAGE_VERTEX
    if (vertex.object_normal.y < 0.5) {
        float3 place = context.origin + context.axis_x * vertex.object_position.x + context.axis_y * vertex.object_position.y +
                       context.axis_z * vertex.object_position.z;
        float extra = max(0.0, 0.75 * length(place) * draw_engine.x - vertex.uv1.x);
        vertex.object_position.xz += vertex.object_normal.xz * extra;
        vertex.object_normal = float3(0.0, 1.0, 0.0);
    }
#endif
}
