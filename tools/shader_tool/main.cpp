// poligon_shader_tool: builds a shader package (.pshader) from one material shader or render pass
// shader of a game or of the engine (docs/en/shaders.md, Build).
//
//   poligon_shader_tool material SOURCE.material.hlsl OUTPUT.pshader --name NAME
//                       --library DIR --internal DIR [--work DIR] [--depfile FILE]
//   poligon_shader_tool pass SOURCE.pass.hlsl OUTPUT.pshader ...  (the same options)
//
// --dxc DIR: the folder holding DXC's dxcompiler.dll (default: the program's own; dxil.dll only
// for a DXC older than 1.8.2505).
//
// --library: the folder holding poligon/*.hlsli (the public HLSL library); --internal: the
// engine's private entry files; --work: where the generated entry files go (default: next to
// the output). The depfile, in Make's syntax, lists every file read, for Ninja's DEPFILE.
//
// Steps: (1) a reflection compile of the material to SPIR-V with every binding kept, which
// gives the parameters' and draw data's members with their offsets and the textures in their
// order; (2) a probe compile of a compute shader that stores the switches and the defaults
// into a buffer, which DXC folds into constants that are read back from the SPIR-V (DXC drops
// initializers of constant buffer members, so a default cannot come from reflection);
// (3) every variant the material's switches ask for, to DXIL and SPIR-V.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "dxc_compiler.h"
#include "poligon/render/shader_package.h"
#include "spirv_reader.h"

namespace fs = std::filesystem;
using namespace poligon;
using shader_tool::CompileRequest;
using shader_tool::CompileResult;
using shader_tool::DxcCompiler;
using shader_tool::SpirvModule;
using shader_tool::SpirvType;

namespace {

// SPIR-V storage classes (specification, section 3.7).
constexpr std::uint32_t kStorageUniformConstant = 0;
constexpr std::uint32_t kStorageUniform = 2;
constexpr std::uint32_t kStorageOutput = 3;
// Descriptor sets the reflection mode of POLIGON_MATERIAL_TEXTURE puts textures in (see
// poligon/material.hlsli): fragment, vertex.
constexpr std::int64_t kReflectFragmentTextureSet = 8;
constexpr std::int64_t kReflectVertexTextureSet = 9;
// ...and the storage textures of a render pass (see poligon_internal/pass_bindings.hlsli).
constexpr std::int64_t kReflectStorageTextureSet = 11;

constexpr std::uint32_t kMaxMaterialTextures = 8;
constexpr std::uint32_t kMaxVertexTextures = 4;
constexpr std::uint32_t kMaxParameterBytes = 256;
constexpr std::uint32_t kMaxDrawDataBytes = 512;
// Render passes (Renderer's kMaxRenderPass* limits).
constexpr std::uint32_t kMaxPassTextures = 16;
constexpr std::uint32_t kMaxPassStorageTextures = 8;
constexpr std::uint32_t kMaxPassParameterBytes = 1024;
constexpr std::uint32_t kMaxPassOutputs = 4;

struct Options {
    std::string mode;
    std::string source;
    std::string output;
    std::string name;
    std::string library;
    std::string internal;
    std::string work;
    std::string depfile;
    std::string dxc;
};

// One variant the engine knows how to build: its entry file in the internal folder, the stage,
// what SDL GPU is told about it, when a material needs it, and what it defines for the material.
enum class BlendUse { Opaque, Blend, Any };
struct VariantTemplate {
    const char* name;
    ShaderStage stage;
    const char* entry;
    std::uint32_t samplers;
    std::uint32_t storage_textures;
    std::uint32_t storage_buffers;
    std::uint32_t uniform_buffers;
    std::uint32_t paths;  // needed when the material has any of these paths
    BlendUse blend;       // for opaque materials, blended ones, or both
    const char* defines;  // seen by the material's own code
};

constexpr std::uint32_t kMeshPaths = kShaderPathMesh | kShaderPathSkinned | kShaderPathInstanced;

// Vertex shaders: the material's four vertex textures, the trample map (slot 4), the instance
// or joint matrices. Fragment variants that light (scene, blend, impostor): 8 material
// textures, 6 frame ones (ambient occlusion last), 2 of the pass, the lights' buffer. Depth-only ones: the material's textures alone. Impostors are baked with the mesh
// path's vertex shader.
const VariantTemplate kVariants[] = {
    {"vertex_mesh", ShaderStage::Vertex, "entry_vertex.hlsli", 5, 0, 0, 4, kShaderPathMesh | kShaderPathImpostor | kShaderPathWater,
     BlendUse::Any, ""},
    {"vertex_skinned", ShaderStage::Vertex, "entry_vertex.hlsli", 5, 0, 1, 4, kShaderPathSkinned, BlendUse::Any, ""},
    {"vertex_instanced", ShaderStage::Vertex, "entry_vertex.hlsli", 5, 0, 1, 4, kShaderPathInstanced, BlendUse::Any, ""},
    {"fragment_shadow", ShaderStage::Fragment, "entry_depth_only.hlsli", 8, 0, 0, 4, kMeshPaths, BlendUse::Opaque, ""},
    {"fragment_depth", ShaderStage::Fragment, "entry_depth_only.hlsli", 8, 0, 0, 4, kMeshPaths, BlendUse::Opaque, ""},
    {"fragment_scene", ShaderStage::Fragment, "entry_lit.hlsli", 16, 0, 1, 4, kMeshPaths, BlendUse::Opaque, ""},
    {"fragment_scene_after_depth", ShaderStage::Fragment, "entry_lit.hlsli", 16, 0, 1, 4, kMeshPaths, BlendUse::Opaque, ""},
    {"fragment_blend", ShaderStage::Fragment, "entry_lit.hlsli", 16, 0, 1, 4, kMeshPaths, BlendUse::Blend, ""},
    {"fragment_bake", ShaderStage::Fragment, "entry_bake.hlsli", 8, 0, 0, 4, kShaderPathImpostor, BlendUse::Opaque,
     "#define POLIGON_BAKING 1\n"},
    {"fragment_impostor", ShaderStage::Fragment, "entry_impostor.hlsli", 16, 0, 1, 4, kShaderPathImpostor, BlendUse::Opaque, ""},
    {"fragment_impostor_after_depth", ShaderStage::Fragment, "entry_impostor.hlsli", 16, 0, 1, 4, kShaderPathImpostor,
     BlendUse::Opaque, ""},
    // The terrain path: the heights in vertex slot 5 and the patches after them; every fragment
    // variant has the lit layout, the terrain's textures in slots 5 to 7, 14 and 15 and its
    // layers' buffer after the lights' (poligon_internal/terrain_bindings.hlsli).
    {"vertex_terrain", ShaderStage::Vertex, "entry_vertex_terrain.hlsli", 6, 0, 1, 4, kShaderPathTerrain, BlendUse::Opaque,
     "#define POLIGON_PATH_TERRAIN 1\n"},
    {"fragment_shadow_terrain", ShaderStage::Fragment, "entry_depth_only.hlsli", 16, 0, 2, 4, kShaderPathTerrain, BlendUse::Opaque,
     "#define POLIGON_PATH_TERRAIN 1\n#define POLIGON_VARIANT_FRAGMENT_SHADOW 1\n"},
    {"fragment_depth_terrain", ShaderStage::Fragment, "entry_depth_only.hlsli", 16, 0, 2, 4, kShaderPathTerrain, BlendUse::Opaque,
     "#define POLIGON_PATH_TERRAIN 1\n#define POLIGON_VARIANT_FRAGMENT_DEPTH 1\n"},
    {"fragment_scene_terrain", ShaderStage::Fragment, "entry_lit.hlsli", 16, 0, 2, 4, kShaderPathTerrain, BlendUse::Opaque,
     "#define POLIGON_PATH_TERRAIN 1\n#define POLIGON_VARIANT_FRAGMENT_SCENE 1\n"},
    {"fragment_scene_after_depth_terrain", ShaderStage::Fragment, "entry_lit.hlsli", 16, 0, 2, 4, kShaderPathTerrain,
     BlendUse::Opaque, "#define POLIGON_PATH_TERRAIN 1\n#define POLIGON_VARIANT_FRAGMENT_SCENE_AFTER_DEPTH 1\n"},
    // The water path: the mesh path's vertex shader, one fragment variant drawn after the scene
    // with the lit layout and the water's textures in slots 6, 7, 14 and 15
    // (poligon_internal/water_bindings.hlsli).
    {"fragment_water", ShaderStage::Fragment, "entry_water.hlsli", 16, 0, 1, 4, kShaderPathWater, BlendUse::Opaque,
     "#define POLIGON_PATH_WATER 1\n"},
};

// A material on the terrain path has four fragment textures of its own: the land's color takes slot 4
// (since contract 1.3) and the terrain's slots 5 to 7 (docs/en/shaders.md, Bindings).
constexpr std::uint8_t kMaxTerrainPathTextures = 4;
// On the water path six: the water's take slots 6 and 7.
constexpr std::uint8_t kMaxWaterPathTextures = 6;

std::string Upper(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return text;
}

std::string HlslPath(const fs::path& path) { return fs::absolute(path).lexically_normal().generic_string(); }

bool WriteText(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary);
    file << text;
    return static_cast<bool>(file);
}

// DXC's messages as they are, with a hint after every error placed in a file of the engine (a
// generated entry or the engine's private shader files): that is where the engine calls the
// material's functions or reads its structs, so the material does not match the contract
// (DXC's note on the next lines points at the material's own line).
std::string ExplainMessages(const std::string& messages, const std::vector<std::string>& engine_folders) {
    std::istringstream lines(messages);
    std::string line;
    std::string result;
    while (std::getline(lines, line)) {
        result += line + "\n";
        if (line.find(": error:") == std::string::npos) {
            continue;
        }
        std::string normalized = line;
        std::replace(normalized.begin(), normalized.end(), '\\', '/');
        for (const std::string& folder : engine_folders) {
            if (normalized.find(folder) != std::string::npos) {
                result += "  (this line is the engine's: a function, struct or switch of the material does not match the shader "
                          "contract, docs/en/shaders.md; DXC's note below names the material's own line)\n";
                break;
            }
        }
    }
    return result;
}

bool Fail(const std::string& message) {
    std::fprintf(stderr, "poligon_shader_tool: %s\n", message.c_str());
    return false;
}

// The members of a parameter struct as the package lists them.
bool ReflectBlock(const SpirvModule& module, const std::string& block_name, const char* what, std::uint32_t max_bytes,
                  ShaderParameterBlock& block) {
    for (const auto& variable : module.Variables()) {
        if (variable.storage_class != kStorageUniform || module.Name(variable.id) != block_name) {
            continue;
        }
        const SpirvType* pointer = module.Type(variable.type);
        const SpirvType* wrapper = pointer != nullptr ? module.Type(pointer->element) : nullptr;
        if (wrapper == nullptr || wrapper->kind != SpirvType::Struct || wrapper->members.size() != 1) {
            return Fail(std::string("cannot read the layout of ") + what);
        }
        const std::uint32_t struct_id = wrapper->members[0];
        const SpirvType* structure = module.Type(struct_id);
        if (structure == nullptr || structure->kind != SpirvType::Struct) {
            return Fail(std::string("cannot read the layout of ") + what);
        }
        std::uint32_t end = 0;
        for (std::uint32_t m = 0; m < structure->members.size(); ++m) {
            ShaderParameter parameter;
            parameter.name = module.MemberName(struct_id, m);
            const std::int64_t offset = module.MemberOffset(struct_id, m);
            std::uint32_t type_id = structure->members[m];
            const SpirvType* type = module.Type(type_id);
            if (type != nullptr && type->kind == SpirvType::Array) {
                parameter.array_count = type->count;
                const std::int64_t stride = module.ArrayStride(type_id);
                parameter.array_stride = stride > 0 ? static_cast<std::uint32_t>(stride) : 16u;
                type_id = type->element;
                type = module.Type(type_id);
            }
            if (type != nullptr && type->kind == SpirvType::Matrix) {
                const SpirvType* column = module.Type(type->element);
                if (column == nullptr || column->count != 4 || type->count != 4 || parameter.array_count > 0) {
                    return Fail(std::string(what) + " member '" + parameter.name + "': of matrices only float4x4 is supported");
                }
                parameter.rows = 4;
                parameter.columns = 4;
                const std::int64_t stride = module.MemberMatrixStride(struct_id, m);
                parameter.matrix_stride = stride > 0 ? static_cast<std::uint32_t>(stride) : 16u;
                type = module.Type(column->element);
            } else if (type != nullptr && type->kind == SpirvType::Vector) {
                parameter.columns = static_cast<std::uint8_t>(type->count);
                type = module.Type(type->element);
            }
            if (type == nullptr || offset < 0 ||
                !(type->kind == SpirvType::Float || type->kind == SpirvType::Int || type->kind == SpirvType::Bool) ||
                type->width != 32 && type->kind != SpirvType::Bool) {
                return Fail(std::string(what) + " member '" + parameter.name +
                            "': only 32-bit float, int, uint and bool, their vectors, float4x4 and arrays of them are supported");
            }
            parameter.type = type->kind == SpirvType::Float ? ShaderValueType::Float
                             : type->kind == SpirvType::Int && type->is_signed ? ShaderValueType::Int
                                                                                : ShaderValueType::Uint;
            parameter.offset = static_cast<std::uint32_t>(offset);
            const std::uint32_t element_size = parameter.rows > 1 ? parameter.matrix_stride * 4u : 4u * parameter.columns;
            const std::uint32_t size =
                parameter.array_count > 0 ? parameter.array_stride * (parameter.array_count - 1) + element_size : element_size;
            end = std::max(end, parameter.offset + size);
            block.parameters.push_back(parameter);
        }
        block.size = (end + 15u) / 16u * 16u;
        if (block.size > max_bytes) {
            return Fail(std::string(what) + " takes " + std::to_string(block.size) + " bytes; at most " + std::to_string(max_bytes) +
                        " are allowed");
        }
        block.defaults.assign(block.size, 0);
        return true;
    }
    return Fail(std::string("the reflection compile has no ") + what);
}

// Every 32-bit value of a block, as HLSL names it and as the probe stores it.
struct ProbeValue {
    std::string expression;  // for example kMaterialDefaults.tint[2] or kMaterialDefaults.m[1][3]
    std::uint32_t byte_offset;
};

std::vector<ProbeValue> ProbeValues(const ShaderParameterBlock& block, const std::string& defaults_name) {
    std::vector<ProbeValue> values;
    for (const ShaderParameter& parameter : block.parameters) {
        const std::uint32_t elements = parameter.array_count > 0 ? parameter.array_count : 1u;
        for (std::uint32_t e = 0; e < elements; ++e) {
            std::string base = defaults_name + "." + parameter.name;
            if (parameter.array_count > 0) {
                base += "[" + std::to_string(e) + "]";
            }
            const std::uint32_t element_offset = parameter.offset + e * parameter.array_stride;
            if (parameter.rows > 1) {
                // HLSL's m[row][column]; stored column by column (column-major, as glm).
                for (std::uint32_t column = 0; column < 4; ++column) {
                    for (std::uint32_t row = 0; row < 4; ++row) {
                        values.push_back({base + "[" + std::to_string(row) + "][" + std::to_string(column) + "]",
                                          element_offset + column * parameter.matrix_stride + row * 4u});
                    }
                }
            } else if (parameter.columns > 1) {
                for (std::uint32_t c = 0; c < parameter.columns; ++c) {
                    values.push_back({base + "[" + std::to_string(c) + "]", element_offset + c * 4u});
                }
            } else {
                values.push_back({base, element_offset});
            }
        }
    }
    return values;
}

std::string ProbeStore(const ShaderParameter* parameter, const std::string& expression, std::uint32_t index) {
    const bool is_float = parameter == nullptr || parameter->type == ShaderValueType::Float;
    const bool is_int = parameter != nullptr && parameter->type == ShaderValueType::Int;
    const std::string value = is_float || is_int ? "asuint(" + expression + ")" : "(uint)(" + expression + ")";
    return "    poligon_probe.Store(" + std::to_string(index * 4u) + ", " + value + ");\n";
}

const ShaderParameter* ParameterOf(const ShaderParameterBlock& block, const std::string& expression, const std::string& defaults) {
    for (const ShaderParameter& parameter : block.parameters) {
        const std::string prefix = defaults + "." + parameter.name;
        if (expression.compare(0, prefix.size(), prefix) == 0 &&
            (expression.size() == prefix.size() || expression[prefix.size()] == '[')) {
            return &parameter;
        }
    }
    return nullptr;
}

// Writes `bits` into a block's defaults at `offset`.
void SetDefault(ShaderParameterBlock& block, std::uint32_t offset, std::uint32_t bits) {
    if (offset + 4u <= block.defaults.size()) {
        std::memcpy(block.defaults.data() + offset, &bits, 4);
    }
}

// Every resource a variant's SPIR-V binds must lie within what SDL GPU will be told: in the
// vertex stage textures, storage textures and storage buffers in set 0 and uniform buffers in
// set 1; in the fragment stage sets 2 and 3; in the compute stage sampled textures in set 0,
// written ones in set 1, uniform buffers in set 2. A binding past them is a frame resource that
// a pass does not have (for example a light reached from Surface in the shadow pass).
bool CheckBindings(const ShaderVariant& variant, const fs::path& source) {
    SpirvModule module;
    std::string error;
    if (!module.Parse(variant.spirv, error)) {
        return Fail(error);
    }
    const bool compute = variant.stage == ShaderStage::Compute;
    const std::int64_t resource_set = variant.stage == ShaderStage::Fragment ? 2 : 0;
    const std::int64_t uniform_set = compute ? 2 : variant.stage == ShaderStage::Vertex ? 1 : 3;
    const std::int64_t resources = compute ? variant.sampler_count
                                           : variant.sampler_count + variant.storage_texture_count + variant.storage_buffer_count;
    for (const auto& variable : module.Variables()) {
        const std::int64_t set = module.DescriptorSet(variable.id);
        const std::int64_t binding = module.Binding(variable.id);
        if (set < 0 || binding < 0) {
            continue;
        }
        const bool fits = (set == resource_set && binding < resources) || (set == uniform_set && binding < variant.uniform_buffer_count) ||
                          (compute && set == 1 && binding < variant.storage_texture_count);
        if (!fits) {
            return Fail(source.generic_string() + ": variant " + variant.name + " reads '" + module.Name(variable.id) +
                        "' (set " + std::to_string(set) + ", binding " + std::to_string(binding) +
                        "), which that pass does not bind; the material's code reaches a resource this pass has not");
        }
    }
    return true;
}

struct Built {
    ShaderPackage package;
    std::set<std::string> files;
};

bool BuildMaterial(const Options& options, DxcCompiler& compiler, Built& built) {
    const fs::path source = fs::absolute(options.source).lexically_normal();
    const fs::path work = fs::absolute(options.work).lexically_normal();
    std::error_code error_code;
    fs::create_directories(work, error_code);
    const std::vector<std::string> includes = {HlslPath(options.library), HlslPath(options.internal), HlslPath(source.parent_path())};
    ShaderPackage& package = built.package;
    package.name = options.name;
    package.kind = ShaderPackageKind::Material;

    const auto compile = [&](const fs::path& file, const char* profile, bool spirv, std::vector<std::string> extra,
                             std::vector<std::uint8_t>& code) {
        CompileRequest request;
        request.file = HlslPath(file);
        request.profile = profile;
        request.spirv = spirv;
        request.include_dirs = includes;
        request.extra_arguments = std::move(extra);
        CompileResult result = compiler.Compile(request);
        built.files.insert(result.files.begin(), result.files.end());
        if (!result.messages.empty()) {
            std::fputs(ExplainMessages(result.messages, {HlslPath(work), HlslPath(options.internal)}).c_str(), stderr);
        }
        code = std::move(result.code);
        return result.ok;
    };

    // --- 1: reflection ---
    const fs::path reflect_file = work / "reflect.frag.hlsl";
    WriteText(reflect_file, "// Generated by poligon_shader_tool: what the material declares, for reflection.\n"
                            "#define POLIGON_REFLECTION 1\n"
                            "#include \"" + HlslPath(source) + "\"\n"
                            "cbuffer PoligonReflectedParameters : register(b0, space9) { MaterialParameters poligon_reflected_parameters; };\n"
                            "cbuffer PoligonReflectedDrawData : register(b1, space9) { MaterialDrawData poligon_reflected_draw_data; };\n"
                            "cbuffer PoligonReflectedCustom : register(b2, space9) { MaterialCustom poligon_reflected_custom; };\n"
                            "float4 main() : SV_Target0 { return 0.0; }\n");
    std::vector<std::uint8_t> reflect_code;
    if (!compile(reflect_file, "ps_6_0", true, {"-fspv-preserve-bindings"}, reflect_code)) {
        return Fail(source.generic_string() + ": the material does not compile");
    }
    SpirvModule reflected;
    std::string spirv_error;
    if (!reflected.Parse(reflect_code, spirv_error)) {
        return Fail(spirv_error);
    }
    ShaderParameterBlock custom;
    if (!ReflectBlock(reflected, "PoligonReflectedParameters", "MaterialParameters", kMaxParameterBytes, package.parameters) ||
        !ReflectBlock(reflected, "PoligonReflectedDrawData", "MaterialDrawData", kMaxDrawDataBytes, package.draw_data) ||
        !ReflectBlock(reflected, "PoligonReflectedCustom", "MaterialCustom", 1024, custom)) {
        return false;
    }
    struct FoundTexture {
        std::int64_t order;
        ShaderTexture texture;
    };
    std::vector<FoundTexture> found;
    for (const auto& variable : reflected.Variables()) {
        if (variable.storage_class != kStorageUniformConstant) {
            continue;
        }
        const std::int64_t set = reflected.DescriptorSet(variable.id);
        if (set != kReflectFragmentTextureSet && set != kReflectVertexTextureSet) {
            continue;
        }
        const SpirvType* pointer = reflected.Type(variable.type);
        const SpirvType* type = pointer != nullptr ? reflected.Type(pointer->element) : nullptr;
        if (type != nullptr && type->kind == SpirvType::SampledImage) {
            type = reflected.Type(type->element);
        }
        if (type == nullptr || type->kind != SpirvType::Image) {
            continue;  // the texture's sampler
        }
        ShaderTexture texture;
        texture.name = reflected.Name(variable.id);
        texture.vertex = set == kReflectVertexTextureSet;
        if (type->dim == 1) {
            texture.kind = type->arrayed ? ShaderTextureKind::Texture2DArray : ShaderTextureKind::Texture2D;
        } else if (type->dim == 2 && !type->arrayed) {
            texture.kind = ShaderTextureKind::Texture3D;
        } else if (type->dim == 3 && !type->arrayed) {
            texture.kind = ShaderTextureKind::TextureCube;
        } else {
            return Fail("texture '" + texture.name + "': only Texture2D, Texture2DArray, TextureCube and Texture3D are supported");
        }
        found.push_back({reflected.Binding(variable.id), texture});
    }
    std::sort(found.begin(), found.end(), [](const FoundTexture& a, const FoundTexture& b) { return a.order < b.order; });
    std::uint8_t fragment_slot = 0;
    std::uint8_t vertex_slot = 0;
    for (FoundTexture& entry : found) {
        entry.texture.slot = entry.texture.vertex ? vertex_slot++ : fragment_slot++;
        package.textures.push_back(entry.texture);
    }
    if ((package.flags & kShaderReadsScene) != 0 && fragment_slot >= kMaxMaterialTextures) {
        return Fail("the material declares " + std::to_string(fragment_slot) + " textures; with MATERIAL_READS_SCENE at most " +
                    std::to_string(kMaxMaterialTextures - 1) + " are allowed (the scene's color takes the last slot)");
    }
    if (fragment_slot > kMaxMaterialTextures) {
        return Fail("the material declares " + std::to_string(fragment_slot) + " textures; at most " +
                    std::to_string(kMaxMaterialTextures) + " are allowed (a Texture2DArray counts as one)");
    }
    if (vertex_slot > kMaxVertexTextures) {
        return Fail("the material declares " + std::to_string(vertex_slot) + " vertex textures; at most " +
                    std::to_string(kMaxVertexTextures) + " are allowed");
    }

    // --- 2: the probe ---
    const std::vector<ProbeValue> parameter_values = ProbeValues(package.parameters, "kMaterialDefaults");
    const std::vector<ProbeValue> draw_values = ProbeValues(package.draw_data, "kDrawDataDefaults");
    std::string probe = "// Generated by poligon_shader_tool: the material's switches and defaults as constants.\n"
                        "#define POLIGON_REFLECTION 1\n"
                        "#include \"" + HlslPath(source) + "\"\n"
                        "RWByteAddressBuffer poligon_probe : register(u0);\n"
                        "[numthreads(1, 1, 1)] void main() {\n"
                        "    poligon_probe.Store(0, (uint)POLIGON_SHADER_CONTRACT_VERSION_MAJOR);\n"
                        "    poligon_probe.Store(4, (uint)POLIGON_SHADER_CONTRACT_VERSION_MINOR);\n"
                        "    poligon_probe.Store(8, (uint)(MATERIAL_PATHS));\n"
                        "    uint flags = 0u;\n";
    const std::pair<const char*, std::uint32_t> switches[] = {
        {"MATERIAL_HAS_VERTEX", kShaderHasVertex}, {"MATERIAL_HAS_LIGHT", kShaderHasLight},
        {"MATERIAL_HAS_AMBIENT", kShaderHasAmbient}, {"MATERIAL_BLEND", kShaderBlend},
        {"MATERIAL_READS_SCENE", kShaderReadsScene}, {"MATERIAL_VERTEX_EXTRA", kShaderVertexExtra},
        {"MATERIAL_OWN_FOG", kShaderOwnFog}, {"MATERIAL_HAS_SURFACE", kShaderHasSurface},
        {"MATERIAL_BLEND_OPTIONAL", kShaderBlendOptional}, {"MATERIAL_HAS_WATER", kShaderHasWater},
        {"MATERIAL_HAS_CUSTOM", kShaderHasCustom}};
    for (const auto& [switch_name, bit] : switches) {
        probe += std::string("#ifdef ") + switch_name + "\n    flags |= " + std::to_string(bit) + "u;\n#endif\n";
    }
    probe += "    poligon_probe.Store(12, flags);\n";
    std::uint32_t index = 4;
    for (const ProbeValue& value : parameter_values) {
        probe += ProbeStore(ParameterOf(package.parameters, value.expression, "kMaterialDefaults"), value.expression, index++);
    }
    for (const ProbeValue& value : draw_values) {
        probe += ProbeStore(ParameterOf(package.draw_data, value.expression, "kDrawDataDefaults"), value.expression, index++);
    }
    probe += "}\n";
    const fs::path probe_file = work / "probe.comp.hlsl";
    WriteText(probe_file, probe);
    std::vector<std::uint8_t> probe_code;
    if (!compile(probe_file, "cs_6_0", true, {}, probe_code)) {
        return Fail(source.generic_string() + ": the material's switches or defaults (kMaterialDefaults, kDrawDataDefaults) are "
                                              "not constants the compiler can work out");
    }
    SpirvModule probed;
    if (!probed.Parse(probe_code, spirv_error)) {
        return Fail(spirv_error);
    }
    std::uint32_t probe_variable = 0;
    for (const auto& variable : probed.Variables()) {
        if (probed.Name(variable.id) == "poligon_probe") {
            probe_variable = variable.id;
        }
    }
    const std::map<std::uint32_t, std::uint32_t> stored = probed.ConstantStores(probe_variable);
    const auto read = [&](std::uint32_t slot, std::uint32_t& value) {
        const auto found_value = stored.find(slot);
        if (found_value == stored.end()) {
            return false;
        }
        value = found_value->second;
        return true;
    };
    if (!read(0, package.contract_major) || !read(1, package.contract_minor) || !read(2, package.paths) || !read(3, package.flags)) {
        return Fail(source.generic_string() + ": MATERIAL_PATHS or a switch is not a constant");
    }
    if (package.contract_major != kShaderContractMajor) {
        return Fail(source.generic_string() + ": built against shader contract " + std::to_string(package.contract_major) +
                    ", this engine has " + std::to_string(kShaderContractMajor));
    }
    index = 4;
    for (const ProbeValue& value : parameter_values) {
        std::uint32_t bits = 0;
        if (!read(index++, bits)) {
            return Fail(source.generic_string() + ": " + value.expression + " is not a constant the compiler can work out");
        }
        SetDefault(package.parameters, value.byte_offset, bits);
    }
    for (const ProbeValue& value : draw_values) {
        std::uint32_t bits = 0;
        if (!read(index++, bits)) {
            return Fail(source.generic_string() + ": " + value.expression + " is not a constant the compiler can work out");
        }
        SetDefault(package.draw_data, value.byte_offset, bits);
    }
    if ((package.paths & kShaderPathImpostor) != 0 && (package.paths & kShaderPathInstanced) == 0) {
        return Fail(source.generic_string() + ": MATERIAL_PATH_IMPOSTOR needs MATERIAL_PATH_INSTANCED (impostors are baked from it)");
    }
    if ((package.flags & kShaderReadsScene) != 0 && (package.flags & kShaderBlend) == 0) {
        return Fail(source.generic_string() + ": MATERIAL_READS_SCENE is for blended materials (MATERIAL_BLEND)");
    }
    if ((package.paths & kShaderPathTerrain) != 0) {
        if ((package.flags & kShaderBlend) != 0) {
            return Fail(source.generic_string() + ": MATERIAL_PATH_TERRAIN cannot be blended (MATERIAL_BLEND): the ground is solid");
        }
        if (fragment_slot > kMaxTerrainPathTextures) {
            return Fail(source.generic_string() + ": the material declares " + std::to_string(fragment_slot) +
                        " textures; with MATERIAL_PATH_TERRAIN at most " + std::to_string(kMaxTerrainPathTextures) +
                        " are allowed (the land's color takes slot 4 and the terrain's own slots 5 to 7)");
        }
    }
    if ((package.paths & kShaderPathWater) != 0) {
        if ((package.flags & kShaderBlend) != 0) {
            return Fail(source.generic_string() + ": MATERIAL_PATH_WATER cannot be blended (MATERIAL_BLEND): water is drawn over "
                                                  "the scene by its own pass");
        }
        if (fragment_slot > kMaxWaterPathTextures) {
            return Fail(source.generic_string() + ": the material declares " + std::to_string(fragment_slot) +
                        " textures; with MATERIAL_PATH_WATER at most " + std::to_string(kMaxWaterPathTextures) +
                        " are allowed (the water's own take slots 6 and 7)");
        }
    }
    if ((package.flags & kShaderHasWater) != 0 && (package.paths & kShaderPathWater) == 0) {
        return Fail(source.generic_string() + ": MATERIAL_HAS_WATER without MATERIAL_PATH_WATER in MATERIAL_PATHS");
    }
    // Impostors keep MaterialCustom in a third picture, read in slot 7: two values of 0 to 1 (its
    // other two are the engine's: the share of the material's own parts and translucent).
    const bool impostor_custom = (package.paths & kShaderPathImpostor) != 0 && (package.flags & kShaderHasCustom) != 0;
    std::string pack = "float4 PoligonPackCustom(MaterialCustom custom) {\n    float4 packed = float4(0.0, 0.0, 0.0, 0.0);\n";
    std::string unpack = "MaterialCustom PoligonUnpackCustom(float4 packed) {\n    MaterialCustom custom = (MaterialCustom)0;\n";
    if (impostor_custom) {
        if (fragment_slot > kMaxMaterialTextures - 1) {
            return Fail(source.generic_string() + ": the material declares " + std::to_string(fragment_slot) +
                        " textures; with MATERIAL_HAS_CUSTOM and MATERIAL_PATH_IMPOSTOR at most " +
                        std::to_string(kMaxMaterialTextures - 1) + " are allowed (the impostor's custom picture takes slot 7)");
        }
        const char* lanes = "xyzw";
        int lane = 0;
        for (const ShaderParameter& member : custom.parameters) {
            if (member.type != ShaderValueType::Float || member.rows != 1 || member.array_count != 0 || lane + member.columns > 2) {
                return Fail(source.generic_string() + ": with MATERIAL_PATH_IMPOSTOR, MaterialCustom holds at most two floats "
                                                      "(float or float2 members, 0 to 1), which impostors keep in a third picture; '" +
                            member.name + "' does not fit");
            }
            const std::string target = std::string(lanes + lane, lanes + lane + member.columns);
            const std::string source_lanes = member.columns == 1 ? "" : "." + std::string(lanes, lanes + member.columns);
            pack += "    packed." + target + " = custom." + member.name + ";\n";
            unpack += "    custom." + member.name + " = packed." + target + source_lanes + ";\n";
            lane += member.columns;
        }
    }
    pack += "    return packed;\n}\n";
    unpack += "    return custom;\n}\n";
    const std::string custom_functions =
        "// Generated: MaterialCustom in the impostor's third picture (docs/en/shaders.md, Impostors).\n" + pack + unpack;

    // --- 3: the variants ---
    std::string slots;
    for (const ShaderTexture& texture : package.textures) {
        const std::string slot = std::to_string(texture.slot);
        slots += "#define POLIGON_TEXTURE_SLOT_" + texture.name + " " + slot + "\n";
        slots += "#define POLIGON_TEXTURE_T_" + texture.name + " t" + slot + "\n";
        slots += "#define POLIGON_TEXTURE_S_" + texture.name + " s" + slot + "\n";
    }
    const bool always_blended = (package.flags & kShaderBlend) != 0;
    const bool may_blend = always_blended || (package.flags & kShaderBlendOptional) != 0;
    for (const VariantTemplate& entry : kVariants) {
        const bool wanted_by_blend = entry.blend == BlendUse::Any || (entry.blend == BlendUse::Opaque && !always_blended) ||
                                     (entry.blend == BlendUse::Blend && may_blend);
        if ((entry.paths & package.paths) == 0 || !wanted_by_blend) {
            continue;
        }
        const std::string variant_name = entry.name;
        std::string text = "// Generated by poligon_shader_tool for " + options.name + ": variant " + variant_name + ".\n";
        text += "#define POLIGON_VARIANT_" + Upper(variant_name) + " 1\n";
        text += entry.stage == ShaderStage::Vertex ? "#define POLIGON_STAGE_VERTEX 1\n" : "#define POLIGON_STAGE_FRAGMENT 1\n";
        text += entry.defines;
        text += slots;
        text += "#include \"" + HlslPath(source) + "\"\n";
        if (entry.stage == ShaderStage::Fragment) {
            text += custom_functions;  // the bake and impostors, and the debug view LightCustom
        }
        text += std::string("#include \"") + entry.entry + "\"\n";
        const fs::path file = work / (variant_name + ".hlsl");
        WriteText(file, text);
        ShaderVariant variant;
        variant.name = variant_name;
        variant.stage = entry.stage;
        variant.sampler_count = entry.samplers;
        variant.storage_texture_count = entry.storage_textures;
        variant.storage_buffer_count = entry.storage_buffers;
        variant.uniform_buffer_count = entry.uniform_buffers;
        const char* profile = entry.stage == ShaderStage::Vertex ? "vs_6_0" : entry.stage == ShaderStage::Fragment ? "ps_6_0" : "cs_6_0";
        if (!compile(file, profile, false, {}, variant.dxil) || !compile(file, profile, true, {}, variant.spirv)) {
            return Fail(source.generic_string() + ": variant " + variant_name + " does not compile");
        }
        if (!CheckBindings(variant, source)) {
            return false;
        }
        package.variants.push_back(std::move(variant));
    }
    return true;
}

// A render pass shader (docs/en/shaders.md, Level 3): the same three steps as a material, with
// the pass's own switches and one variant per stage of its kind.
bool BuildPass(const Options& options, DxcCompiler& compiler, Built& built) {
    const fs::path source = fs::absolute(options.source).lexically_normal();
    const fs::path work = fs::absolute(options.work).lexically_normal();
    std::error_code error_code;
    fs::create_directories(work, error_code);
    const std::vector<std::string> includes = {HlslPath(options.library), HlslPath(options.internal), HlslPath(source.parent_path())};
    ShaderPackage& package = built.package;
    package.name = options.name;
    package.kind = ShaderPackageKind::RenderPass;

    const auto compile = [&](const fs::path& file, const char* profile, bool spirv, std::vector<std::string> extra,
                             std::vector<std::uint8_t>& code) {
        CompileRequest request;
        request.file = HlslPath(file);
        request.profile = profile;
        request.spirv = spirv;
        request.include_dirs = includes;
        request.extra_arguments = std::move(extra);
        CompileResult result = compiler.Compile(request);
        built.files.insert(result.files.begin(), result.files.end());
        if (!result.messages.empty()) {
            std::fputs(ExplainMessages(result.messages, {HlslPath(work), HlslPath(options.internal)}).c_str(), stderr);
        }
        code = std::move(result.code);
        return result.ok;
    };

    // --- 1: reflection ---
    const fs::path reflect_file = work / "reflect.frag.hlsl";
    WriteText(reflect_file, "// Generated by poligon_shader_tool: what the pass declares, for reflection.\n"
                            "#define POLIGON_REFLECTION 1\n"
                            "#include \"" + HlslPath(source) + "\"\n"
                            "cbuffer PoligonReflectedParameters : register(b0, space9) { PassParameters poligon_reflected_parameters; };\n"
                            "float4 main() : SV_Target0 { return 0.0; }\n");
    std::vector<std::uint8_t> reflect_code;
    if (!compile(reflect_file, "ps_6_0", true, {"-fspv-preserve-bindings"}, reflect_code)) {
        return Fail(source.generic_string() + ": the pass does not compile");
    }
    SpirvModule reflected;
    std::string spirv_error;
    if (!reflected.Parse(reflect_code, spirv_error)) {
        return Fail(spirv_error);
    }
    if (!ReflectBlock(reflected, "PoligonReflectedParameters", "PassParameters", kMaxPassParameterBytes, package.parameters)) {
        return false;
    }
    struct FoundTexture {
        std::int64_t order;
        ShaderTexture texture;
    };
    std::vector<FoundTexture> found;
    for (const auto& variable : reflected.Variables()) {
        if (variable.storage_class != kStorageUniformConstant) {
            continue;
        }
        const std::int64_t set = reflected.DescriptorSet(variable.id);
        if (set != kReflectFragmentTextureSet && set != kReflectStorageTextureSet) {
            continue;
        }
        const SpirvType* pointer = reflected.Type(variable.type);
        const SpirvType* type = pointer != nullptr ? reflected.Type(pointer->element) : nullptr;
        if (type != nullptr && type->kind == SpirvType::SampledImage) {
            type = reflected.Type(type->element);
        }
        if (type == nullptr || type->kind != SpirvType::Image) {
            continue;  // a texture's sampler
        }
        ShaderTexture texture;
        texture.name = reflected.Name(variable.id);
        if (set == kReflectStorageTextureSet) {
            if (type->dim != 1 || type->arrayed) {
                return Fail("storage texture '" + texture.name + "': only RWTexture2D is supported");
            }
            texture.kind = ShaderTextureKind::StorageTexture2D;
        } else if (type->dim == 1) {
            texture.kind = type->arrayed ? ShaderTextureKind::Texture2DArray : ShaderTextureKind::Texture2D;
        } else if (type->dim == 2 && !type->arrayed) {
            texture.kind = ShaderTextureKind::Texture3D;
        } else if (type->dim == 3 && !type->arrayed) {
            texture.kind = ShaderTextureKind::TextureCube;
        } else {
            return Fail("texture '" + texture.name + "': only Texture2D, Texture2DArray, TextureCube and Texture3D are supported");
        }
        found.push_back({reflected.Binding(variable.id), texture});
    }
    std::sort(found.begin(), found.end(), [](const FoundTexture& a, const FoundTexture& b) { return a.order < b.order; });
    std::uint8_t sampled_slot = 0;
    std::uint8_t storage_slot = 0;
    for (FoundTexture& entry : found) {
        entry.texture.slot = entry.texture.kind == ShaderTextureKind::StorageTexture2D ? storage_slot++ : sampled_slot++;
        package.textures.push_back(entry.texture);
    }
    if (sampled_slot > kMaxPassTextures) {
        return Fail("the pass declares " + std::to_string(sampled_slot) + " textures; at most " + std::to_string(kMaxPassTextures) +
                    " are allowed");
    }
    if (storage_slot > kMaxPassStorageTextures) {
        return Fail("the pass declares " + std::to_string(storage_slot) + " storage textures; at most " +
                    std::to_string(kMaxPassStorageTextures) + " are allowed");
    }

    // --- 2: the probe ---
    const std::vector<ProbeValue> parameter_values = ProbeValues(package.parameters, "kPassDefaults");
    std::string probe = "// Generated by poligon_shader_tool: the pass's switches and defaults as constants.\n"
                        "#define POLIGON_REFLECTION 1\n"
                        "#include \"" + HlslPath(source) + "\"\n"
                        "RWByteAddressBuffer poligon_probe : register(u0);\n"
                        "[numthreads(1, 1, 1)] void main() {\n"
                        "    poligon_probe.Store(0, (uint)POLIGON_SHADER_CONTRACT_VERSION_MAJOR);\n"
                        "    poligon_probe.Store(4, (uint)POLIGON_SHADER_CONTRACT_VERSION_MINOR);\n"
                        "    poligon_probe.Store(8, (uint)(PASS_KIND));\n"
                        "    uint flags = 0u;\n"
                        "#ifdef PASS_WRITES_DEPTH\n"
                        "    flags |= " + std::to_string(kShaderPassWritesDepth) + "u;\n"
                        "#endif\n"
                        "    poligon_probe.Store(12, flags);\n"
                        "    poligon_probe.Store(16, (uint)(PASS_THREADS_X));\n"
                        "    poligon_probe.Store(20, (uint)(PASS_THREADS_Y));\n"
                        "    poligon_probe.Store(24, (uint)(PASS_THREADS_Z));\n";
    std::uint32_t index = 8;
    for (const ProbeValue& value : parameter_values) {
        probe += ProbeStore(ParameterOf(package.parameters, value.expression, "kPassDefaults"), value.expression, index++);
    }
    probe += "}\n";
    const fs::path probe_file = work / "probe.comp.hlsl";
    WriteText(probe_file, probe);
    std::vector<std::uint8_t> probe_code;
    if (!compile(probe_file, "cs_6_0", true, {}, probe_code)) {
        return Fail(source.generic_string() + ": the pass's switches or defaults (kPassDefaults) are not constants the compiler "
                                              "can work out");
    }
    SpirvModule probed;
    if (!probed.Parse(probe_code, spirv_error)) {
        return Fail(spirv_error);
    }
    std::uint32_t probe_variable = 0;
    for (const auto& variable : probed.Variables()) {
        if (probed.Name(variable.id) == "poligon_probe") {
            probe_variable = variable.id;
        }
    }
    const std::map<std::uint32_t, std::uint32_t> stored = probed.ConstantStores(probe_variable);
    const auto read = [&](std::uint32_t slot, std::uint32_t& value) {
        const auto found_value = stored.find(slot);
        if (found_value == stored.end()) {
            return false;
        }
        value = found_value->second;
        return true;
    };
    std::uint32_t threads[3] = {1, 1, 1};
    if (!read(0, package.contract_major) || !read(1, package.contract_minor) || !read(2, package.paths) || !read(3, package.flags) ||
        !read(4, threads[0]) || !read(5, threads[1]) || !read(6, threads[2])) {
        return Fail(source.generic_string() + ": PASS_KIND, PASS_THREADS_* or a switch is not a constant");
    }
    if (package.contract_major != kShaderContractMajor) {
        return Fail(source.generic_string() + ": built against shader contract " + std::to_string(package.contract_major) +
                    ", this engine has " + std::to_string(kShaderContractMajor));
    }
    const std::uint32_t kind = package.paths;
    if (kind != kShaderPassFullscreen && kind != kShaderPassMesh && kind != kShaderPassCompute) {
        return Fail(source.generic_string() + ": PASS_KIND must be PASS_KIND_FULLSCREEN, PASS_KIND_MESH or PASS_KIND_COMPUTE");
    }
    if ((package.flags & kShaderPassWritesDepth) != 0 && kind != kShaderPassMesh) {
        return Fail(source.generic_string() + ": PASS_WRITES_DEPTH is for mesh passes (PASS_KIND_MESH)");
    }
    if (storage_slot > 0 && kind != kShaderPassCompute) {
        return Fail(source.generic_string() + ": storage textures (POLIGON_PASS_STORAGE_TEXTURE) are for compute passes");
    }
    if (kind == kShaderPassCompute && (threads[0] == 0 || threads[1] == 0 || threads[2] == 0 ||
                                       threads[0] * threads[1] * threads[2] > 1024)) {
        return Fail(source.generic_string() + ": PASS_THREADS_X * Y * Z must be from 1 to 1024");
    }
    index = 8;
    for (const ProbeValue& value : parameter_values) {
        std::uint32_t bits = 0;
        if (!read(index++, bits)) {
            return Fail(source.generic_string() + ": " + value.expression + " is not a constant the compiler can work out");
        }
        SetDefault(package.parameters, value.byte_offset, bits);
    }

    // --- 3: the stages ---
    std::string slots;
    for (const ShaderTexture& texture : package.textures) {
        const std::string slot = std::to_string(texture.slot);
        slots += "#define POLIGON_TEXTURE_SLOT_" + texture.name + " " + slot + "\n";
        if (texture.kind == ShaderTextureKind::StorageTexture2D) {
            slots += "#define POLIGON_TEXTURE_U_" + texture.name + " u" + slot + "\n";
        } else {
            slots += "#define POLIGON_TEXTURE_T_" + texture.name + " t" + slot + "\n";
            slots += "#define POLIGON_TEXTURE_S_" + texture.name + " s" + slot + "\n";
        }
    }
    struct Stage {
        const char* name;
        ShaderStage stage;
        const char* entry;
        const char* define;
        const char* profile;
    };
    std::vector<Stage> stages;
    if (kind == kShaderPassMesh) {
        stages.push_back({"vertex", ShaderStage::Vertex, "entry_pass_vertex.hlsli", "POLIGON_STAGE_VERTEX", "vs_6_0"});
    }
    if (kind == kShaderPassCompute) {
        stages.push_back({"compute", ShaderStage::Compute, "entry_pass_compute.hlsli", "POLIGON_STAGE_COMPUTE", "cs_6_0"});
    } else {
        stages.push_back({"fragment", ShaderStage::Fragment, "entry_pass_fragment.hlsli", "POLIGON_STAGE_FRAGMENT", "ps_6_0"});
    }
    for (const Stage& stage : stages) {
        std::string text = "// Generated by poligon_shader_tool for " + options.name + ": stage " + stage.name + ".\n";
        text += std::string("#define ") + stage.define + " 1\n";
        text += slots;
        text += "#include \"" + HlslPath(source) + "\"\n";
        text += std::string("#include \"") + stage.entry + "\"\n";
        const fs::path file = work / (std::string(stage.name) + ".hlsl");
        WriteText(file, text);
        ShaderVariant variant;
        variant.name = stage.name;
        variant.stage = stage.stage;
        variant.sampler_count = stage.stage == ShaderStage::Vertex ? 0u : sampled_slot;
        variant.storage_texture_count = stage.stage == ShaderStage::Compute ? storage_slot : 0u;
        variant.storage_buffer_count = stage.stage == ShaderStage::Vertex ? 1u : 0u;
        variant.uniform_buffer_count = 2;
        if (stage.stage == ShaderStage::Compute) {
            std::copy(std::begin(threads), std::end(threads), std::begin(variant.threads));
        }
        if (!compile(file, stage.profile, false, {}, variant.dxil) || !compile(file, stage.profile, true, {}, variant.spirv)) {
            return Fail(source.generic_string() + ": stage " + stage.name + " does not compile");
        }
        if (!CheckBindings(variant, source)) {
            return false;
        }
        if (stage.stage == ShaderStage::Fragment) {
            // The pass's outputs: DXC names each SV_Target output "out.var.SV_TargetN".
            SpirvModule module;
            if (!module.Parse(variant.spirv, spirv_error)) {
                return Fail(spirv_error);
            }
            std::uint32_t outputs = 0;
            for (const auto& variable : module.Variables()) {
                if (variable.storage_class == kStorageOutput && module.Name(variable.id).rfind("out.var.SV_Target", 0) == 0) {
                    ++outputs;
                }
            }
            if (outputs == 0 || outputs > kMaxPassOutputs) {
                return Fail(source.generic_string() + ": PassOutput must hold 1 to " + std::to_string(kMaxPassOutputs) +
                            " outputs (SV_Target0 and on); it holds " + std::to_string(outputs));
            }
            package.flags |= outputs << kShaderPassOutputShift;
        }
        package.variants.push_back(std::move(variant));
    }
    return true;
}

bool WriteDepfile(const fs::path& depfile, const fs::path& output, const std::set<std::string>& files) {
    // Make's syntax: spaces in paths are escaped with a backslash.
    const auto escape = [](std::string path) {
        std::string escaped;
        for (char c : path) {
            if (c == ' ') {
                escaped += '\\';
            }
            escaped += c;
        }
        return escaped;
    };
    std::string text = escape(fs::absolute(output).lexically_normal().generic_string()) + ":";
    for (const std::string& file : files) {
        text += " \\\n  " + escape(file);
    }
    text += "\n";
    return WriteText(depfile, text);
}

int Usage() {
    std::fprintf(stderr,
                 "usage: poligon_shader_tool material|pass SOURCE OUTPUT --name NAME --library DIR --internal DIR [--work DIR] "
                 "[--depfile FILE] [--dxc DIR]\n");
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        const auto value = [&](std::string& target) {
            if (i + 1 >= argc) {
                return false;
            }
            target = argv[++i];
            return true;
        };
        if (argument == "--name") {
            if (!value(options.name)) return Usage();
        } else if (argument == "--library") {
            if (!value(options.library)) return Usage();
        } else if (argument == "--internal") {
            if (!value(options.internal)) return Usage();
        } else if (argument == "--work") {
            if (!value(options.work)) return Usage();
        } else if (argument == "--depfile") {
            if (!value(options.depfile)) return Usage();
        } else if (argument == "--dxc") {
            if (!value(options.dxc)) return Usage();
        } else if (argument.rfind("--", 0) == 0) {
            return Usage();
        } else {
            positional.push_back(argument);
        }
    }
    if (positional.size() != 3 || (positional[0] != "material" && positional[0] != "pass") || options.name.empty() || options.library.empty() ||
        options.internal.empty()) {
        return Usage();
    }
    options.mode = positional[0];
    options.source = positional[1];
    options.output = positional[2];
    if (options.work.empty()) {
        options.work = (fs::path(options.output).parent_path() / (fs::path(options.output).stem().string() + "_variants")).string();
    }

    std::string dxc_error;
    DxcCompiler compiler(options.dxc, dxc_error);
    if (!compiler.IsReady()) {
        std::fprintf(stderr, "poligon_shader_tool: %s\n", dxc_error.c_str());
        return 1;
    }
    Built built;
    if (!(options.mode == "pass" ? BuildPass(options, compiler, built) : BuildMaterial(options, compiler, built))) {
        return 1;
    }
    const std::vector<std::uint8_t> bytes = WriteShaderPackage(built.package);
    {
        std::ofstream file(options.output, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file) {
            std::fprintf(stderr, "poligon_shader_tool: cannot write %s\n", options.output.c_str());
            return 1;
        }
    }
    if (!options.depfile.empty() && !WriteDepfile(options.depfile, options.output, built.files)) {
        std::fprintf(stderr, "poligon_shader_tool: cannot write %s\n", options.depfile.c_str());
        return 1;
    }
    return 0;
}
