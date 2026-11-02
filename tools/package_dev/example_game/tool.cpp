// The engine's tool side links: a missing file must come back as an error from Assimp's reader.
#include <cstdio>
#include <string>

#include "poligon/assets/model_import.h"

int main() {
    poligon::Model model;
    std::string error;
    if (poligon::LoadModelFromFile("no such file.glb", model, error)) {
        std::printf("FAIL: a missing file was read\n");
        return 1;
    }
    std::printf("example_tool: %s\n", error.c_str());
    return 0;
}
