// Project files (poligon/scene/project.h): read, written back, wrong ones refused with their line,
// found from a program's folder; and new projects (poligon/editor/project_template.h).
// Usage: project_test OUTPUT_DIRECTORY
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "poligon/assets/cooking.h"
#include "poligon/core/image.h"
#include "poligon/editor/project_template.h"
#include "poligon/editor/release.h"
#include "poligon/scene/project.h"
#include "test_support.h"

namespace fs = std::filesystem;
using test::Expect;

int main(int argc, char** argv) {
    if (argc != 2) {
        std::printf("usage: project_test OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path folder = fs::absolute(fs::path(argv[1]) / "project test");  // a space in the path
    std::error_code ec;
    fs::remove_all(folder, ec);

    poligon::Project project;
    std::string error;
    Expect(poligon::ParseProject("poligon-project 1\r\n# a comment\nname hunt\nlevels my levels\r\ngame build/bin/hunt.exe  \n", project, error),
           "a project reads");
    Expect(project.name == "hunt" && project.levels == "my levels" && project.game == "build/bin/hunt.exe" && project.prefabs == "prefabs",
           "with its values, spaces in them, and the defaults");
    poligon::Project again;
    Expect(poligon::ParseProject(poligon::WriteProject(project), again, error) && poligon::WriteProject(again) == poligon::WriteProject(project),
           "written and read again it is the same");
    for (const char* bad : {"", "name hunt\n", "poligon-project 1\nname 3d\n", "poligon-project 1\nname a b\n", "poligon-project 1\n",
                            "poligon-project 1\nname a\nlevels\n"}) {
        Expect(!poligon::ParseProject(bad, project, error) && !error.empty(), "a wrong project is refused");
    }
    Expect(!poligon::ParseProject("poligon-project 1\nname a\nsounds x\n", project, error) && error.find("line 3") == 0,
           "an unknown word names its line");
    Expect(project.name == "hunt", "a refused file changes nothing");

    // What a release is made of.
    for (const char* version : {"1", "1.0", "1.2.3", "1.2.3.65535"}) {
        Expect(poligon::IsProjectVersion(version), "a version");
    }
    for (const char* version : {"", "1.", ".1", "1..2", "1.2.3.4.5", "v1", "1.2.65536", "1 2", "999999"}) {
        Expect(!poligon::IsProjectVersion(version), "what is no version");
    }
    Expect(!poligon::ParseProject("poligon-project 1\nname a\nversion one\n", project, error) && error.find("version") != std::string::npos, "a project with a wrong one is refused");
    Expect(poligon::ParseProject("poligon-project 1\nname a\ntitle The A\nversion 2.1\n", again, error) && again.GetTitle() == "The A" && again.version == "2.1", "a title and a version");

    // A new project.
    std::string file;
    Expect(poligon::ProjectNameOfFolder("C:/games/my hunt/") == "my_hunt" && poligon::ProjectNameOfFolder("C:/games/3d") == "game_3d",
           "a name is made from a folder");
    const fs::path game = folder / "my hunt";
    Expect(!poligon::CreateProject(game.string(), "my hunt", "", file, error) && !fs::exists(game), "a bad name makes nothing");
    Expect(!poligon::CreateProject(game.string(), "test", "", file, error) && !fs::exists(game), "nor does a name CMake uses");
    Expect(poligon::CreateProject(game.string(), "hunt", "C:\\poligon dev", file, error), "a project is made");
    Expect(poligon::LoadProject(file, project, error) && project.name == "hunt" && fs::exists(project.GetPath(project.start_level)) &&
               fs::exists(project.GetPath(project.prefabs) + "/crate.prefab") && project.GetPath(project.game) == (game / "build/bin/hunt.exe").lexically_normal().string(),
           "it loads and its files are where it says");
    poligon::AssetList list;
    Expect(poligon::LoadAssetList(project.GetPath(project.asset_list).c_str(), list, error) && list.entries.empty(), "its asset list reads, empty");
    std::ifstream presets(game / "CMakeUserPresets.json", std::ios::binary);
    const std::string presets_text((std::istreambuf_iterator<char>(presets)), std::istreambuf_iterator<char>());
    Expect(presets_text.find("\"C:/poligon dev\"") != std::string::npos, "the presets say where Poligon is");
    std::ifstream source(game / "src" / "game.cpp", std::ios::binary);
    const std::string source_text((std::istreambuf_iterator<char>(source)), std::istreambuf_iterator<char>());
    Expect(source_text.find("\"hunt.poligon\"") != std::string::npos && source_text.find("@NAME@") == std::string::npos, "the name is filled in");
    Expect(!poligon::CreateProject(game.string(), "hunt", "", file, error) && error.find("there already") != std::string::npos,
           "nothing is written over");

    // A line of it set, changed and taken away; the others, a comment among them, as they are.
    const auto read = [&file] {
        std::ifstream stream(file, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    };
    std::ofstream(file, std::ios::binary | std::ios::app) << "# kept\r\n";
    Expect(poligon::SetProjectLine(file, "title", "My \"Hunt\"", error) && read().find("# kept\ntitle My \"Hunt\"\n") != std::string::npos, "a line is added");
    const std::string with_title = read();
    Expect(poligon::SetProjectLine(file, "version", "3.0", error) && read().find("\nversion 3.0\n") != std::string::npos && read().find("version 0.1.0") == std::string::npos,
           "one is changed");
    Expect(!poligon::SetProjectLine(file, "version", "three", error) && !poligon::SetProjectLine(file, "nothing", "1", error) && !poligon::SetProjectLine(file, "title", "a\nb", error) &&
               read().find("\nversion 3.0\n") != std::string::npos,
           "what does not read changes nothing");
    Expect(poligon::SetProjectLine(file, "version", "0.1.0", error) && read() == with_title && poligon::SetProjectLine(file, "title", "", error) && read().find("title") == std::string::npos,
           "and taken away");

    // An icon of a picture.
    poligon::Image picture = poligon::MakeSolidImage(64, 64, 200, 100, 50);
    Expect(poligon::SaveImageToPng((game / "picture.png").string().c_str(), picture) &&
               poligon::MakeIconFile((game / "picture.png").string(), (game / "icon.ico").string(), error),
           "an icon is made");
    size_t size = 6 + 5 * 16;
    for (const size_t side : {256, 64, 48, 32, 16}) {
        size += 40 + side * side * 4 + (side + 31) / 32 * 4 * side;
    }
    Expect(fs::file_size(game / "icon.ico", ec) == size, "of five sizes");
    picture = poligon::MakeSolidImage(64, 32, 0, 0, 0);
    poligon::SaveImageToPng((game / "picture.png").string().c_str(), picture);
    Expect(poligon::MakeIconFile((game / "picture.png").string(), (game / "icon.ico").string(), error) && fs::file_size(game / "icon.ico", ec) == size,
           "and of a picture not square, in the middle of a transparent square");
    Expect(!poligon::MakeIconFile((game / "nothing.png").string(), (game / "icon.ico").string(), error), "but not of a picture that is not there");
    poligon::ReleaseReport report;
    poligon::ReleaseSettings release;
    release.project = file;
    Expect(!poligon::MakeRelease(release, [](const std::string&) {}, report) && !report.error.empty() && !fs::exists(game / "release"), "a release that cannot be made leaves nothing");

    // Found from a program's folder, two folders down.
    fs::create_directories(game / "build" / "bin", ec);
    Expect(fs::path(poligon::FindProject((game / "build" / "bin").string(), "hunt.poligon")) == game / "hunt.poligon", "found above a program");
    Expect(poligon::FindProject((game / "build" / "bin").string(), "other.poligon").empty(), "another one is not");
    return test::ExitCode();
}
