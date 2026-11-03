// Reading a shader package from a file (kept apart from shader_package.cpp, which the shader
// tool compiles without the engine's libraries).

#include "poligon/core/binary_io.h"
#include "poligon/render/shader_package.h"

namespace poligon {

bool LoadShaderPackage(const char* path, ShaderPackage& package, std::string& error) {
    std::vector<std::uint8_t> bytes;
    if (!ReadFileBytes(path, bytes)) {
        error = std::string("cannot read shader package ") + path;
        return false;
    }
    if (!ParseShaderPackage(bytes.data(), bytes.size(), package, error)) {
        error = std::string(path) + ": " + error;
        return false;
    }
    return true;
}

} // namespace poligon
