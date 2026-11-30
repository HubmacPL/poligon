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
// `left_out`: see Scene::LoadEntities.
bool ParseSceneLevel(const std::string& text, Scene& scene, Level& level, std::string& error,
                     const std::vector<std::string>& other_line_prefixes = {},
                     std::vector<std::string>* left_out = nullptr);
// Writes the level (SaveLevel) and after it the blocks of the scene's entities.
bool SaveSceneLevel(const char* path, const Scene& scene, const Level& level);
// The text SaveSceneLevel writes.
std::string WriteSceneLevel(const Scene& scene, const Level& level);

// The level `new_text` (from WriteSceneLevel) with the comments and blank lines of `old_text`, the
// file it was made from: each stays before the line it stood before, found again by what the line is
// (the setting, the rule, the entity's member), not by where it is. When that line is gone, its
// comments go to the next line that is still there. Comments WriteSceneLevel itself writes are left out.
std::string KeepLevelComments(const std::string& old_text, const std::string& new_text);

} // namespace poligon
