#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "poligon/core/math.h"
#include "poligon/render/renderer.h"

namespace poligon {

// The mesh of a road or path: a band of constant width that follows a curve over the land,
// for Renderer::DrawGroundStrip. Its heights only need to be near the drawn land; see
// GroundStripMaterial::height_tolerance. Docs: docs/en/rendering.md, Ground strips.

struct GroundStripSettings {
    float width = 4.0f;  // meters
    // Meters along the strip that one repeat of the texture covers.
    float texture_length = 5.0f;
    // The largest step along the curve; longer segments are cut, so that the band follows the land.
    float step = 2.0f;
    // Points across the band, 2 or more; more follow the land better on wide roads.
    int points_across = 3;
    // Where along the texture the first point lies, in meters: a curve cut into pieces
    // (one per patch of a streamed world) continues its texture from piece to piece.
    float start_distance = 0.0f;
};

// Gives the land's height at world x and z. Called on the caller's thread only.
using GroundHeight = std::function<float(double x, double z)>;

// Appends the band over `curve` (world x and z, at least 2 points; points that coincide are
// skipped) to `vertices` and `indices`, as positions relative to `origin`, facing up. The
// texture's u runs across the band from 0 to 1, its v along it. Returns the length of the curve,
// to give to the next piece's start_distance added to its own. Nothing is added for a curve
// with fewer than 2 separate points.
float MakeGroundStrip(const glm::dvec2* curve, int count, const GroundStripSettings& settings, const GroundHeight& height,
                      const glm::dvec3& origin, std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices);

} // namespace poligon
