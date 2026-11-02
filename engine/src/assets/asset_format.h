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
constexpr int kCookVersion = 6;

// The first bytes of a cooked model file (.pmodel). Older versions are still read: version
// 4 (no blend: its materials stay as they were cooked, BLEND ones cut out at 0.5), version 3
// (also no occlusion_direct: 0) and version 2 (also no uv1, no occlusion image: uv1 = uv).
inline constexpr const char* kModelFileHeader = "poligon-model 5\n";
inline constexpr const char* kModelFileHeaderVersion4 = "poligon-model 4\n";
inline constexpr const char* kModelFileHeaderVersion3 = "poligon-model 3\n";
inline constexpr const char* kModelFileHeaderVersion2 = "poligon-model 2\n";

// Images per material in a cooked model, in this order: base color, normal map,
// occlusion-roughness-metallic, emission, occlusion (version 2 files: the first four).
constexpr int kModelImageSlots = 5;

// --- Binary writing and reading for cooked files (poligon/core/binary_io.h) ---

using Writer = BinaryWriter;
using Reader = BinaryReader;

void WriteImage(Writer& writer, const CompressedImage& image);

bool ReadImage(Reader& reader, CompressedImage& image);

// Mesh data of a model (no textures): meshes, instances, material names and values.
void WriteModelData(Writer& writer, const Model& model);

// `version`: the model file's (2 to 4).
bool ReadModelData(Reader& reader, Model& model, int version);

std::uint64_t HashName(const std::string& name);

} // namespace asset_format
} // namespace poligon
