#include "poligon/render/impostor.h"

#include <fstream>
#include <utility>

namespace poligon {

namespace {

// NAME.impostor -> NAME_color.png (or _normal.png).
std::string PicturePath(const char* path, const char* suffix) {
    std::string base = path;
    const size_t dot = base.find_last_of('.');
    const size_t slash = base.find_last_of("/\\");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        base.resize(dot);
    }
    return base + suffix;
}

} // namespace

bool SaveImpostor(const char* path, const Impostor& impostor) {
    std::ofstream file(path);
    if (!file) {
        return false;
    }
    file.precision(9);
    const bool has_custom = impostor.custom.width != 0;
    file << "poligon-impostor 4\nframes_per_side " << impostor.frames_per_side << "\ncenter " << impostor.center.x << ' '
         << impostor.center.y << ' ' << impostor.center.z << "\nradius " << impostor.radius << "\ncustom " << (has_custom ? 1 : 0)
         << '\n';
    file.close();
    return !file.fail() && SaveImageToPng(PicturePath(path, "_color.png").c_str(), impostor.color) &&
           SaveImageToPng(PicturePath(path, "_normal.png").c_str(), impostor.normal) &&
           (!has_custom || SaveImageToPng(PicturePath(path, "_custom.png").c_str(), impostor.custom));
}

bool LoadImpostor(const char* path, Impostor& impostor, std::string& error) {
    std::ifstream file(path);
    if (!file) {
        error = std::string("cannot open ") + path;
        return false;
    }
    std::string word;
    int version = 0;
    Impostor loaded;
    if (!(file >> word >> version) || word != "poligon-impostor" || version < 1 || version > 4) {
        error = std::string(path) + " is not a version 1 to 4 impostor file";
        return false;
    }
    if (!(file >> word >> loaded.frames_per_side) || word != "frames_per_side" ||
        !(file >> word >> loaded.center.x >> loaded.center.y >> loaded.center.z) || word != "center" ||
        !(file >> word >> loaded.radius) || word != "radius") {
        error = std::string(path) + ": expected the lines frames_per_side, center and radius";
        return false;
    }
    int has_custom = 0;
    if (version >= 3 && (!(file >> word >> has_custom) || word != "custom")) {
        error = std::string(path) + ": expected the line custom";
        return false;
    }
    if (loaded.frames_per_side < 2 || loaded.radius <= 0.0f) {
        error = std::string(path) + ": frames_per_side must be at least 2 and radius above 0";
        return false;
    }
    if (!LoadImageFromFile(PicturePath(path, "_color.png").c_str(), loaded.color, error) ||
        !LoadImageFromFile(PicturePath(path, "_normal.png").c_str(), loaded.normal, error)) {
        return false;
    }
    if (has_custom != 0 && !LoadImageFromFile(PicturePath(path, "_custom.png").c_str(), loaded.custom, error)) {
        return false;
    }
    if (loaded.color.width != loaded.normal.width || loaded.color.height != loaded.normal.height ||
        loaded.color.width != loaded.color.height ||
        (has_custom != 0 && (loaded.custom.width != loaded.color.width || loaded.custom.height != loaded.color.height))) {
        error = std::string(path) + ": the color, normal and custom pictures must be square and of the same size";
        return false;
    }
    if (version == 3 && has_custom != 0) {
        // Version 3's third picture had four of the material's values; the last two are now the
        // share of the pixel the material's own parts made and translucent: all and yes, as
        // such an impostor was drawn.
        for (size_t i = 0; i < loaded.custom.pixels.size(); i += 4) {
            loaded.custom.pixels[i + 2] = 255;
            loaded.custom.pixels[i + 3] = 255;
        }
    }
    if (version == 1) {
        // The normal picture's alpha was coverage: no occlusion (1) everywhere.
        for (size_t i = 3; i < loaded.normal.pixels.size(); i += 4) {
            loaded.normal.pixels[i] = 255;
        }
    }
    impostor = std::move(loaded);
    return true;
}

} // namespace poligon
