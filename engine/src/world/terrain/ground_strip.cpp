#include "poligon/world/ground_strip.h"

#include <algorithm>
#include <cmath>

#include "poligon/core/fatal_error.h"

namespace poligon {

namespace {

struct RibPoint {
    glm::dvec2 place;
    glm::dvec2 side;  // from the middle to the band's right edge, for a half width of 1
    double distance = 0.0;
};

glm::dvec2 ToRight(const glm::dvec2& direction) {
    return {-direction.y, direction.x};
}

} // namespace

float MakeGroundStrip(const glm::dvec2* curve, int count, const GroundStripSettings& settings, const GroundHeight& height,
                      const glm::dvec3& origin, std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices) {
    if (settings.width <= 0.0f || settings.texture_length <= 0.0f || settings.step <= 0.0f || settings.points_across < 2) {
        FatalError("MakeGroundStrip: width, texture length and step must be above zero, with 2 or more points across");
    }
    std::vector<glm::dvec2> places;
    for (int i = 0; i < count; ++i) {
        if (places.empty() || glm::distance(places.back(), curve[i]) > 1e-6) {
            places.push_back(curve[i]);
        }
    }
    if (places.size() < 2) {
        return 0.0f;
    }

    // Ribs across the band. Where the curve bends, a rib lies along the mean of the two
    // directions and grows so that the band keeps its width, up to twice at a sharp bend.
    std::vector<RibPoint> ribs;
    double walked = 0.0;
    for (size_t i = 0; i + 1 < places.size(); ++i) {
        const glm::dvec2 from = places[i];
        const glm::dvec2 to = places[i + 1];
        const double length = glm::distance(from, to);
        const glm::dvec2 direction = (to - from) / length;
        const glm::dvec2 before = i > 0 ? glm::normalize(from - places[i - 1]) : direction;
        const glm::dvec2 mean = before + direction;
        glm::dvec2 side = ToRight(direction);
        if (glm::dot(mean, mean) > 1e-9) {
            const glm::dvec2 bent = ToRight(glm::normalize(mean));
            side = bent / std::max(glm::dot(bent, ToRight(direction)), 0.5);
        }
        const int steps = std::max(static_cast<int>(std::ceil(length / static_cast<double>(settings.step))), 1);
        for (int step = 0; step < steps; ++step) {
            const double share = static_cast<double>(step) / steps;
            ribs.push_back({from + (to - from) * share, step == 0 ? side : ToRight(direction), walked + length * share});
        }
        walked += length;
    }
    ribs.push_back({places.back(), ToRight(glm::normalize(places.back() - places[places.size() - 2])), walked});

    const std::uint32_t first = static_cast<std::uint32_t>(vertices.size());
    const int across = settings.points_across;
    const double half_width = static_cast<double>(settings.width) * 0.5;
    const double reach = 1.0;  // meters to each side for the land's slope
    for (const RibPoint& rib : ribs) {
        for (int i = 0; i < across; ++i) {
            const double share = static_cast<double>(i) / (across - 1);
            const glm::dvec2 place = rib.place + rib.side * (share * 2.0 - 1.0) * half_width;
            const float y = height(place.x, place.y);
            const float slope_x = height(place.x + reach, place.y) - height(place.x - reach, place.y);
            const float slope_z = height(place.x, place.y + reach) - height(place.x, place.y - reach);
            MeshVertex vertex{};
            vertex.position = glm::vec3(glm::dvec3(place.x, static_cast<double>(y), place.y) - origin);
            vertex.normal = glm::normalize(glm::vec3(-slope_x, static_cast<float>(reach * 2.0), -slope_z));
            vertex.uv = glm::vec2(static_cast<float>(share),
                                  (settings.start_distance + static_cast<float>(rib.distance)) / settings.texture_length);
            vertex.uv1 = vertex.uv;
            vertices.push_back(vertex);
        }
    }
    const std::uint32_t row = static_cast<std::uint32_t>(across);
    for (std::uint32_t rib = 0; rib + 1 < ribs.size(); ++rib) {
        for (std::uint32_t i = 0; i + 1 < row; ++i) {
            const std::uint32_t a = first + rib * row + i;
            const std::uint32_t b = a + 1;
            const std::uint32_t c = a + row;
            const std::uint32_t d = c + 1;
            // Counter-clockwise seen from above: forward is `rib`, right is `i`.
            indices.insert(indices.end(), {a, b, c, b, d, c});
        }
    }
    return static_cast<float>(walked);
}

} // namespace poligon
