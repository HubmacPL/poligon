// Checks color lookup tables (PostSettings::lut, poligon/render/color_lut.h): an identity
// table leaves a picture as it is (within 1 of 255), a table that swaps red and blue swaps
// them in the picture, read from a ".cube" file both by LoadCubeLut and by name through
// PostSettings::lut_file and the settings file's "post.lut"; a file with too few colors or
// a 1D table is refused with the line named.
// Usage: color_lut_test d3d12|vulkan OUTPUT_FOLDER
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

#include "poligon/render/color_lut.h"
#include "poligon/render/render_settings.h"
#include "poligon/render/renderer.h"
#include "test_support.h"

namespace {

constexpr int kSize = 96;

// A picture with many colors: a hand-colored sky with the sun, and lit boxes of three colors.
poligon::Image Render(poligon::GraphicsBackend backend, const poligon::PostSettings& post,
                      const poligon::ColorLut* lut_to_create) {
    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post = post;
    poligon::Renderer renderer(config);
    if (lut_to_create != nullptr) {
        poligon::PostSettings with_table = post;
        with_table.lut = renderer.CreateColorLut(*lut_to_create);
        renderer.SetPostSettings(with_table);
    }
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    poligon::DirectionalLight sun;
    sun.direction = {-0.3f, -0.6f, -0.7f};
    sun.color = {1.6f, 1.4f, 1.1f, 1.0f};
    poligon::Environment environment;
    environment.draw_sky = true;
    environment.sky_zenith = {0.1f, 0.3f, 0.9f, 1.0f};
    environment.sky_horizon = {0.9f, 0.6f, 0.3f, 1.0f};
    environment.shadows = false;
    poligon::Camera camera;
    camera.position = {0.0, 1.0, 6.0};
    camera.target = {0.0, 1.5, 0.0};
    const glm::mat4 identity(1.0f);
    const poligon::Color colors[3] = {{0.8f, 0.1f, 0.1f, 1.0f}, {0.1f, 0.7f, 0.2f, 1.0f}, {0.9f, 0.8f, 0.2f, 1.0f}};
    renderer.BeginFrame(camera, sun, environment);
    for (int i = 0; i < 3; ++i) {
        renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(identity, {(i - 1) * 1.6f, 0.5f, 0.0f}), colors[i]);
    }
    renderer.EndFrame();
    poligon::Image picture;
    renderer.CaptureFrame(picture);
    return picture;
}

// The largest difference between `a` and `b` with b's channels taken in `order`.
int LargestDifference(const poligon::Image& a, const poligon::Image& b, const int order[3]) {
    int largest = 0;
    for (size_t i = 0; i + 3 < a.pixels.size(); i += 4) {
        for (int c = 0; c < 3; ++c) {
            largest = std::max(largest, std::abs(a.pixels[i + c] - b.pixels[i + order[c]]));
        }
    }
    return largest;
}

// Writes a table as a ".cube" file, transformed by `map`.
template <typename Map>
void WriteCube(const std::string& path, int size, Map map) {
    std::ofstream file(path);
    file << "# made by color_lut_test\nTITLE \"test\"\nLUT_3D_SIZE " << size << "\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n";
    for (int b = 0; b < size; ++b) {
        for (int g = 0; g < size; ++g) {
            for (int r = 0; r < size; ++r) {
                const glm::vec3 color = map(glm::vec3(r, g, b) / static_cast<float>(size - 1));
                file << color.x << ' ' << color.y << ' ' << color.z << '\n';
            }
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: color_lut_test d3d12|vulkan OUTPUT_FOLDER\n");
        return 2;
    }
    const std::string folder = argv[2];
    const std::string swap_path = folder + "/color_lut_swap_" + argv[1] + ".cube";
    WriteCube(swap_path, 17, [](glm::vec3 c) { return glm::vec3(c.z, c.y, c.x); });

    // The reader.
    poligon::ColorLut swap;
    std::string error;
    Expect(poligon::LoadCubeLut(swap_path.c_str(), swap, error), "a .cube file is read");
    Expect(swap.size == 17 && swap.values.size() == 17u * 17u * 17u, "with its size and every color");
    Expect(swap.values[1] == glm::vec3(0.0f, 0.0f, 1.0f / 16.0f), "red changes fastest in the file");
    const std::string short_path = folder + "/color_lut_short_" + argv[1] + ".cube";
    {
        std::ofstream file(short_path);
        file << "LUT_3D_SIZE 2\n0 0 0\n1 1 1\n";
    }
    poligon::ColorLut refused;
    Expect(!poligon::LoadCubeLut(short_path.c_str(), refused, error) && error.find("needs 8") != std::string::npos,
           "a table with too few colors is refused");
    {
        std::ofstream file(short_path);
        file << "TITLE \"one\"\nLUT_1D_SIZE 2\n0 0 0\n1 1 1\n";
    }
    Expect(!poligon::LoadCubeLut(short_path.c_str(), refused, error) && error.find(":2:") != std::string::npos,
           "a 1D table is refused, naming its line");
    std::printf("  refused: %s\n", error.c_str());

    // The renderer.
    poligon::PostSettings post;
    post.tone_mapping = poligon::ToneMapping::AgX;
    const poligon::Image plain = Render(backend, post, nullptr);
    const poligon::ColorLut identity_table = poligon::MakeIdentityLut(33);
    const poligon::Image identity = Render(backend, post, &identity_table);
    const poligon::Image swapped = Render(backend, post, &swap);
    const int same[3] = {0, 1, 2};
    const int crossed[3] = {2, 1, 0};
    const int identity_difference = LargestDifference(plain, identity, same);
    const int swap_difference = LargestDifference(plain, swapped, crossed);
    const int swap_unswapped = LargestDifference(plain, swapped, same);
    std::printf("  identity table: largest difference %d; red-blue swap: %d against the swapped picture, %d against the plain one\n",
                identity_difference, swap_difference, swap_unswapped);
    Expect(identity_difference <= 1, "an identity table leaves the picture as it is");
    Expect(swap_difference <= 2, "a table swapping red and blue swaps them in the picture");
    Expect(swap_unswapped > 60, "and the picture does change");

    // By name, as the settings file gives it.
    const std::string settings_path = folder + "/color_lut_settings_" + argv[1] + ".txt";
    {
        std::ofstream file(settings_path);
        file << "poligon-render-settings 1\npost.tone_mapping agx\npost.lut " << swap_path << "\n";
    }
    poligon::RenderSettings settings;
    Expect(poligon::LoadRenderSettings(settings_path.c_str(), settings, error), "a settings file with post.lut is read");
    Expect(settings.post.lut_file == swap_path, "post.lut gives the file name");
    const poligon::Image by_name = Render(backend, settings.post, nullptr);
    Expect(LargestDifference(swapped, by_name, same) <= 1, "the table named in the settings is applied");
    Expect(poligon::SaveRenderSettings(settings_path.c_str(), settings), "the settings are written back");
    poligon::RenderSettings again;
    again.post.lut_file = "something";
    Expect(poligon::LoadRenderSettings(settings_path.c_str(), again, error) && again.post.lut_file == swap_path,
           "and read again with the same name");
    settings.post.lut_file.clear();
    poligon::SaveRenderSettings(settings_path.c_str(), settings);
    Expect(poligon::LoadRenderSettings(settings_path.c_str(), again, error) && again.post.lut_file.empty(),
           "no table is written as none and read back as no table");

    std::printf("color_lut_test finished\n");
    return test::ExitCode();
}
