// The shader package format (poligon/render/shader_package.h). Also compiled into
// poligon_shader_tool, which writes packages, so it uses nothing outside this file but the
// inline readers and writers of binary_io.h.

#include "poligon/render/shader_package.h"

#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

// The first bytes of every package, then the format's own version (not the contract's).
constexpr char kShaderPackageHeader[] = "poligon-shader\n";
constexpr std::uint32_t kShaderPackageFormat = 1;

void WriteBlock(BinaryWriter& writer, const ShaderParameterBlock& block) {
    writer.Raw(block.size);
    writer.Raw(static_cast<std::uint32_t>(block.parameters.size()));
    for (const ShaderParameter& parameter : block.parameters) {
        writer.String(parameter.name);
        writer.Raw(parameter.type);
        writer.Raw(parameter.rows);
        writer.Raw(parameter.columns);
        writer.Raw(parameter.array_count);
        writer.Raw(parameter.offset);
        writer.Raw(parameter.array_stride);
        writer.Raw(parameter.matrix_stride);
    }
    writer.Array(block.defaults);
}

bool ReadBlock(BinaryReader& reader, ShaderParameterBlock& block) {
    std::uint32_t count = 0;
    if (!reader.Raw(block.size) || !reader.Raw(count) || count > 4096) {
        return false;
    }
    block.parameters.resize(count);
    for (ShaderParameter& parameter : block.parameters) {
        if (!reader.String(parameter.name) || !reader.Raw(parameter.type) || !reader.Raw(parameter.rows) ||
            !reader.Raw(parameter.columns) || !reader.Raw(parameter.array_count) || !reader.Raw(parameter.offset) ||
            !reader.Raw(parameter.array_stride) || !reader.Raw(parameter.matrix_stride)) {
            return false;
        }
    }
    return reader.Array(block.defaults) && block.defaults.size() == block.size;
}

} // namespace

const ShaderVariant* ShaderPackage::FindVariant(const std::string& variant_name) const {
    for (const ShaderVariant& variant : variants) {
        if (variant.name == variant_name) {
            return &variant;
        }
    }
    return nullptr;
}

const ShaderParameter* ShaderPackage::FindParameter(const std::string& parameter_name) const {
    for (const ShaderParameter& parameter : parameters.parameters) {
        if (parameter.name == parameter_name) {
            return &parameter;
        }
    }
    return nullptr;
}

const ShaderTexture* ShaderPackage::FindTexture(const std::string& texture_name) const {
    for (const ShaderTexture& texture : textures) {
        if (texture.name == texture_name) {
            return &texture;
        }
    }
    return nullptr;
}

std::vector<std::uint8_t> WriteShaderPackage(const ShaderPackage& package) {
    BinaryWriter writer;
    writer.data.insert(writer.data.end(), kShaderPackageHeader, kShaderPackageHeader + sizeof(kShaderPackageHeader) - 1);
    writer.Raw(kShaderPackageFormat);
    writer.Raw(package.contract_major);
    writer.Raw(package.contract_minor);
    writer.String(package.name);
    writer.Raw(package.kind);
    writer.Raw(package.flags);
    writer.Raw(package.paths);
    WriteBlock(writer, package.parameters);
    WriteBlock(writer, package.draw_data);
    writer.Raw(static_cast<std::uint32_t>(package.textures.size()));
    for (const ShaderTexture& texture : package.textures) {
        writer.String(texture.name);
        writer.Raw(texture.kind);
        writer.Raw(texture.slot);
        writer.Raw(static_cast<std::uint8_t>(texture.vertex ? 1 : 0));
    }
    writer.Raw(static_cast<std::uint32_t>(package.variants.size()));
    for (const ShaderVariant& variant : package.variants) {
        writer.String(variant.name);
        writer.Raw(variant.stage);
        writer.Raw(variant.sampler_count);
        writer.Raw(variant.storage_texture_count);
        writer.Raw(variant.storage_buffer_count);
        writer.Raw(variant.uniform_buffer_count);
        writer.Raw(variant.threads);
        writer.Array(variant.dxil);
        writer.Array(variant.spirv);
    }
    return writer.data;
}

bool ParseShaderPackage(const std::uint8_t* data, size_t size, ShaderPackage& package, std::string& error) {
    package = ShaderPackage{};
    BinaryReader reader(data, size);
    std::uint32_t format = 0;
    if (!reader.Header(kShaderPackageHeader) || !reader.Raw(format)) {
        error = "not a shader package";
        return false;
    }
    if (format != kShaderPackageFormat) {
        error = "shader package format " + std::to_string(format) + ", this engine reads " + std::to_string(kShaderPackageFormat);
        return false;
    }
    if (!reader.Raw(package.contract_major) || !reader.Raw(package.contract_minor) || !reader.String(package.name)) {
        error = "shader package cut short";
        return false;
    }
    if (package.contract_major != kShaderContractMajor) {
        error = "shader package '" + package.name + "' was built for shader contract " + std::to_string(package.contract_major) +
                "." + std::to_string(package.contract_minor) + ", this engine has " + std::to_string(kShaderContractMajor) + "." +
                std::to_string(kShaderContractMinor);
        return false;
    }
    std::uint32_t texture_count = 0;
    if (!reader.Raw(package.kind) || !reader.Raw(package.flags) || !reader.Raw(package.paths) ||
        !ReadBlock(reader, package.parameters) || !ReadBlock(reader, package.draw_data) || !reader.Raw(texture_count) ||
        texture_count > 64) {
        error = "shader package '" + package.name + "' is damaged";
        return false;
    }
    package.textures.resize(texture_count);
    for (ShaderTexture& texture : package.textures) {
        std::uint8_t vertex = 0;
        if (!reader.String(texture.name) || !reader.Raw(texture.kind) || !reader.Raw(texture.slot) || !reader.Raw(vertex)) {
            error = "shader package '" + package.name + "' is damaged";
            return false;
        }
        texture.vertex = vertex != 0;
        // Since contract 1.3 the terrain path's slot 4 holds the land's color: a package built before with
        // a fifth texture there would read the wrong picture.
        if ((package.paths & kShaderPathTerrain) != 0 && !texture.vertex && texture.slot >= 4 && texture.kind != ShaderTextureKind::StorageTexture2D) {
            error = "shader package '" + package.name + "' gives the terrain path a fifth texture (slot 4), which holds the land's color since shader "
                    "contract 1.3: at most four; build it again";
            return false;
        }
    }
    std::uint32_t variant_count = 0;
    if (!reader.Raw(variant_count) || variant_count > 1024) {
        error = "shader package '" + package.name + "' is damaged";
        return false;
    }
    package.variants.resize(variant_count);
    for (ShaderVariant& variant : package.variants) {
        if (!reader.String(variant.name) || !reader.Raw(variant.stage) || !reader.Raw(variant.sampler_count) ||
            !reader.Raw(variant.storage_texture_count) || !reader.Raw(variant.storage_buffer_count) ||
            !reader.Raw(variant.uniform_buffer_count) || !reader.Raw(variant.threads) || !reader.Array(variant.dxil) ||
            !reader.Array(variant.spirv)) {
            error = "shader package '" + package.name + "' is damaged";
            return false;
        }
    }
    return true;
}

std::string ShaderValueTypeName(const ShaderParameter& parameter) {
    std::string name = parameter.type == ShaderValueType::Float ? "float" : parameter.type == ShaderValueType::Int ? "int" : "uint";
    if (parameter.rows > 1) {
        name += std::to_string(parameter.rows) + "x" + std::to_string(parameter.columns);
    } else if (parameter.columns > 1) {
        name += std::to_string(parameter.columns);
    }
    if (parameter.array_count > 0) {
        name += "[" + std::to_string(parameter.array_count) + "]";
    }
    return name;
}

} // namespace poligon
