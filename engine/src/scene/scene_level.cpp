#include "poligon/scene/scene_level.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "poligon/world/level_land.h"

namespace poligon {

bool ParseSceneLevel(const std::string& text, Scene& scene, Level& level, std::string& error,
                     const std::vector<std::string>& other_line_prefixes, std::vector<std::string>* left_out) {
    std::string rest;
    std::vector<std::pair<int, std::string>> blocks;
    SplitEntityBlocks(text, rest, blocks);
    if (!ParseLevel(rest, level, error, other_line_prefixes)) {
        return false;
    }
    return scene.LoadEntities(blocks, error, nullptr, left_out);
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
    std::error_code ec;
    level.folder = std::filesystem::absolute(path, ec).lexically_normal().parent_path().string();
    scene.PrintProblems();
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

namespace {

// A line of a level that says something, with the comments and blank lines before it.
struct LevelLine {
    std::string key;
    std::string text;
    std::vector<std::string> before;
};

// The lines with a key each: what the line is, whatever its value, unique in the file (a key met
// again gets a number).
std::vector<LevelLine> ReadLevelLines(const std::string& text, std::vector<std::string>& after) {
    std::vector<LevelLine> lines;
    std::map<std::string, int> met;
    std::vector<std::string> entities;  // the keys of the blocks the line is in
    std::string land_block;             // of the plant rule or ground layer the line belongs to
    const auto unique = [&met](const std::string& key) { return key + "#" + std::to_string(met[key]++); };
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream words(line);
        std::string first;
        std::string second;
        words >> first >> second;
        if (first.empty() || first[0] == '#') {
            after.push_back(line);
            continue;
        }
        LevelLine read;
        read.text = line;
        read.before.swap(after);
        const std::string inside = entities.empty() ? std::string() : entities.back() + "/";
        if (first == "entity" || (first == "child" && !entities.empty())) {
            read.key = unique(inside + first + " " + second);
            entities.push_back(read.key);
        } else if (!entities.empty()) {
            read.key = unique(inside + first + (first.rfind("without_", 0) == 0 ? " " + second : std::string()));
            if (first == "end") {
                entities.pop_back();
            }
        } else if (first == "plant" || first == "cover" || first == "ground") {
            read.key = unique(first + " " + second);
            land_block = read.key;
        } else {
            const std::vector<std::string>& land = GetLevelLandWords();
            const bool of_block = !land_block.empty() && std::find(land.begin(), land.end(), first) != land.end();
            read.key = unique(of_block ? land_block + "/" + first : first == "object" ? first + " " + second : first);
        }
        lines.push_back(std::move(read));
    }
    return lines;
}

bool IsComment(const std::string& line) {
    return line.find_first_not_of(" \t") != std::string::npos;
}

} // namespace

std::string KeepLevelComments(const std::string& old_text, const std::string& new_text) {
    std::vector<std::string> old_after;
    std::vector<std::string> new_after;
    const std::vector<LevelLine> old_lines = ReadLevelLines(old_text, old_after);
    const std::vector<LevelLine> new_lines = ReadLevelLines(new_text, new_after);
    if (old_lines.empty()) {
        return new_text;
    }
    std::set<std::string> new_keys;
    for (const LevelLine& line : new_lines) {
        new_keys.insert(line.key);
    }
    // What stands before each line that is still there; the comments of lines that are gone go on.
    std::map<std::string, std::vector<std::string>> before;
    std::vector<std::string> carried;
    for (const LevelLine& line : old_lines) {
        if (new_keys.count(line.key) == 0) {
            for (const std::string& text : line.before) {
                if (IsComment(text)) {
                    carried.push_back(text);
                }
            }
            continue;
        }
        std::vector<std::string>& kept = before[line.key];
        kept.swap(carried);
        kept.insert(kept.end(), line.before.begin(), line.before.end());
    }
    carried.insert(carried.end(), old_after.begin(), old_after.end());

    std::string text;
    for (const LevelLine& line : new_lines) {
        const auto found = before.find(line.key);
        if (found != before.end()) {
            for (const std::string& kept : found->second) {
                text += kept + "\n";
            }
        } else {
            for (const std::string& made : line.before) {
                text += IsComment(made) ? std::string() : made + "\n";
            }
        }
        text += line.text + "\n";
    }
    for (const std::string& kept : carried) {
        text += kept + "\n";
    }
    return text;
}

} // namespace poligon
