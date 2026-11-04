// Setting a material shader's parameters, textures and draw data by name (Material in
// poligon/render/renderer.h), checked against what the shader's package declares.

#include <algorithm>
#include <cstring>
#include <memory>

#include "poligon/render/renderer.h"
#include "../renderer/renderer_internal.h"

namespace poligon {

namespace {

// The values to change: copied first when another Material shares them.
MaterialShaderValues& Writable(std::shared_ptr<const MaterialShaderValues>& values) {
    if (values == nullptr) {
        values = std::make_shared<MaterialShaderValues>();
    } else if (values.use_count() > 1) {
        values = std::make_shared<MaterialShaderValues>(*values);
    }
    return const_cast<MaterialShaderValues&>(*values);
}

void Report(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
}

// What a value given from C++ is: its type and how many rows and columns.
struct GivenValue {
    ShaderValueType type;
    int rows;
    int columns;
    const void* data;
};

std::string GivenName(const GivenValue& value) {
    ShaderParameter as_parameter;
    as_parameter.type = value.type;
    as_parameter.rows = static_cast<std::uint8_t>(value.rows);
    as_parameter.columns = static_cast<std::uint8_t>(value.columns);
    return ShaderValueTypeName(as_parameter);
}

const ShaderParameter* FindIn(const ShaderParameterBlock& block, const char* name) {
    for (const ShaderParameter& parameter : block.parameters) {
        if (parameter.name == name) {
            return &parameter;
        }
    }
    return nullptr;
}

bool CopyValue(const ShaderParameter& parameter_ref, std::uint8_t* bytes, size_t byte_count, int index, const GivenValue& value,
               std::uint64_t* written_words);

// The member of `block` that `name` with `value` (element `index` of an array, or -1) may be
// written to, or nullptr and `error`.
const ShaderParameter* CheckValue(const ShaderPackage& package, bool draw_data, const char* name, int index, const GivenValue& value,
                                  std::string* error) {
    const ShaderParameterBlock& block = draw_data ? package.draw_data : package.parameters;
    const ShaderParameter* parameter = FindIn(block, name);
    const char* what = draw_data ? "MaterialDrawData" : "MaterialParameters";
    if (parameter == nullptr) {
        Report(error, "material shader '" + package.name + "' has no " + what + " member '" + name + "'");
        return nullptr;
    }
    if (parameter->type != value.type || parameter->rows != value.rows || parameter->columns != value.columns) {
        Report(error, "material shader '" + package.name + "': '" + name + "' is " + ShaderValueTypeName(*parameter) + ", given " +
                          GivenName(value));
        return nullptr;
    }
    if ((index >= 0) != (parameter->array_count > 0) || (index >= 0 && static_cast<std::uint32_t>(index) >= parameter->array_count)) {
        Report(error, "material shader '" + package.name + "': '" + name + "' is " + ShaderValueTypeName(*parameter) +
                          (index >= 0 ? ", element " + std::to_string(index) + " given" : ", set it element by element"));
        return nullptr;
    }
    return parameter;
}

// Writes `value` into `bytes` where the block keeps `name` (element `index` of an array, or -1).
bool WriteValue(const MaterialShaderHandle& shader, bool draw_data, std::shared_ptr<const MaterialShaderValues>& values,
                const char* name, int index, const GivenValue& value, std::string* error) {
    if (shader.package == nullptr) {
        Report(error, std::string("the material has no material shader, so it has no ") + (draw_data ? "draw data" : "parameter") +
                          " '" + name + "'");
        return false;
    }
    const ShaderParameter* parameter = CheckValue(*shader.package, draw_data, name, index, value, error);
    if (parameter == nullptr) {
        return false;
    }
    MaterialShaderValues& writable = Writable(values);
    std::uint8_t* bytes = draw_data ? writable.draw_data.data() : writable.parameters.data();
    const size_t byte_count = draw_data ? writable.draw_data.size() : writable.parameters.size();
    return CopyValue(*parameter, bytes, byte_count, index, value, draw_data ? nullptr : &writable.parameters_set);
}

// The bits of the 4-byte words from `offset` for `size` bytes.
std::uint64_t WordBits(size_t offset, size_t size) {
    std::uint64_t bits = 0;
    for (size_t word = offset / 4; word < (offset + size + 3) / 4 && word < 64; ++word) {
        bits |= std::uint64_t{1} << word;
    }
    return bits;
}

// Copies a value checked against `parameter` into a block's bytes; `written_words`, when given,
// gets a bit for every 4 bytes written.
bool CopyValue(const ShaderParameter& parameter_ref, std::uint8_t* bytes, size_t byte_count, int index, const GivenValue& value,
               std::uint64_t* written_words) {
    const ShaderParameter* parameter = &parameter_ref;
    size_t offset = parameter->offset + (index >= 0 ? static_cast<size_t>(index) * parameter->array_stride : 0);
    if (value.rows > 1) {
        // A float4x4: column by column (as glm keeps it), matrix_stride apart.
        const auto* columns = static_cast<const std::uint8_t*>(value.data);
        for (int column = 0; column < 4; ++column) {
            if (offset + column * parameter->matrix_stride + 16 > byte_count) {
                return false;
            }
            std::memcpy(bytes + offset + column * parameter->matrix_stride, columns + column * 16, 16);
            if (written_words != nullptr) {
                *written_words |= WordBits(offset + column * parameter->matrix_stride, 16);
            }
        }
        return true;
    }
    const size_t size = 4u * static_cast<size_t>(value.columns);
    if (offset + size > byte_count) {
        return false;
    }
    std::memcpy(bytes + offset, value.data, size);
    if (written_words != nullptr) {
        *written_words |= WordBits(offset, size);
    }
    return true;
}

// A material shader's own value (Renderer::SetMaterialShaderParameter).
bool WriteShaderValue(std::vector<MaterialShaderData>& shaders, MaterialShaderHandle shader, const char* name, int index,
                      const GivenValue& value, std::string* error) {
    if (shader.id == 0 || shader.id >= shaders.size() || !shaders[shader.id].alive) {
        Report(error, std::string("parameter '") + name + "': not a material shader of a game (invalid, destroyed, or the standard material)");
        return false;
    }
    MaterialShaderData& data = shaders[shader.id];
    const ShaderParameter* parameter = CheckValue(data.package, false, name, index, value, error);
    return parameter != nullptr && CopyValue(*parameter, data.parameters.data(), data.parameters.size(), index, value, nullptr);
}

} // namespace

bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, float value, std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, -1, {ShaderValueType::Float, 1, 1, &value}, error);
}
bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, glm::vec2 value, std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, -1, {ShaderValueType::Float, 1, 2, &value}, error);
}
bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, glm::vec3 value, std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, -1, {ShaderValueType::Float, 1, 3, &value}, error);
}
bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, glm::vec4 value, std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, -1, {ShaderValueType::Float, 1, 4, &value}, error);
}
bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, int value, std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, -1, {ShaderValueType::Int, 1, 1, &value}, error);
}
bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, unsigned int value, std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, -1, {ShaderValueType::Uint, 1, 1, &value}, error);
}
bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, const glm::mat4& value, std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, -1, {ShaderValueType::Float, 4, 4, &value}, error);
}
bool Renderer::SetMaterialShaderParameter(MaterialShaderHandle shader, const char* name, int index, glm::vec4 value,
                                          std::string* error) {
    return WriteShaderValue(impl_->material_shaders, shader, name, index, {ShaderValueType::Float, 1, 4, &value}, error);
}

void Material::SetShader(MaterialShaderHandle material_shader) {
    shader = material_shader;
    shader_values.reset();
    if (shader.package != nullptr) {
        auto values = std::make_shared<MaterialShaderValues>();
        const std::vector<std::uint8_t>& defaults = shader.package->parameters.defaults;
        std::memcpy(values->parameters.data(), defaults.data(), std::min(defaults.size(), values->parameters.size()));
        const std::vector<std::uint8_t>& draw_defaults = shader.package->draw_data.defaults;
        std::memcpy(values->draw_data.data(), draw_defaults.data(), std::min(draw_defaults.size(), values->draw_data.size()));
        shader_values = std::move(values);
    }
}



bool Material::SetParameter(const char* name, float value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, -1, {ShaderValueType::Float, 1, 1, &value}, error);
}
bool Material::SetParameter(const char* name, glm::vec2 value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, -1, {ShaderValueType::Float, 1, 2, &value}, error);
}
bool Material::SetParameter(const char* name, glm::vec3 value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, -1, {ShaderValueType::Float, 1, 3, &value}, error);
}
bool Material::SetParameter(const char* name, glm::vec4 value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, -1, {ShaderValueType::Float, 1, 4, &value}, error);
}
bool Material::SetParameter(const char* name, int value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, -1, {ShaderValueType::Int, 1, 1, &value}, error);
}
bool Material::SetParameter(const char* name, unsigned int value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, -1, {ShaderValueType::Uint, 1, 1, &value}, error);
}
bool Material::SetParameter(const char* name, const glm::mat4& value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, -1, {ShaderValueType::Float, 4, 4, &value}, error);
}
bool Material::SetParameter(const char* name, int index, glm::vec4 value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, index, {ShaderValueType::Float, 1, 4, &value}, error);
}
bool Material::SetParameter(const char* name, int index, float value, std::string* error) {
    return WriteValue(shader, false, shader_values, name, index, {ShaderValueType::Float, 1, 1, &value}, error);
}
bool Material::SetDrawData(const char* name, float value, std::string* error) {
    return WriteValue(shader, true, shader_values, name, -1, {ShaderValueType::Float, 1, 1, &value}, error);
}
bool Material::SetDrawData(const char* name, glm::vec4 value, std::string* error) {
    return WriteValue(shader, true, shader_values, name, -1, {ShaderValueType::Float, 1, 4, &value}, error);
}
bool Material::SetDrawData(const char* name, int index, glm::vec4 value, std::string* error) {
    return WriteValue(shader, true, shader_values, name, index, {ShaderValueType::Float, 1, 4, &value}, error);
}

bool Material::SetParameterWords(const char* name, const std::uint32_t* words, int count, std::string* error) {
    if (shader.package == nullptr) {
        Report(error, std::string("the material has no material shader, so it has no parameter '") + name + "'");
        return false;
    }
    const ShaderParameter* parameter = FindIn(shader.package->parameters, name);
    if (parameter == nullptr) {
        Report(error, "material shader '" + shader.package->name + "' has no MaterialParameters member '" + name + "'");
        return false;
    }
    if (parameter->array_count > 0) {
        Report(error, "material shader '" + shader.package->name + "': '" + name + "' is an array (" +
                          ShaderValueTypeName(*parameter) + "); set it from code, element by element");
        return false;
    }
    const int expected = parameter->rows * parameter->columns;
    if (count != expected) {
        Report(error, "material shader '" + shader.package->name + "': '" + name + "' is " + ShaderValueTypeName(*parameter) +
                          ", which takes " + std::to_string(expected) + " values, given " + std::to_string(count));
        return false;
    }
    GivenValue value{parameter->type, parameter->rows, parameter->columns, words};
    return WriteValue(shader, false, shader_values, name, -1, value, error);
}

namespace {

// A render pass's parameter, as WriteValue does for a material's.
bool WritePassValue(RenderPassCall& call, const char* name, int index, const GivenValue& value, std::string* error) {
    if (call.pass.package == nullptr) {
        Report(error, std::string("the call has no render pass, so it has no parameter '") + name + "'");
        return false;
    }
    const ShaderPackage& package = *call.pass.package;
    const ShaderParameter* parameter = FindIn(package.parameters, name);
    if (parameter == nullptr) {
        Report(error, "render pass '" + package.name + "' has no PassParameters member '" + name + "'");
        return false;
    }
    if (parameter->type != value.type || parameter->rows != value.rows || parameter->columns != value.columns) {
        Report(error, "render pass '" + package.name + "': '" + name + "' is " + ShaderValueTypeName(*parameter) + ", given " +
                          GivenName(value));
        return false;
    }
    if ((index >= 0) != (parameter->array_count > 0) || (index >= 0 && static_cast<std::uint32_t>(index) >= parameter->array_count)) {
        Report(error, "render pass '" + package.name + "': '" + name + "' is " + ShaderValueTypeName(*parameter) +
                          (index >= 0 ? ", element " + std::to_string(index) + " given" : ", set it element by element"));
        return false;
    }
    return CopyValue(*parameter, call.parameters.data(), call.parameters.size(), index, value, nullptr);
}

} // namespace

RenderPassCall::RenderPassCall(RenderPassHandle render_pass) : pass(render_pass) {
    if (pass.package != nullptr) {
        parameters = pass.package->parameters.defaults;
    }
}

bool RenderPassCall::SetParameter(const char* name, float value, std::string* error) {
    return WritePassValue(*this, name, -1, {ShaderValueType::Float, 1, 1, &value}, error);
}
bool RenderPassCall::SetParameter(const char* name, glm::vec2 value, std::string* error) {
    return WritePassValue(*this, name, -1, {ShaderValueType::Float, 1, 2, &value}, error);
}
bool RenderPassCall::SetParameter(const char* name, glm::vec3 value, std::string* error) {
    return WritePassValue(*this, name, -1, {ShaderValueType::Float, 1, 3, &value}, error);
}
bool RenderPassCall::SetParameter(const char* name, glm::vec4 value, std::string* error) {
    return WritePassValue(*this, name, -1, {ShaderValueType::Float, 1, 4, &value}, error);
}
bool RenderPassCall::SetParameter(const char* name, int value, std::string* error) {
    return WritePassValue(*this, name, -1, {ShaderValueType::Int, 1, 1, &value}, error);
}
bool RenderPassCall::SetParameter(const char* name, unsigned int value, std::string* error) {
    return WritePassValue(*this, name, -1, {ShaderValueType::Uint, 1, 1, &value}, error);
}
bool RenderPassCall::SetParameter(const char* name, const glm::mat4& value, std::string* error) {
    return WritePassValue(*this, name, -1, {ShaderValueType::Float, 4, 4, &value}, error);
}
bool RenderPassCall::SetParameter(const char* name, int index, glm::vec4 value, std::string* error) {
    return WritePassValue(*this, name, index, {ShaderValueType::Float, 1, 4, &value}, error);
}

bool RenderPassCall::SetTexture(const char* name, TextureHandle value, std::string* error) {
    if (pass.package == nullptr) {
        Report(error, std::string("the call has no render pass, so it has no texture '") + name + "'");
        return false;
    }
    for (const ShaderTexture& slot : pass.package->textures) {
        if (slot.name == name && slot.kind != ShaderTextureKind::StorageTexture2D) {
            for (auto& [set_slot, texture] : textures) {
                if (set_slot == slot.slot) {
                    texture = value;
                    return true;
                }
            }
            textures.emplace_back(slot.slot, value);
            return true;
        }
    }
    Report(error, "render pass '" + pass.package->name + "' has no texture '" + name + "'");
    return false;
}

bool Material::SetTexture(const char* name, TextureHandle value, std::string* error) {
    if (shader.package == nullptr) {
        Report(error, std::string("the material has no material shader, so it has no texture '") + name + "'");
        return false;
    }
    for (const ShaderTexture& slot : shader.package->textures) {
        if (slot.name == name) {
            MaterialShaderValues& writable = Writable(shader_values);
            if (slot.vertex) {
                writable.vertex_textures[slot.slot] = value;
            } else {
                writable.textures[slot.slot] = value;
            }
            return true;
        }
    }
    Report(error, "material shader '" + shader.package->name + "' has no texture '" + name + "'");
    return false;
}

} // namespace poligon
