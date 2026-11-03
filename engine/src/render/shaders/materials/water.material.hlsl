// The engine's water (WaterMaterial in poligon/render/renderer.h): waves made by noise,
// refraction of the scene under it, reflections of what is on screen and of the sky, Fresnel's
// law and the sun's highlight, a soft shore. A material shader like a game's
// (docs/en/shaders.md, Water path); its surface is WaterSurface and its light DefaultWater of
// poligon/water.hlsli, which the water path draws for a material without Surface and Water.
#define MATERIAL_PATHS MATERIAL_PATH_WATER

#include "poligon/material.hlsli"
