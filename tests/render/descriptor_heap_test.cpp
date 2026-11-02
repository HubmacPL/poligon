// Checks how SDL GPU changes descriptor heaps inside one command buffer, the reason for our patch
// of SDL (ports/sdl3, d3d12-descriptor-heaps.patch): Direct3D 12 has 2048 sampler descriptors and
// 65536 views per heap, and a draw or dispatch that does not fit must get new heaps without
// writing past the old ones or leaving a table in them. Vulkan has no such heaps; it runs the same
// draws for the sake of the picture.
//
// It drives SDL GPU directly, with small shaders of its own, because the index in the heap has to
// be exact, and the engine's frames do not say where it stands. Every draw has its own cell in the
// picture and its own color, from a texture or a buffer, so the wrong descriptor shows as a wrong
// or missing cell. Each case runs on one command buffer:
// - materials of 11 samplers, after a run-up that brings the sampler heap's index to each of
//   2038..2048 before a draw, with the vertex shader's tables bound once before all of them
//   (those tables are not dirty when the heap changes) or changed by every draw;
// - a dispatch per cell with the output bound once, with the pipeline;
// - draws that write only views, to the end of the view heap.
// On Direct3D 12 it runs with GPU-based validation as well as the debug layer, as a table left in
// an old heap can still draw correctly on some cards.
// Usage: descriptor_heap_test d3d12|vulkan
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#endif

#include "descriptor_heap_shaders/cell_vert_dxil.h"
#include "descriptor_heap_shaders/cell_vert_spirv.h"
#include "descriptor_heap_shaders/eleven_samplers_frag_dxil.h"
#include "descriptor_heap_shaders/eleven_samplers_frag_spirv.h"
#include "descriptor_heap_shaders/one_sampler_frag_dxil.h"
#include "descriptor_heap_shaders/one_sampler_frag_spirv.h"
#include "descriptor_heap_shaders/seven_buffers_frag_dxil.h"
#include "descriptor_heap_shaders/seven_buffers_frag_spirv.h"
#include "descriptor_heap_shaders/three_samplers_comp_dxil.h"
#include "descriptor_heap_shaders/three_samplers_comp_spirv.h"
#include "test_support.h"

namespace {

constexpr int kCellsAcross = 64;
constexpr int kCellPixels = 4;
constexpr int kCells = kCellsAcross * kCellsAcross;
constexpr int kPictureSize = kCellsAcross * kCellPixels;
constexpr int kMaterials = 300;  // colors in textures
constexpr int kColorBuffers = 64;  // colors in buffers

struct Color {
    std::uint8_t r, g, b;
};

Color ColorOf(int index) {
    // Different for every index of a test: three separate walks, none of them near black.
    return {static_cast<std::uint8_t>(40 + index * 67 % 211), static_cast<std::uint8_t>(40 + index * 131 % 197),
            static_cast<std::uint8_t>(40 + index * 29 % 181)};
}

struct Gpu {
    SDL_GPUDevice* device = nullptr;
    SDL_GPUShaderFormat format = SDL_GPU_SHADERFORMAT_DXIL;
    SDL_GPUTexture* picture = nullptr;
    SDL_GPUTransferBuffer* readback = nullptr;
    SDL_GPUSampler* samplers[2]{};
    SDL_GPUTexture* white = nullptr;
    SDL_GPUTexture* vertex_white[2]{};
    std::vector<SDL_GPUTexture*> materials;
    SDL_GPUBuffer* cells = nullptr;
    std::vector<SDL_GPUBuffer*> colors;
    SDL_GPUBuffer* white_buffer = nullptr;
    SDL_GPUGraphicsPipeline* one_sampler = nullptr;
    SDL_GPUGraphicsPipeline* eleven_samplers = nullptr;
    SDL_GPUGraphicsPipeline* seven_buffers = nullptr;
    SDL_GPUComputePipeline* three_samplers = nullptr;
};

[[noreturn]] void Fail(const char* what) {
    std::printf("FAIL: %s: %s\n", what, SDL_GetError());
    std::exit(1);
}

#ifdef _WIN32
// The debug layer sees a wrong heap only in some calls; this looks at every draw. It must be
// turned on before the device exists, and SDL's debug mode then finds it on.
void EnableGpuBasedValidation() {
    HMODULE d3d12 = LoadLibraryA("d3d12.dll");
    using GetDebugInterface = HRESULT(WINAPI*)(REFIID, void**);
    const auto get_debug_interface =
        d3d12 != nullptr ? reinterpret_cast<GetDebugInterface>(reinterpret_cast<void*>(GetProcAddress(d3d12, "D3D12GetDebugInterface")))
                         : nullptr;
    ID3D12Debug1* debug = nullptr;
    if (get_debug_interface == nullptr || FAILED(get_debug_interface(__uuidof(ID3D12Debug1), reinterpret_cast<void**>(&debug)))) {
        std::printf("FAIL: no Direct3D 12 debug layer\n");
        std::exit(1);
    }
    debug->EnableDebugLayer();
    debug->SetEnableGPUBasedValidation(TRUE);
    debug->Release();
}
#endif

SDL_GPUShader* CreateShader(const Gpu& gpu, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 storage_buffers, Uint32 uniform_buffers,
                            const unsigned char* dxil, size_t dxil_size, const unsigned char* spirv, size_t spirv_size) {
    SDL_GPUShaderCreateInfo info{};
    const bool use_dxil = gpu.format == SDL_GPU_SHADERFORMAT_DXIL;
    info.code = use_dxil ? dxil : spirv;
    info.code_size = use_dxil ? dxil_size : spirv_size;
    info.entrypoint = "main";
    info.format = gpu.format;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_storage_buffers = storage_buffers;
    info.num_uniform_buffers = uniform_buffers;
    SDL_GPUShader* shader = SDL_CreateGPUShader(gpu.device, &info);
    if (shader == nullptr) {
        Fail("cannot create a shader");
    }
    return shader;
}

SDL_GPUGraphicsPipeline* CreatePipeline(const Gpu& gpu, SDL_GPUShader* vertex, SDL_GPUShader* fragment) {
    SDL_GPUColorTargetDescription target{};
    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex;
    info.fragment_shader = fragment;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(gpu.device, &info);
    if (pipeline == nullptr) {
        Fail("cannot create a pipeline");
    }
    return pipeline;
}

SDL_GPUTexture* CreateSolidTexture(const Gpu& gpu, SDL_GPUCopyPass* copy, SDL_GPUTransferBuffer* transfer, std::uint32_t offset) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = 1;
    info.height = 1;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(gpu.device, &info);
    if (texture == nullptr) {
        Fail("cannot create a texture");
    }
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = transfer;
    source.offset = offset;
    SDL_GPUTextureRegion region{};
    region.texture = texture;
    region.w = 1;
    region.h = 1;
    region.d = 1;
    SDL_UploadToGPUTexture(copy, &source, &region, false);
    return texture;
}

SDL_GPUBuffer* CreateStorageBuffer(const Gpu& gpu, SDL_GPUCopyPass* copy, SDL_GPUTransferBuffer* transfer, std::uint32_t offset,
                                   std::uint32_t size) {
    SDL_GPUBufferCreateInfo info{};
    info.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    info.size = size;
    SDL_GPUBuffer* buffer = SDL_CreateGPUBuffer(gpu.device, &info);
    if (buffer == nullptr) {
        Fail("cannot create a buffer");
    }
    SDL_GPUTransferBufferLocation source{};
    source.transfer_buffer = transfer;
    source.offset = offset;
    SDL_GPUBufferRegion region{};
    region.buffer = buffer;
    region.size = size;
    SDL_UploadToGPUBuffer(copy, &source, &region, false);
    return buffer;
}

// All colors, then the cells, in one upload.
void CreateData(Gpu& gpu) {
    constexpr std::uint32_t kTextureBytes = 4;
    constexpr std::uint32_t kBufferBytes = 16;
    const std::uint32_t textures_size = (kMaterials + 3) * kTextureBytes;
    const std::uint32_t buffers_size = (kColorBuffers + 1) * kBufferBytes;
    const std::uint32_t cells_size = kCells * 4 * sizeof(float);

    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = textures_size + buffers_size + cells_size;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(gpu.device, &transfer_info);
    auto* bytes = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(gpu.device, transfer, false));
    if (bytes == nullptr) {
        Fail("cannot map the upload");
    }
    for (int i = 0; i < kMaterials + 3; ++i) {
        const Color color = i < kMaterials ? ColorOf(i) : Color{255, 255, 255};
        const std::uint8_t pixel[4] = {color.r, color.g, color.b, 255};
        std::memcpy(bytes + static_cast<size_t>(i) * kTextureBytes, pixel, sizeof(pixel));
    }
    auto* buffer_colors = reinterpret_cast<float*>(bytes + textures_size);
    for (int i = 0; i < kColorBuffers + 1; ++i) {
        const Color color = i < kColorBuffers ? ColorOf(i) : Color{255, 255, 255};
        buffer_colors[i * 4 + 0] = static_cast<float>(color.r) / 255.0f;
        buffer_colors[i * 4 + 1] = static_cast<float>(color.g) / 255.0f;
        buffer_colors[i * 4 + 2] = static_cast<float>(color.b) / 255.0f;
        buffer_colors[i * 4 + 3] = 1.0f;
    }
    auto* cells = reinterpret_cast<float*>(bytes + textures_size + buffers_size);
    const float cell_size = 2.0f / static_cast<float>(kCellsAcross);
    for (int i = 0; i < kCells; ++i) {
        cells[i * 4 + 0] = -1.0f + cell_size * static_cast<float>(i % kCellsAcross);
        cells[i * 4 + 1] = 1.0f - cell_size * static_cast<float>(i / kCellsAcross);
        cells[i * 4 + 2] = cell_size;
        cells[i * 4 + 3] = -cell_size;
    }
    SDL_UnmapGPUTransferBuffer(gpu.device, transfer);

    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(gpu.device);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    for (int i = 0; i < kMaterials; ++i) {
        gpu.materials.push_back(CreateSolidTexture(gpu, copy, transfer, static_cast<std::uint32_t>(i) * kTextureBytes));
    }
    gpu.white = CreateSolidTexture(gpu, copy, transfer, kMaterials * kTextureBytes);
    gpu.vertex_white[0] = CreateSolidTexture(gpu, copy, transfer, (kMaterials + 1) * kTextureBytes);
    gpu.vertex_white[1] = CreateSolidTexture(gpu, copy, transfer, (kMaterials + 2) * kTextureBytes);
    for (int i = 0; i < kColorBuffers; ++i) {
        gpu.colors.push_back(CreateStorageBuffer(gpu, copy, transfer, textures_size + static_cast<std::uint32_t>(i) * kBufferBytes, kBufferBytes));
    }
    gpu.white_buffer = CreateStorageBuffer(gpu, copy, transfer, textures_size + kColorBuffers * kBufferBytes, kBufferBytes);
    gpu.cells = CreateStorageBuffer(gpu, copy, transfer, textures_size + buffers_size, cells_size);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    SDL_WaitForGPUFences(gpu.device, true, &fence, 1);
    SDL_ReleaseGPUFence(gpu.device, fence);
    SDL_ReleaseGPUTransferBuffer(gpu.device, transfer);
}

void CreateObjects(Gpu& gpu) {
    SDL_GPUTextureCreateInfo picture_info{};
    picture_info.type = SDL_GPU_TEXTURETYPE_2D;
    picture_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    picture_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    picture_info.width = kPictureSize;
    picture_info.height = kPictureSize;
    picture_info.layer_count_or_depth = 1;
    picture_info.num_levels = 1;
    gpu.picture = SDL_CreateGPUTexture(gpu.device, &picture_info);
    SDL_GPUTransferBufferCreateInfo readback_info{};
    readback_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    readback_info.size = kPictureSize * kPictureSize * 4;
    gpu.readback = SDL_CreateGPUTransferBuffer(gpu.device, &readback_info);
    // Two samplers that read the same: a change of sampler object is what fills the sampler heap.
    SDL_GPUSamplerCreateInfo sampler_info{};
    sampler_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    gpu.samplers[0] = SDL_CreateGPUSampler(gpu.device, &sampler_info);
    sampler_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    gpu.samplers[1] = SDL_CreateGPUSampler(gpu.device, &sampler_info);
    if (gpu.picture == nullptr || gpu.readback == nullptr || gpu.samplers[0] == nullptr || gpu.samplers[1] == nullptr) {
        Fail("cannot create the picture");
    }

    SDL_GPUShader* vertex = CreateShader(gpu, SDL_GPU_SHADERSTAGE_VERTEX, 1, 1, 1, kCellVertDxil, sizeof(kCellVertDxil), kCellVertSpirv,
                                         sizeof(kCellVertSpirv));
    SDL_GPUShader* one = CreateShader(gpu, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0, kOneSamplerFragDxil, sizeof(kOneSamplerFragDxil),
                                      kOneSamplerFragSpirv, sizeof(kOneSamplerFragSpirv));
    SDL_GPUShader* eleven = CreateShader(gpu, SDL_GPU_SHADERSTAGE_FRAGMENT, 11, 0, 0, kElevenSamplersFragDxil, sizeof(kElevenSamplersFragDxil),
                                         kElevenSamplersFragSpirv, sizeof(kElevenSamplersFragSpirv));
    SDL_GPUShader* seven = CreateShader(gpu, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 7, 0, kSevenBuffersFragDxil, sizeof(kSevenBuffersFragDxil),
                                        kSevenBuffersFragSpirv, sizeof(kSevenBuffersFragSpirv));
    gpu.one_sampler = CreatePipeline(gpu, vertex, one);
    gpu.eleven_samplers = CreatePipeline(gpu, vertex, eleven);
    gpu.seven_buffers = CreatePipeline(gpu, vertex, seven);
    SDL_ReleaseGPUShader(gpu.device, vertex);
    SDL_ReleaseGPUShader(gpu.device, one);
    SDL_ReleaseGPUShader(gpu.device, eleven);
    SDL_ReleaseGPUShader(gpu.device, seven);

    SDL_GPUComputePipelineCreateInfo compute_info{};
    const bool use_dxil = gpu.format == SDL_GPU_SHADERFORMAT_DXIL;
    compute_info.code = use_dxil ? kThreeSamplersCompDxil : kThreeSamplersCompSpirv;
    compute_info.code_size = use_dxil ? sizeof(kThreeSamplersCompDxil) : sizeof(kThreeSamplersCompSpirv);
    compute_info.entrypoint = "main";
    compute_info.format = gpu.format;
    compute_info.num_samplers = 3;
    compute_info.num_readwrite_storage_textures = 1;
    compute_info.num_uniform_buffers = 1;
    compute_info.threadcount_x = 4;
    compute_info.threadcount_y = 4;
    compute_info.threadcount_z = 1;
    gpu.three_samplers = SDL_CreateGPUComputePipeline(gpu.device, &compute_info);
    if (gpu.three_samplers == nullptr) {
        Fail("cannot create the compute pipeline");
    }
    CreateData(gpu);
}

// One case: its command buffer, and what the picture should hold when it is done.
struct Picture {
    SDL_GPUCommandBuffer* commands = nullptr;
    std::vector<Color> expected = std::vector<Color>(kCells, Color{0, 0, 0});
    int next_cell = 0;

    // The next cell, in the given color; cells are reused when the draws outnumber them.
    int NextCell(Color color) {
        const int cell = next_cell++ % kCells;
        expected[static_cast<size_t>(cell)] = color;
        return cell;
    }
};

SDL_GPURenderPass* BeginPicture(const Gpu& gpu, Picture& picture) {
    picture.commands = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (picture.commands == nullptr) {
        Fail("cannot acquire a command buffer");
    }
    SDL_GPUColorTargetInfo target{};
    target.texture = gpu.picture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 1.0f};
    target.store_op = SDL_GPU_STOREOP_STORE;
    return SDL_BeginGPURenderPass(picture.commands, &target, 1, nullptr);
}

void BindVertexTables(const Gpu& gpu, SDL_GPURenderPass* pass, int which) {
    SDL_GPUTextureSamplerBinding binding{};
    binding.texture = gpu.vertex_white[which];
    binding.sampler = gpu.samplers[which];
    SDL_BindGPUVertexSamplers(pass, 0, &binding, 1);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &gpu.cells, 1);
}

void DrawCell(const Picture& picture, SDL_GPURenderPass* pass, int cell) {
    const std::uint32_t uniforms[4] = {static_cast<std::uint32_t>(cell), 0, 0, 0};
    SDL_PushGPUVertexUniformData(picture.commands, 0, uniforms, sizeof(uniforms));
    SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
}

// Draws with one sampler, moving the sampler heap's index by one a draw.
void RunUp(const Gpu& gpu, Picture& picture, SDL_GPURenderPass* pass, int draws) {
    SDL_BindGPUGraphicsPipeline(pass, gpu.one_sampler);
    BindVertexTables(gpu, pass, 0);
    for (int i = 0; i < draws; ++i) {
        const int material = picture.next_cell % kMaterials;
        SDL_GPUTextureSamplerBinding binding{};
        binding.texture = gpu.materials[static_cast<size_t>(material)];
        binding.sampler = gpu.samplers[i & 1];
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        DrawCell(picture, pass, picture.NextCell(ColorOf(material)));
    }
}

// Waits for the picture and compares every cell with what was drawn there.
void CheckPicture(const Gpu& gpu, Picture& picture, const char* name, int number) {
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(picture.commands);
    SDL_GPUTextureRegion region{};
    region.texture = gpu.picture;
    region.w = kPictureSize;
    region.h = kPictureSize;
    region.d = 1;
    SDL_GPUTextureTransferInfo destination{};
    destination.transfer_buffer = gpu.readback;
    SDL_DownloadFromGPUTexture(copy, &region, &destination);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(picture.commands);
    if (fence == nullptr) {
        Fail("cannot submit");
    }
    SDL_WaitForGPUFences(gpu.device, true, &fence, 1);
    SDL_ReleaseGPUFence(gpu.device, fence);

    const auto* pixels = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(gpu.device, gpu.readback, false));
    int wrong = 0;
    int first_wrong = -1;
    for (int cell = 0; cell < kCells; ++cell) {
        const int x = cell % kCellsAcross * kCellPixels + kCellPixels / 2;
        const int y = cell / kCellsAcross * kCellPixels + kCellPixels / 2;
        const std::uint8_t* pixel = pixels + static_cast<size_t>(y * kPictureSize + x) * 4;
        const Color color = picture.expected[static_cast<size_t>(cell)];
        if (std::abs(pixel[0] - color.r) > 1 || std::abs(pixel[1] - color.g) > 1 || std::abs(pixel[2] - color.b) > 1) {
            if (first_wrong < 0) {
                first_wrong = cell;
            }
            ++wrong;
        }
    }
    SDL_UnmapGPUTransferBuffer(gpu.device, gpu.readback);
    if (wrong != 0) {
        std::printf("  %s %d: %d of %d cells wrong, the first is %d\n", name, number, wrong, kCells, first_wrong);
    }
    test::Expect(wrong == 0, name);
}

// A run-up, then materials of 11 samplers, each changing the color's texture and a sampler. The
// first of them writes 12 samplers, the others 11, so the index stands at run_up + 1 + 12 + 11 * n.
void RunMaterials(const Gpu& gpu, int run_up, bool vertex_tables_change) {
    constexpr int kDraws = 200;
    Picture picture;
    SDL_GPURenderPass* pass = BeginPicture(gpu, picture);
    RunUp(gpu, picture, pass, run_up);
    SDL_BindGPUGraphicsPipeline(pass, gpu.eleven_samplers);
    BindVertexTables(gpu, pass, 0);
    SDL_GPUTextureSamplerBinding bindings[11]{};
    for (SDL_GPUTextureSamplerBinding& binding : bindings) {
        binding.texture = gpu.white;
        binding.sampler = gpu.samplers[0];
    }
    for (int i = 0; i < kDraws; ++i) {
        const int material = picture.next_cell % kMaterials;
        bindings[0].texture = gpu.materials[static_cast<size_t>(material)];
        bindings[0].sampler = gpu.samplers[i & 1];
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 11);
        if (vertex_tables_change) {
            BindVertexTables(gpu, pass, i & 1);
        }
        DrawCell(picture, pass, picture.NextCell(ColorOf(material)));
    }
    SDL_EndGPURenderPass(pass);
    CheckPicture(gpu, picture, vertex_tables_change ? "materials, the vertex tables changing" : "materials, the vertex tables bound once", run_up);
}

// A dispatch per cell: the heaps change during a dispatch, long after the pipeline was bound.
void RunCompute(const Gpu& gpu, int run_up) {
    constexpr int kDispatches = 760;  // past 2048 at three samplers each
    Picture picture;
    SDL_GPURenderPass* pass = BeginPicture(gpu, picture);
    RunUp(gpu, picture, pass, run_up);
    SDL_EndGPURenderPass(pass);

    SDL_GPUStorageTextureReadWriteBinding output{};
    output.texture = gpu.picture;
    SDL_GPUComputePass* compute = SDL_BeginGPUComputePass(picture.commands, &output, 1, nullptr, 0);
    SDL_BindGPUComputePipeline(compute, gpu.three_samplers);
    SDL_GPUTextureSamplerBinding bindings[3]{};
    for (SDL_GPUTextureSamplerBinding& binding : bindings) {
        binding.texture = gpu.white;
        binding.sampler = gpu.samplers[0];
    }
    for (int i = 0; i < kDispatches; ++i) {
        const int material = picture.next_cell % kMaterials;
        bindings[0].texture = gpu.materials[static_cast<size_t>(material)];
        bindings[0].sampler = gpu.samplers[i & 1];
        SDL_BindGPUComputeSamplers(compute, 0, bindings, 3);
        const int cell = picture.NextCell(ColorOf(material));
        const std::uint32_t corner[4] = {static_cast<std::uint32_t>(cell % kCellsAcross * kCellPixels),
                                         static_cast<std::uint32_t>(cell / kCellsAcross * kCellPixels), 0, 0};
        SDL_PushGPUComputeUniformData(picture.commands, 0, corner, sizeof(corner));
        SDL_DispatchGPUCompute(compute, 1, 1, 1);
    }
    SDL_EndGPUComputePass(compute);
    CheckPicture(gpu, picture, "dispatches", run_up);
}

// Seven views per draw and no samplers, to the end of the view heap (65536): 9362 draws.
void RunViews(const Gpu& gpu, int run_up) {
    constexpr int kDraws = 9400;
    Picture picture;
    SDL_GPURenderPass* pass = BeginPicture(gpu, picture);
    RunUp(gpu, picture, pass, run_up);
    SDL_BindGPUGraphicsPipeline(pass, gpu.seven_buffers);
    BindVertexTables(gpu, pass, 0);
    SDL_GPUBuffer* buffers[7];
    for (SDL_GPUBuffer*& buffer : buffers) {
        buffer = gpu.white_buffer;
    }
    for (int i = 0; i < kDraws; ++i) {
        const int index = i % kColorBuffers;
        buffers[0] = gpu.colors[static_cast<size_t>(index)];
        SDL_BindGPUFragmentStorageBuffers(pass, 0, buffers, 7);
        DrawCell(picture, pass, picture.NextCell(ColorOf(index)));
    }
    SDL_EndGPURenderPass(pass);
    CheckPicture(gpu, picture, "views", run_up);
}

} // namespace

int main(int argc, char** argv) {
    const bool use_d3d12 = argc == 2 && std::strcmp(argv[1], "d3d12") == 0;
    if (argc != 2 || (!use_d3d12 && std::strcmp(argv[1], "vulkan") != 0)) {
        std::printf("usage: descriptor_heap_test d3d12|vulkan\n");
        return 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        Fail("cannot initialize SDL");
    }
    std::printf("  SDL %d, revision %s\n", SDL_GetVersion(), SDL_GetRevision());
#ifdef _WIN32
    if (use_d3d12) {
        EnableGpuBasedValidation();
    }
#endif
    Gpu gpu;
    gpu.format = use_d3d12 ? SDL_GPU_SHADERFORMAT_DXIL : SDL_GPU_SHADERFORMAT_SPIRV;
    gpu.device = SDL_CreateGPUDevice(gpu.format, true, use_d3d12 ? "direct3d12" : "vulkan");
    if (gpu.device == nullptr) {
        Fail("cannot create a device");
    }
    CreateObjects(gpu);

    // Where the sampler heap stands when the last material that fits has been drawn: 1 + 12 +
    // 11 * 184 = 2037 + the run-up, so run-ups of 1..11 reach each of 2038..2048.
    for (int run_up = 1; run_up <= 11; ++run_up) {
        RunMaterials(gpu, run_up, false);
        RunMaterials(gpu, run_up, true);
    }
    // Three samplers a dispatch: the three run-ups meet the end of the heap in all three ways.
    for (int run_up = 0; run_up < 3; ++run_up) {
        RunCompute(gpu, run_up);
    }
    // Views: 2 for the vertex tables, 7 per draw, so a run-up of 3 leaves 65534 and a batch that
    // does not fit, and one of 1 another position in the last batch.
    RunViews(gpu, 3);
    RunViews(gpu, 1);

    SDL_DestroyGPUDevice(gpu.device);
    SDL_Quit();
    return test::ExitCode();
}
