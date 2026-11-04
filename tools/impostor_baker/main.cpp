// Bakes an impostor of a model: pictures from many directions over the half sphere above
// it, for drawing it far away as one card (see Impostor in poligon/render/renderer.h). It bakes
// with the materials of the model file alone; a model whose materials have material shaders in
// the asset list is baked by the asset cooker instead ("impostor bake", poligon/assets/cooking.h),
// which bakes it with them.
//
// Usage: impostor_baker MODEL OUT.impostor [--frames N] [--size PIXELS] [--keep-origin]
//
// MODEL          any model file the engine loads (poligon/assets/model.h)
// OUT.impostor   written with OUT_color.png and OUT_normal.png next to it (poligon/render/impostor.h)
// --frames N     pictures per side of the grid, N x N in all (default 8)
// --size PIXELS  width and height of each picture (default 128)
// --keep-origin  keep the model where its file puts it sideways; otherwise the middle of
//                its foot is moved to the origin. Use the same choice as when the model is
//                placed in the world: a generated tree keeps its trunk at the origin.
// In both cases the model's lowest point is moved to height 0, as forest_scene does.
//
// Exit codes: 0 = done, 1 = failed, 2 = bad arguments.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "poligon/render/impostor.h"
#include "poligon/assets/model.h"
#include "poligon/assets/model_import.h"
#include "poligon/render/renderer.h"

int main(int argc, char** argv) {
    const char* model_path = nullptr;
    const char* output_path = nullptr;
    int frames_per_side = 8;
    int frame_size = 128;
    bool keep_origin = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames_per_side = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            frame_size = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--keep-origin") == 0) {
            keep_origin = true;
        } else if (model_path == nullptr) {
            model_path = argv[i];
        } else if (output_path == nullptr) {
            output_path = argv[i];
        } else {
            model_path = nullptr;
            break;
        }
    }
    if (model_path == nullptr || output_path == nullptr || frames_per_side < 2 || frames_per_side > 32 || frame_size < 8 ||
        frames_per_side * frame_size > 8192) {
        std::fprintf(stderr, "usage: impostor_baker MODEL OUT.impostor [--frames N] [--size PIXELS] [--keep-origin]\n");
        return 2;
    }

    poligon::Model model;
    std::string error;
    if (!poligon::LoadModelFromFile(model_path, model, error)) {
        std::fprintf(stderr, "impostor_baker: %s\n", error.c_str());
        return 1;
    }

    poligon::RendererConfig config;
    config.headless = true;
    config.width = 64;
    config.height = 64;
    config.msaa_samples = 1;
    poligon::Renderer renderer(config);
    const poligon::RenderModel render_model = poligon::UploadModel(renderer, model);
    poligon::Impostor impostor;
    if (!poligon::BakeModelImpostor(renderer, model, render_model, frames_per_side, frame_size, keep_origin, impostor, error)) {
        std::fprintf(stderr, "impostor_baker: %s: %s\n", model_path, error.c_str());
        return 1;
    }
    if (!poligon::SaveImpostor(output_path, impostor)) {
        std::fprintf(stderr, "impostor_baker: cannot write %s\n", output_path);
        return 1;
    }
    size_t covered = 0;
    for (size_t i = 3; i < impostor.color.pixels.size(); i += 4) {
        covered += impostor.color.pixels[i] > 127 ? 1 : 0;
    }
    std::printf("impostor_baker: %s: %d x %d frames of %d px, center %.2f %.2f %.2f, radius %.2f, %.1f%% covered\n",
                output_path, frames_per_side, frames_per_side, frame_size, static_cast<double>(impostor.center.x),
                static_cast<double>(impostor.center.y), static_cast<double>(impostor.center.z),
                static_cast<double>(impostor.radius),
                100.0 * static_cast<double>(covered) / static_cast<double>(impostor.color.pixels.size() / 4));
    return 0;
}
