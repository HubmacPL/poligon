#pragma once

#include <map>
#include <string>

#include "poligon/editor/commands.h"

namespace poligon {

// The commands that need nothing but a document (EditorCommands adds them when it is made).
// `series_number`: which series each author is in.
void AddDocumentCommands(EditorCommands& commands, std::map<std::string, int>& series_number);

// The entities an argument "entity" names (paths separated by spaces), or the selected ones, whose paths are
// then written into the call; false with the error in the result.
bool GetEntities(EditorDocument& document, CommandCall& call, CommandResult& result, std::vector<flecs::entity>& entities);

// Entities whose name, prefab, components or values hold a text, letters large or small.
std::vector<flecs::entity> FindEntities(EditorDocument& document, const std::string& text);

} // namespace poligon
