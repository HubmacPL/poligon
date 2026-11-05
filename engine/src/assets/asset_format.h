#pragma once

// Private to the asset libraries: the format of cooked files, which the cooker
// (poligon_assets_cook) writes and the library (poligon_assets) reads.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "poligon/assets/assets.h"
#include "poligon/core/binary_io.h"
#include "poligon/core/texture_compression.h"

namespace poligon {
namespace asset_format {

namespace fs = std::filesystem;

// Raise whenever cooked files change for the same sources: the cooked folder keeps this
// number in cook_version.txt, and a different number recooks everything.
// 2: animation clips stored built, as an ozz-animation archive, instead of as keys.
// 3: materials carry emission (a color, a strength and a fourth image).
// 4: vertices carry a second set of texture coordinates, materials an occlusion image.
// 5: materials carry occlusion_direct.
// 6: materials carry blend; glTF's BLEND is no longer cooked as a cut-out at 0.5.
// 7: a model's images are cooked textures of their own, one per image and settings, which
//    the model file names (kSharedTextureFolder).
// 8: materials may name a material shader with its parameters and textures; meshes whose
//    material's shader reads it carry the extra vertex stream; textures may pick channels.
// 9: impostors may carry a third picture, the materials' MaterialCustom.
// 10: the third picture's last two values are the engine's (own share, translucent).
// 11: a skeleton holds only the joints some vertex follows with a weight above 0 (and those
//     above them), not the joints of a skin Assimp gives a weight of 0.
// 12: the full model's skeleton has every joint its simpler levels follow (with the nodes
//     above them), so a simpler level may follow joints the full model's mesh does not.
constexpr int kCookVersion = 12;

// The first bytes of a cooked model file (.pmodel). Version 9 is laid out as version 8; the
// impostor's third picture holds two of the material's values, then the share of the pixel the
// material's own parts made and whether it is translucent (version 8's third picture, where all
// four were the material's, is left out when read). Version 8 adds the impostor's third picture
// (a byte saying whether it is there, then the picture, BC3). Older versions are still read:
// version 7 (no third picture), version 6 (also no shaders, no extra stream), version 5
// (its images inside it), version 4 (also no blend: its materials stay as they were cooked,
// BLEND ones cut out at 0.5), version 3 (also no occlusion_direct: 0) and version 2 (also no
// uv1, no occlusion image: uv1 = uv).
inline constexpr const char* kModelFileHeader = "poligon-model 9\n";
inline constexpr const char* kModelFileHeaderVersion8 = "poligon-model 8\n";
inline constexpr const char* kModelFileHeaderVersion7 = "poligon-model 7\n";
inline constexpr const char* kModelFileHeaderVersion6 = "poligon-model 6\n";
inline constexpr const char* kModelFileHeaderVersion5 = "poligon-model 5\n";
inline constexpr const char* kModelFileHeaderVersion4 = "poligon-model 4\n";
inline constexpr const char* kModelFileHeaderVersion3 = "poligon-model 3\n";
inline constexpr const char* kModelFileHeaderVersion2 = "poligon-model 2\n";

// Images per material in a cooked model, in this order: base color, normal map,
// occlusion-roughness-metallic, emission, occlusion (version 2 files: the first four).
constexpr int kModelImageSlots = 5;

// The folder of a cooked folder that holds the textures of models (version 6 files): one
// .ptex file per image and the settings it was compressed with, named by two hashes of the
// cooker's version, those settings and the pixels, so that an image many models use is one
// file and one texture on the graphics card. Asset names may not start with it.
inline constexpr const char* kSharedTextureFolder = "shared_textures/";

// The version of a model file from its first bytes (2 to 9); 0 when it is not one. All
// headers have the same length.
int GetModelFileVersion(const std::uint8_t* bytes, size_t size);
inline size_t GetModelFileHeaderLength() { return std::strlen(kModelFileHeader); }

// What a version 6 model file holds right after its header, so that it can be read without
// the rest of the file: the cooked textures its materials use (names without ".ptex", in
// the order they are first used) and the image files they were cooked from, relative to the
// source folder (the cooker recooks the model when one of them changes).
struct ModelFileHead {
    std::vector<std::string> textures;
    std::vector<std::string> image_sources;
};

void WriteModelFileHead(BinaryWriter& writer, const ModelFileHead& head);
bool ReadModelFileHead(BinaryReader& reader, ModelFileHead& head);

// The index of a cooked folder's models and their textures, which the cooker rewrites after
// every cook, so that the library knows what a requested model needs without opening its
// file. Text, one block per model file of the folder (older ones with no textures):
//
//     poligon-model-textures 1
//     model trees/pine 2
//     shared_textures/0123...cdef 1398160
//     shared_textures/4567...ba98 699120
//
// "model NAME COUNT", then COUNT lines "TEXTURE FILE_BYTES".
inline constexpr const char* kModelTextureIndex = "shared_textures/models.txt";

struct IndexedTexture {
    std::string name;
    std::uint64_t file_bytes = 0;
};
using ModelTextureIndex = std::map<std::string, std::vector<IndexedTexture>>;

std::string WriteModelTextureIndex(const ModelTextureIndex& index);
bool ParseModelTextureIndex(const std::string& text, ModelTextureIndex& index);

// --- Binary writing and reading for cooked files (poligon/core/binary_io.h) ---

using Writer = BinaryWriter;
using Reader = BinaryReader;

void WriteImage(Writer& writer, const CompressedImage& image);

bool ReadImage(Reader& reader, CompressedImage& image);

// Mesh data of a model (no textures): meshes, instances, material names and values.
void WriteModelData(Writer& writer, const Model& model);

// `version`: the model file's (2 to 6).
bool ReadModelData(Reader& reader, Model& model, int version);

std::uint64_t HashName(const std::string& name);

} // namespace asset_format
} // namespace poligon
