// The frame: the camera, the sun, time and wind, as values a material or pass reads through
// these functions. Including it declares the frame's resources (private, see
// engine/src/render/shaders/internal/poligon_internal/frame_resources.hlsli).
// Part of the engine's public HLSL library (docs/en/shaders.md, Level 2).
#ifndef POLIGON_FRAME_HLSLI
#define POLIGON_FRAME_HLSLI

#include "poligon_internal/frame_resources.hlsli"

// Where the camera is: lit surfaces are drawn relative to it, so in the scene this is 0.
float3 FrameCameraPosition() { return camera_position.xyz; }
float3 FrameCameraForward() { return camera_forward.xyz; }
// The direction the sun's light travels, and its color (linear, may exceed 1).
float3 FrameSunDirection() { return light_direction.xyz; }
float3 FrameSunColor() { return light_color.rgb; }
// The color of the sun's highlights (DirectionalLight::specular_color; FrameSunColor without one).
float3 FrameSunSpecularColor() { return light_specular.rgb; }

#endif  // POLIGON_FRAME_HLSLI
