// The ".cube" reader. Written here rather than taken from a library: the format is a short
// text one (a size line and size^3 lines of three numbers), and the libraries that read it
// are large (OpenColorIO) or not packaged with a known license.

#include "poligon/render/color_lut.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace poligon {

namespace {

// Three numbers from the rest of a line; false if there are not exactly three.
bool ReadThree(std::istringstream& words, glm::vec3& value) {
    std::string extra;
    return static_cast<bool>(words >> value.x >> value.y >> value.z) && !(words >> extra);
}

} // namespace

bool LoadCubeLut(const char* path, ColorLut& lut, std::string& error) {
    std::ifstream file(path);
    if (!file) {
        error = std::string("cannot open ") + path;
        return false;
    }
    ColorLut loaded;
    std::string line;
    int number = 0;
    const auto fail = [&](const std::string& what) {
        error = std::string(path) + ":" + std::to_string(number) + ": " + what;
        return false;
    };
    while (std::getline(file, line)) {
        ++number;
        std::istringstream words(line);
        std::string first;
        if (!(words >> first) || first[0] == '#') {
            continue;
        }
        if (first == "TITLE") {
            continue;
        }
        if (first == "LUT_1D_SIZE") {
            return fail("1D tables are not supported");
        }
        if (first == "LUT_3D_SIZE") {
            if (!(words >> loaded.size) || loaded.size < 2 || loaded.size > 256) {
                return fail("LUT_3D_SIZE must be 2 to 256");
            }
            loaded.values.reserve(static_cast<size_t>(loaded.size) * loaded.size * loaded.size);
            continue;
        }
        if (first == "DOMAIN_MIN" || first == "DOMAIN_MAX") {
            glm::vec3& domain = first == "DOMAIN_MIN" ? loaded.domain_min : loaded.domain_max;
            if (!ReadThree(words, domain)) {
                return fail(first + " needs three numbers");
            }
            continue;
        }
        // Anything else is a color: three numbers.
        std::istringstream numbers(line);
        glm::vec3 color;
        if (!ReadThree(numbers, color)) {
            return fail("\"" + line + "\" is not a keyword or three numbers");
        }
        if (loaded.size == 0) {
            return fail("a color before LUT_3D_SIZE");
        }
        loaded.values.push_back(color);
    }
    const size_t expected = static_cast<size_t>(loaded.size) * loaded.size * loaded.size;
    if (loaded.size == 0) {
        error = std::string(path) + ": no LUT_3D_SIZE";
        return false;
    }
    if (loaded.values.size() != expected) {
        error = std::string(path) + ": " + std::to_string(loaded.values.size()) + " colors, LUT_3D_SIZE " +
                std::to_string(loaded.size) + " needs " + std::to_string(expected);
        return false;
    }
    if (glm::any(glm::lessThanEqual(loaded.domain_max, loaded.domain_min))) {
        error = std::string(path) + ": DOMAIN_MAX must be above DOMAIN_MIN";
        return false;
    }
    lut = std::move(loaded);
    return true;
}

ColorLut MakeIdentityLut(int size) {
    ColorLut lut;
    lut.size = size;
    lut.values.reserve(static_cast<size_t>(size) * size * size);
    const float step = 1.0f / static_cast<float>(size - 1);
    for (int b = 0; b < size; ++b) {
        for (int g = 0; g < size; ++g) {
            for (int r = 0; r < size; ++r) {
                lut.values.emplace_back(r * step, g * step, b * step);
            }
        }
    }
    return lut;
}

} // namespace poligon
