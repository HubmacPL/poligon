#include "poligon/scene/scene_level.h"

#include <fstream>
#include <sstream>

namespace poligon {

bool ParseSceneLevel(const std::string& text, Scene& scene, Level& level, std::string& error,
                     const std::vector<std::string>& other_line_prefixes) {
    std::string rest;
    std::vector<std::pair<int, std::string>> blocks;
    SplitEntityBlocks(text, rest, blocks);
    if (!ParseLevel(rest, level, error, other_line_prefixes)) {
        return false;
    }
    return scene.LoadEntities(blocks, error);
}

bool LoadSceneLevel(const char* path, Scene& scene, Level& level, std::string& error,
                    const std::vector<std::string>& other_line_prefixes) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = std::string("cannot open ") + path;
        return false;
    }
    std::ostringstream stream;
    stream << file.rdbuf();
    if (!ParseSceneLevel(stream.str(), scene, level, error, other_line_prefixes)) {
        error = std::string(path) + ": " + error;
        return false;
    }
    return true;
}

std::string WriteSceneLevel(const Scene& scene, const Level& level) {
    std::string text = WriteLevel(level);
    const std::string entities = scene.SaveEntities();
    if (!entities.empty()) {
        text += "\n# Entities (poligon/scene/scene.h)\n\n" + entities;
    }
    return text;
}

bool SaveSceneLevel(const char* path, const Scene& scene, const Level& level) {
    std::ofstream file(path, std::ios::binary);
    file << WriteSceneLevel(scene, level);
    return static_cast<bool>(file);
}

} // namespace poligon
