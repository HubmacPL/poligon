#pragma once

#include <map>
#include <string>

#include "poligon/editor/commands.h"

namespace poligon {

// The commands that need nothing but a document (EditorCommands adds them when it is made).
// `series_number`: which series each author is in.
void AddDocumentCommands(EditorCommands& commands, std::map<std::string, int>& series_number);

} // namespace poligon
