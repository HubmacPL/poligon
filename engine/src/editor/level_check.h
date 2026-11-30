#pragma once

#include <set>
#include <string>
#include <vector>

#include "poligon/editor/editor.h"

namespace poligon {

// One thing that looks wrong with a level.
struct LevelProblem {
    bool is_error = true;  // false: a warning, may be meant
    std::string kind;      // "missing_asset", "underground", "overlap", "bad_value", "setup"
    std::string where;     // an entity's path, "object 3", "level"
    std::string text;
};

// What there is to check against. A null set: not known, so not checked.
struct LevelCheckContext {
    const std::set<std::string>* models = nullptr;
    const std::set<std::string>* sounds = nullptr;
    const std::set<std::string>* prefabs = nullptr;
    const std::set<std::string>* materials = nullptr;
    const std::set<std::string>* ground_textures = nullptr;
    const LevelLand* land = nullptr;
};

// Assets that are not there, entities and bodies under the ground, bodies that begin inside one another,
// values that cannot be meant, and what a scene needs to be played.
std::vector<LevelProblem> CheckLevel(EditorDocument& document, const LevelCheckContext& context);

} // namespace poligon
