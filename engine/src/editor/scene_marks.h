#pragma once

#include <string>
#include <vector>

#include "poligon/core/color.h"
#include "poligon/core/image.h"
#include "poligon/editor/editor.h"
#include "poligon/render/renderer.h"

namespace poligon {

// What the editor draws over the scene to show what has no picture of its own: colliders, lights,
// cameras, names. Worked out as lines and texts on the picture, so that the window and a picture for an
// agent show the same.

struct MarkSettings {
    bool colliders = false;
    bool lights = false;
    bool cameras = false;
    bool labels = false;
    bool paths = false;    // Path and Trigger
    bool navmesh = false;  // near the camera
    // Only the selected entities' (all otherwise).
    bool selected_only = false;
};

struct MarkLine {
    glm::vec2 a{0.0f};  // pixels, (0, 0) top-left
    glm::vec2 b{0.0f};
    Color color;
};

struct MarkText {
    glm::vec2 position{0.0f};  // top-left corner
    std::string text;
    std::string entity;  // its path
    // The entity's box on the picture, in pixels.
    glm::vec2 low{0.0f};
    glm::vec2 high{0.0f};
    float distance = 0.0f;
};

struct Marks {
    std::vector<MarkLine> lines;
    std::vector<MarkText> texts;
};

Marks MakeMarks(EditorDocument& document, const Camera& camera, int width, int height, const MarkSettings& settings);

// Where a point is on a picture; false behind the camera.
bool ProjectToPicture(const Camera& camera, int width, int height, const glm::dvec3& point, glm::vec2& pixel);

// Draws the lines into a picture.
void DrawMarkLines(const Marks& marks, Image& picture);

} // namespace poligon
