#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace poligon {

// A shader package (.pshader): what poligon_shader_tool builds from one material shader or
// render pass shader of a game, or of the engine itself (docs/en/shaders.md). It holds the
// contract version, what the compiler's reflection found (parameters, draw data, textures),
// and every variant compiled to DXIL (Direct3D 12) and SPIR-V (Vulkan). The renderer makes
// pipelines from it (Renderer::CreateMaterialShader); nothing is compiled at run time.

// The version of the shader contract (POLIGON_SHADER_CONTRACT_VERSION in poligon/material.hlsli):
// a package of another major version is refused when it is loaded.
inline constexpr std::uint32_t kShaderContractMajor = 1;
inline constexpr std::uint32_t kShaderContractMinor = 2;

enum class ShaderPackageKind : std::uint8_t { Material, RenderPass };

// What a material shader declares with its switches (MATERIAL_HAS_VERTEX and the rest).
enum ShaderPackageFlags : std::uint32_t {
    kShaderHasVertex = 1u << 0,
    kShaderHasLight = 1u << 1,
    kShaderHasAmbient = 1u << 2,
    kShaderBlend = 1u << 3,
    kShaderReadsScene = 1u << 4,
    kShaderVertexExtra = 1u << 5,
    kShaderOwnFog = 1u << 6,
    kShaderHasSurface = 1u << 7,
    kShaderBlendOptional = 1u << 8,
    kShaderHasWater = 1u << 9,
    kShaderHasCustom = 1u << 10,  // MATERIAL_HAS_CUSTOM: impostors keep MaterialCustom in a third picture
};

// A render pass package keeps its kind (PASS_KIND; the same bits as PASS_KIND_*) in `paths`,
// and in `flags` these bits and, from kShaderPassOutputShift, how many outputs its PassOutput has.
enum ShaderPassKindBits : std::uint32_t {
    kShaderPassFullscreen = 1u << 0,
    kShaderPassMesh = 1u << 1,
    kShaderPassCompute = 1u << 2,
};
enum ShaderPassFlags : std::uint32_t {
    kShaderPassWritesDepth = 1u << 0,
};
inline constexpr std::uint32_t kShaderPassOutputShift = 8;

// The draw paths a material is compiled for (MATERIAL_PATHS; the same bits as MATERIAL_PATH_*).
enum ShaderPathBits : std::uint32_t {
    kShaderPathMesh = 1u << 0,
    kShaderPathSkinned = 1u << 1,
    kShaderPathInstanced = 1u << 2,
    kShaderPathImpostor = 1u << 3,
    kShaderPathTerrain = 1u << 4,
    kShaderPathWater = 1u << 5,
};

// The type of a value in a parameter block (MaterialParameters, MaterialDrawData): a scalar,
// a vector (columns 2 to 4) or a matrix (rows and columns), possibly an array.
enum class ShaderValueType : std::uint8_t { Float, Int, Uint };

struct ShaderParameter {
    std::string name;
    ShaderValueType type = ShaderValueType::Float;
    std::uint8_t rows = 1;     // 1 for scalars and vectors
    std::uint8_t columns = 1;  // 1 for scalars
    std::uint32_t array_count = 0;  // 0: not an array
    std::uint32_t offset = 0;       // bytes from the start of the block
    std::uint32_t array_stride = 0; // bytes between elements of an array (16 in a constant buffer)
    std::uint32_t matrix_stride = 0;  // bytes between a matrix's columns
};

// A parameter block and its default values (kMaterialDefaults), laid out as the shader reads it.
struct ShaderParameterBlock {
    std::uint32_t size = 0;  // bytes, a multiple of 16
    std::vector<ShaderParameter> parameters;
    std::vector<std::uint8_t> defaults;  // `size` bytes
};

// StorageTexture2D: an image a compute pass writes (POLIGON_PASS_STORAGE_TEXTURE, RWTexture2D).
enum class ShaderTextureKind : std::uint8_t { Texture2D, Texture2DArray, TextureCube, Texture3D, StorageTexture2D };

struct ShaderTexture {
    std::string name;
    ShaderTextureKind kind = ShaderTextureKind::Texture2D;
    std::uint8_t slot = 0;  // texture slot of the stage, in declaration order (storage textures counted apart)
    bool vertex = false;    // a vertex texture (POLIGON_MATERIAL_VERTEX_TEXTURE)
};

enum class ShaderStage : std::uint8_t { Vertex, Fragment, Compute };

// One compiled variant: a stage of one draw path in one pass, as the engine's entries name them
// (the variant's `name`, for example "vertex_mesh" or "fragment_scene").
struct ShaderVariant {
    std::string name;
    ShaderStage stage = ShaderStage::Vertex;
    // What SDL GPU must be told when the shader is created.
    std::uint32_t sampler_count = 0;
    std::uint32_t storage_texture_count = 0;
    std::uint32_t storage_buffer_count = 0;
    std::uint32_t uniform_buffer_count = 0;
    // Compute shaders: threads per group.
    std::uint32_t threads[3] = {1, 1, 1};
    std::vector<std::uint8_t> dxil;
    std::vector<std::uint8_t> spirv;
};

struct ShaderPackage {
    std::string name;
    ShaderPackageKind kind = ShaderPackageKind::Material;
    std::uint32_t contract_major = kShaderContractMajor;
    std::uint32_t contract_minor = kShaderContractMinor;
    std::uint32_t flags = 0;  // ShaderPackageFlags (a render pass: ShaderPassFlags and its output count)
    std::uint32_t paths = 0;  // ShaderPathBits (a render pass: one of ShaderPassKindBits)
    ShaderParameterBlock parameters;
    ShaderParameterBlock draw_data;
    std::vector<ShaderTexture> textures;
    std::vector<ShaderVariant> variants;

    const ShaderVariant* FindVariant(const std::string& variant_name) const;
    const ShaderParameter* FindParameter(const std::string& parameter_name) const;
    const ShaderTexture* FindTexture(const std::string& texture_name) const;
};

// Writes and reads the file's bytes. ParseShaderPackage returns false and fills `error` when the
// data is not a package, is cut short, or was built for another major version of the contract.
std::vector<std::uint8_t> WriteShaderPackage(const ShaderPackage& package);
bool ParseShaderPackage(const std::uint8_t* data, size_t size, ShaderPackage& package, std::string& error);
// Reads a .pshader file (ParseShaderPackage on its bytes; `error` names the file).
bool LoadShaderPackage(const char* path, ShaderPackage& package, std::string& error);

// A short description of a value's type, as HLSL writes it ("float3", "int", "float4x4").
std::string ShaderValueTypeName(const ShaderParameter& parameter);

} // namespace poligon
