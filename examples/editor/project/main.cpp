// A game's project from code: made, given a title, a version and an icon, and what makes its release
// (docs/en/project.md). The release itself builds the game, so it is made only when --release is given.
// Usage: example_project FOLDER [--release]
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "poligon/core/image.h"
#include "poligon/editor/project_template.h"
#include "poligon/editor/release.h"
#include "poligon/scene/project.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: example_project FOLDER [--release]\n");
        return 2;
    }
    const std::filesystem::path folder = argv[1];
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);

    // What "poligon new" does.
    std::string file;
    std::string error;
    if (!poligon::CreateProject(folder.string(), "hunt", poligon::FindPoligonPackage(argv[0]), file, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }

    // What project.set and project.icon do in the editor.
    const std::uint8_t dark[4] = {40, 80, 40, 255};
    const std::uint8_t light[4] = {220, 200, 120, 255};
    const std::string picture = (folder / "icon.png").string();
    if (!poligon::SaveImageToPng(picture.c_str(), poligon::MakeCheckerImage(128, 128, 32, dark, light)) ||
        !poligon::MakeIconFile(picture, (folder / "icon.ico").string(), error) || !poligon::SetProjectLine(file, "icon", "icon.ico", error) ||
        !poligon::SetProjectLine(file, "title", "The Hunt", error) || !poligon::SetProjectLine(file, "version", "1.0.0", error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    poligon::Project project;
    if (!poligon::LoadProject(file, project, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    std::printf("%s", poligon::WriteProject(project).c_str());

    // What "poligon release" and release.build do.
    if (argc > 2 && std::strcmp(argv[2], "--release") == 0) {
        poligon::ReleaseSettings settings;
        settings.project = file;
        settings.program = argv[0];
        settings.zip = true;
        poligon::ReleaseReport report;
        if (!poligon::MakeRelease(settings, [](const std::string& text) { std::printf("%s\n", text.c_str()); }, report)) {
            std::printf("no release: %s\n", report.error.c_str());
            return 1;
        }
        std::printf("%s: %d files\n", report.folder.c_str(), report.files);
    }
    return 0;
}
