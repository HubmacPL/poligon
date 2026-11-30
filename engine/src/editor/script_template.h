#pragma once

#include <string>

namespace poligon {

// Adds a script to a project: src/scripts/NAME.h and .cpp with a component named `name` and a system that
// runs on every entity that has it, and the lines in src/scripts.cpp that call them. Nothing is written
// over. `header` and `source` are the new files.
bool CreateScript(const std::string& project_folder, const std::string& name, std::string& header, std::string& source, std::string& error);

// "BlackBear" -> "black_bear": the file's name of a script.
std::string ScriptFileName(const std::string& name);

} // namespace poligon
