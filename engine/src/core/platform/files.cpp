// Reading whole files (poligon/core/binary_io.h).
#include <fstream>

#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

template <typename Container>
bool ReadWhole(const std::filesystem::path& path, Container& content) {
    content.clear();
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return false;
    }
    const std::streamoff size = file.tellg();
    if (size < 0) {
        return false;
    }
    content.resize(static_cast<size_t>(size));
    file.seekg(0);
    if (size > 0 && !file.read(reinterpret_cast<char*>(content.data()), static_cast<std::streamsize>(size))) {
        content.clear();
        return false;
    }
    return true;
}

} // namespace

bool ReadFileBytes(const std::filesystem::path& path, std::vector<std::uint8_t>& bytes) {
    return ReadWhole(path, bytes);
}

bool ReadFileText(const std::filesystem::path& path, std::string& text) {
    return ReadWhole(path, text);
}

} // namespace poligon
