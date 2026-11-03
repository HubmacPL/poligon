// The engine's terrain (TerrainMaterial in poligon/render/renderer.h): ground layers mixed by the
// terrain's weight images, bare earth on steep slopes, lit by the engine's own Light and Ambient.
// A material shader like a game's (docs/en/shaders.md, Terrain path); its ground is
// TerrainSurface of poligon/terrain.hlsli, which the terrain path draws for a material without
// Surface.
#define MATERIAL_PATHS MATERIAL_PATH_TERRAIN

#include "poligon/material.hlsli"
