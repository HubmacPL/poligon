#pragma once

#include <string>
#include <vector>

#include "poligon/core/math.h"

namespace poligon {

// A 3D color lookup table (LUT): a cube of size x size x size colors that maps each color to
// a new one, as color grading tools (DaVinci Resolve, Photoshop, ...) export them. The
// renderer applies one after the tone curve (PostSettings::lut, Renderer::CreateColorLut).
// Input and output are sRGB-encoded values (what image tools show), from domain_min to
// domain_max on input.
struct ColorLut {
    int size = 0;
    // size^3 colors, red changing fastest, then green, then blue (the .cube order).
    std::vector<glm::vec3> values;
    glm::vec3 domain_min{0.0f};
    glm::vec3 domain_max{1.0f};
};

// Reads an Adobe / Resolve ".cube" file with a 3D table (LUT_3D_SIZE 2 to 256; TITLE,
// DOMAIN_MIN, DOMAIN_MAX and comments allowed; 1D tables are not supported). Returns false
// and fills `error` (naming the line) if the file cannot be read or is not such a table.
bool LoadCubeLut(const char* path, ColorLut& lut, std::string& error);

// The table that changes nothing, of the given size.
ColorLut MakeIdentityLut(int size);

} // namespace poligon
