#pragma once

#include <string>

namespace poligon {

// Runs a program without a window and waits for it; its exit code, or -1 when it did not start, and what it
// wrote on both streams, added to `output`. `seconds` > 0: ended by then, with -2.
int RunProgram(const std::string& command_line, const std::string& folder, std::string& output, double seconds = 0.0);

} // namespace poligon
