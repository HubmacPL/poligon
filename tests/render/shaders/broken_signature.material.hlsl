// Does not compile, on purpose: Surface takes a second argument the contract does not have.
// tests/render/CMakeLists.txt checks that the message names this file and line 6 as well as
// the contract.
#define MATERIAL_HAS_SURFACE
#include "poligon/material.hlsli"
MaterialSurface Surface(SurfaceInput input, float extra) {
    MaterialSurface surface = DefaultSurface(input);
    surface.roughness = extra;
    return surface;
}
