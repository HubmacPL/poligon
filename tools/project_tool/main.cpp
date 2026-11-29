// Makes a new game project (docs/en/project.md): its project file, a first level and prefab, the
// game's and its editor's C++ sources and CMake files, ready to build.
// Usage: poligon new FOLDER [NAME]      NAME is FOLDER's last part when left out
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "poligon/editor/project_template.h"
#include "poligon/scene/project.h"

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4 || std::strcmp(argv[1], "new") != 0) {
        std::fprintf(stderr, "usage: poligon new FOLDER [NAME]\n");
        return 2;
    }
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::absolute(argv[2], ec).lexically_normal();
    const std::string name = argc == 4 ? std::string(argv[3]) : poligon::ProjectNameOfFolder(folder.string());
    std::string error;
    std::string project;
    if (!poligon::CreateProject(folder.string(), name, poligon::FindPoligonPackage(argv[0]), project, error)) {
        std::fprintf(stderr, "poligon: %s\n", error.c_str());
        return 1;
    }
    std::printf("made %s\nbuild it: see README.md there\n", project.c_str());
    return 0;
}
