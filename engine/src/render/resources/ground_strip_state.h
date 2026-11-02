#pragma once

// Ground strips recorded this frame (Renderer::DrawGroundStrip) and what draws them:
// resources/ground_strips.cpp records and makes the pipeline, passes/ground_strip_pass.cpp
// draws them onto the scene.

#include <cstdint>
#include <vector>

#include "poligon/core/math.h"
#include "poligon/render/ground_strip.h"

struct SDL_GPUGraphicsPipeline;

namespace poligon {
namespace render_internal {

struct GroundStripCommand {
    std::uint32_t mesh_id = 0;
    glm::mat4 transform;  // relative to the camera
    GroundStripMaterial material;
};

struct GroundStripUniforms {
    glm::mat4 inverse_view_projection;
    glm::vec4 screen;   // xy: drawn size in pixels, z: tolerance, w: tolerance per meter
    glm::vec4 color;    // linear color and alpha
    glm::vec4 surface;  // x: metallic, y: roughness, z: cosine of the largest angle
};

struct GroundStripState {
    std::vector<GroundStripCommand> commands;
    SDL_GPUGraphicsPipeline* pipeline = nullptr;
};

} // namespace render_internal
} // namespace poligon
