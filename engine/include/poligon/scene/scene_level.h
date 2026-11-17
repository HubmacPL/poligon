#pragma once

#include <string>
#include <vector>

#include "poligon/scene/scene.h"
#include "poligon/world/level.h"

namespace poligon {

// A level file with entity blocks (Scene, "Levels and prefabs (text)"): the level's own lines
// are read by ParseLevel (poligon/world/level.h) into `level`, the blocks become the scene's
// entities. `other_line_prefixes` as for LoadLevel (plant rules, ground layers).
//
//     poligon-level 1
//     render_settings look.txt
//     object rocks/boulder 3540 5120 30 1.5
//
//     entity crate
//     Transform.position 0 3 0
//     ModelRenderer.model props/crate
//     RigidBody.kind Dynamic
//     Collider
//     end
bool LoadSceneLevel(const char* path, Scene& scene, Level& level, std::string& error,
                    const std::vector<std::string>& other_line_prefixes = {});
bool ParseSceneLevel(const std::string& text, Scene& scene, Level& level, std::string& error,
                     const std::vector<std::string>& other_line_prefixes = {});
// Writes the level (SaveLevel) and after it the blocks of the scene's entities.
bool SaveSceneLevel(const char* path, const Scene& scene, const Level& level);
// The text SaveSceneLevel writes.
std::string WriteSceneLevel(const Scene& scene, const Level& level);

} // namespace poligon
