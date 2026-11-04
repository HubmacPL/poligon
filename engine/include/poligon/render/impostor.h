#pragma once

#include <string>

#include "poligon/render/renderer.h"

namespace poligon {

// Impostor files. An impostor (see Impostor in poligon/render/renderer.h) is kept as three or four files:
//   NAME.impostor        a few lines of text: format version, frames per side, center, radius
//   NAME_color.png       the color pictures
//   NAME_normal.png      the normal pictures
//   NAME_custom.png      the materials' MaterialCustom (Impostor::custom), when it has one
// `path` is the .impostor file; the pictures are found next to it.
//
// The text file looks like this (version 1 files, from before occlusion was baked into the
// normal picture's alpha, are read with no occlusion; version 2 files have no custom line):
//   poligon-impostor 3
//   frames_per_side 8
//   center 0.125 9.5 -0.25
//   radius 11.2
//   custom 1
// Numbers are written with 9 significant digits, so a loaded impostor matches the saved one.

// Returns false if a file cannot be written.
bool SaveImpostor(const char* path, const Impostor& impostor);
// Returns false and fills `error` if a file is missing or does not hold a valid impostor.
bool LoadImpostor(const char* path, Impostor& impostor, std::string& error);

} // namespace poligon
