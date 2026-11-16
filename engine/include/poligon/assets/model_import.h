#pragma once

#include <string>
#include <vector>

#include "poligon/assets/model.h"

namespace poligon {

// Reading model files with Assimp: any of the forty-odd formats it knows. Part of the
// tool-side library poligon_assets_cook (linked by poligon_engine): the cooker, the viewer
// and tools read files; a game loads cooked models (poligon/assets/assets.h).
// Returns false and fills `error` if the file is missing, not a known model format, or holds no triangles.
// load_textures = false skips reading and decoding the images, which is most of the loading
// time; for files of which only the meshes are wanted (simpler levels of detail that share
// the textures of the full model). Materials then have no textures.
bool LoadModelFromFile(const char* path, Model& model, std::string& error, bool load_textures = true);

// More choices for reading a file.
struct ModelImportOptions {
    bool load_textures = true;  // as above
    // Nodes of the file to make joints of the skeleton too (with the nodes above them), though
    // no vertex follows them here: the joints that simpler levels of the same model follow, so
    // that the full model's skeleton has every joint of every level (the cooker passes them).
    // A name the file has no node of is left out. The asset list's "keep_joint NAME" lines come
    // here too: joints no vertex follows that a game needs (a camera at the eyes, the point a
    // weapon hangs on), which clips move.
    std::vector<std::string> extra_joints;
    // Every node a skin names as a joint (whether or not a vertex follows it) and every node a
    // clip moves (the asset list's "keep_joint *").
    bool keep_all_joints = false;
};
bool LoadModelFromFile(const char* path, Model& model, std::string& error, const ModelImportOptions& options);

} // namespace poligon
