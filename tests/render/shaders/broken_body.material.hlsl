// Does not compile, on purpose: tests/render/CMakeLists.txt checks that poligon_shader_tool
// names this file and line 9 (an undeclared name in Surface).
#define MATERIAL_HAS_SURFACE
#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    surface.roughness = 0.5;
    surface.alpha = no_such_value;
    return surface;
}
