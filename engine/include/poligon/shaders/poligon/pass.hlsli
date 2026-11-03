// The shader contract of a render pass (docs/en/shaders.md, Level 3). A pass shader defines its
// switches and structs, includes this file, declares its textures and writes its function:
//
//     #define PASS_KIND PASS_KIND_FULLSCREEN
//     #define PASS_HAS_PARAMETERS
//     struct PassParameters { float strength; };
//     static const PassParameters kPassDefaults = {0.5};
//     #include "poligon/pass.hlsli"
//     POLIGON_PASS_TEXTURE(Texture2D<float4>, scene_color)
//     struct PassOutput { float4 color : SV_Target0; };
//     PassOutput Pass(PassInput input) { ... }
//
// Kinds (PASS_KIND):
// - PASS_KIND_FULLSCREEN (the default): `PassOutput Pass(PassInput input)` for every pixel of
//   the pass's images. PassOutput is the shader's own struct of SV_Target0 to SV_Target3, one
//   per output RenderPassDesc::outputs names, in that order.
// - PASS_KIND_MESH: meshes with instances (RenderPassCall::mesh). `PassVaryings
//   PassVertex(PassVertexInput input)` places each vertex (PassVaryings is the shader's own
//   struct and holds `float4 position : SV_Position`), then `PassOutput Pass(PassVaryings input)`
//   colors it. With PASS_WRITES_DEPTH the pass tests and writes the scene's depth (only at
//   RenderPassPoint::AfterOpaque); otherwise, at the points before TAA, it is tested against it.
// - PASS_KIND_COMPUTE: `void PassCompute(uint3 id)` per thread (SV_DispatchThreadID), in groups
//   of PASS_THREADS_X x PASS_THREADS_Y x PASS_THREADS_Z (8 x 8 x 1 by default). It writes the
//   pass's own images declared with POLIGON_PASS_STORAGE_TEXTURE.
//
// Textures are named: a frame resource (scene_color, scene_depth, motion, ambient_occlusion),
// one of the pass's own images (RenderPassDesc::targets), the previous frame's content of one
// (NAME_history, for targets with history), or a texture the game sets on the call
// (RenderPassCall::SetTexture). Up to 16 sampled textures and 8 storage textures.
// Part of the engine's public HLSL library.
#ifndef POLIGON_PASS_HLSLI
#define POLIGON_PASS_HLSLI

#define POLIGON_SHADER_CONTRACT_VERSION_MAJOR 1
#define POLIGON_SHADER_CONTRACT_VERSION_MINOR 0

#define PASS_KIND_FULLSCREEN 1
#define PASS_KIND_MESH 2
#define PASS_KIND_COMPUTE 4
#ifndef PASS_KIND
#define PASS_KIND PASS_KIND_FULLSCREEN
#endif
#ifndef PASS_THREADS_X
#define PASS_THREADS_X 8
#endif
#ifndef PASS_THREADS_Y
#define PASS_THREADS_Y 8
#endif
#ifndef PASS_THREADS_Z
#define PASS_THREADS_Z 1
#endif

#ifndef PASS_HAS_PARAMETERS
struct PassParameters {
};
static const PassParameters kPassDefaults = (PassParameters)0;
#endif

#include "poligon_internal/pass_bindings.hlsli"
#include "poligon/color.hlsli"
#include "poligon/depth.hlsli"
#include "poligon/geometry.hlsli"
#include "poligon/noise.hlsli"

// A pixel of a full-screen pass.
struct PassInput {
    float4 position : SV_Position;  // xy: the pixel's center in the pass's image
    float2 uv : TEXCOORD0;          // (0, 0) top-left, (1, 1) bottom-right
    float2 ndc : TEXCOORD1;         // (-1, -1) bottom-left, (1, 1) top-right
};

// A vertex of a mesh pass.
struct PassVertexInput {
    float3 position;     // the mesh's own coordinates
    float3 normal;
    float2 uv0;
    float2 uv1;
    float4x4 transform;  // the instance's: to world coordinates relative to the camera (mul(transform, p))
    uint instance;       // the instance's index in the call
};

// The frame as a pass sees it. Matrices take positions relative to the camera (the camera at
// 0); `jittered` ones are what the scene was drawn with before TAA (the points from
// AfterOpaque to AfterBlend draw with them, so TAA smooths what they draw).
float4x4 PassViewProjection() { return pass_view_projection; }          // jittered before TAA, plain after
float4x4 PassInverseViewProjection() { return pass_inverse_view_projection; }
float4x4 PassUnjitteredViewProjection() { return pass_unjittered_view_projection; }
// The previous frame's unjittered view-projection, for positions relative to this frame's camera:
// where a still point was a frame ago (reprojection of a history).
float4x4 PassPreviousViewProjection() { return pass_previous_view_projection; }
// For ViewDistance and ViewPosition (poligon/depth.hlsli) with scene_depth.
float4 PassProjectionInfo() { return pass_projection_info; }
// The camera's position in the world, in floats.
float3 PassCameraPosition() { return pass_camera.xyz; }
// Environment::wind_time: the game's own time, seconds.
float PassTime() { return pass_camera.w; }
// The size of this pass's images (a target's own size where its scale is not 1: the first
// output's), of the scene as drawn (render_scale), and of the output, in pixels.
float2 PassSize() { return pass_sizes.xy; }
float2 PassSceneSize() { return pass_sizes.zw; }
float2 PassOutputSize() { return pass_output.xy; }
// This frame's TAA jitter in drawn pixels (0 without TAA), and whether TAA is on.
float2 PassJitter() { return pass_output.zw; }
bool PassTemporalAa() { return pass_sun_color.a > 0.5; }
// The frame's number for this view (counts up by one per frame).
uint PassFrameIndex() { return (uint)pass_sun_direction.w; }
// Whether the targets' histories hold the previous frame (false on the first frame and after a
// resize or a camera cut, when they are zero).
bool PassHasHistory() { return pass_flags.x > 0.5; }
// The sun: the direction its light travels, and its color.
float3 PassSunDirection() { return pass_sun_direction.xyz; }
float3 PassSunColor() { return pass_sun_color.rgb; }

#endif  // POLIGON_PASS_HLSLI
