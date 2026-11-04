// Writing and reading the parts of cooked files (see asset_format.h).
#include "../asset_format.h"

namespace poligon {
namespace asset_format {

void WriteImage(Writer& writer, const CompressedImage& image) {
    writer.Raw(static_cast<std::uint8_t>(image.format));
    writer.Raw(static_cast<std::uint8_t>(image.is_color ? 1 : 0));
    writer.Raw(static_cast<std::int32_t>(image.width));
    writer.Raw(static_cast<std::int32_t>(image.height));
    writer.Raw(static_cast<std::uint32_t>(image.levels.size()));
    for (const std::vector<std::uint8_t>& level : image.levels) {
        writer.Array(level);
    }
}

bool ReadImage(Reader& reader, CompressedImage& image) {
    std::uint8_t format = 0;
    std::uint8_t is_color = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::uint32_t level_count = 0;
    if (!reader.Raw(format) || !reader.Raw(is_color) || !reader.Raw(width) || !reader.Raw(height) || !reader.Raw(level_count) ||
        format > static_cast<std::uint8_t>(TextureFormat::Bc5) || level_count > 16) {
        return false;
    }
    image.format = static_cast<TextureFormat>(format);
    image.is_color = is_color != 0;
    image.width = width;
    image.height = height;
    image.levels.resize(level_count);
    for (std::vector<std::uint8_t>& level : image.levels) {
        if (!reader.Array(level)) {
            return false;
        }
    }
    return true;
}

// Mesh data of a model (no textures): meshes, instances, material names and values.
void WriteModelData(Writer& writer, const Model& model) {
    writer.Raw(static_cast<std::uint32_t>(model.materials.size()));
    for (const ModelMaterial& material : model.materials) {
        writer.String(material.name);
        writer.Raw(material.base_color);
        writer.Raw(material.alpha_cutoff);
        writer.Raw(static_cast<std::uint8_t>(material.double_sided ? 1 : 0));
        writer.Raw(material.metallic);
        writer.Raw(material.roughness);
        writer.Raw(static_cast<std::uint8_t>(material.occlusion_in_orm ? 1 : 0));
        writer.Raw(static_cast<std::uint8_t>(material.occlusion_uv_set));
        writer.Raw(material.emissive);
        writer.Raw(material.emissive_strength);
        writer.Raw(material.occlusion_direct);
        writer.Raw(static_cast<std::uint8_t>(material.blend ? 1 : 0));
        // Version 7: the material shader, its parameters and its textures.
        writer.String(material.shader);
        writer.Raw(static_cast<std::uint32_t>(material.shader_parameters.size()));
        for (const ModelMaterial::ShaderParameterValue& parameter : material.shader_parameters) {
            writer.String(parameter.name);
            writer.Array(parameter.words);
        }
        writer.Raw(static_cast<std::uint32_t>(material.shader_textures.size()));
        for (const ModelMaterial::ShaderTextureValue& texture : material.shader_textures) {
            writer.String(texture.name);
            writer.Raw(texture.texture);
        }
    }
    writer.Raw(static_cast<std::uint32_t>(model.meshes.size()));
    for (const ModelMesh& mesh : model.meshes) {
        writer.String(mesh.name);
        writer.Raw(static_cast<std::int32_t>(mesh.material_index));
        writer.Array(mesh.vertices);
        writer.Array(mesh.indices);
        writer.Array(mesh.skin);
        writer.Array(mesh.extra);
    }
    writer.Raw(static_cast<std::uint32_t>(model.instances.size()));
    for (const ModelInstance& instance : model.instances) {
        writer.String(instance.node_name);
        writer.Raw(static_cast<std::int32_t>(instance.mesh_index));
        writer.Raw(instance.transform);
    }
    writer.Raw(static_cast<std::uint32_t>(model.skeleton.joints.size()));
    for (const Joint& joint : model.skeleton.joints) {
        writer.String(joint.name);
        writer.Raw(static_cast<std::int32_t>(joint.parent));
        writer.Raw(joint.rest.translation);
        writer.Raw(joint.rest.rotation);
        writer.Raw(joint.rest.scale);
        writer.Raw(joint.inverse_bind);
    }
    writer.Raw(model.bounds_min);
    writer.Raw(model.bounds_max);
}

namespace {

// The vertex of model files before version 3: no second set of texture coordinates.
struct VertexVersion2 {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
};

bool ReadVertices(Reader& reader, std::vector<MeshVertex>& vertices, int version) {
    if (version >= 3) {
        return reader.Array(vertices);
    }
    std::vector<VertexVersion2> old;
    if (!reader.Array(old)) {
        return false;
    }
    vertices.resize(old.size());
    for (size_t i = 0; i < old.size(); ++i) {
        vertices[i] = {old[i].position, old[i].normal, old[i].uv, old[i].uv};
    }
    return true;
}

} // namespace

bool ReadModelData(Reader& reader, Model& model, int version) {
    std::uint32_t count = 0;
    if (!reader.Raw(count)) {
        return false;
    }
    model.materials.resize(count);
    for (ModelMaterial& material : model.materials) {
        std::uint8_t double_sided = 0;
        std::uint8_t occlusion_in_orm = 0;
        std::uint8_t occlusion_uv_set = 0;
        std::uint8_t blend = 0;
        if (!reader.String(material.name) || !reader.Raw(material.base_color) || !reader.Raw(material.alpha_cutoff) ||
            !reader.Raw(double_sided) || !reader.Raw(material.metallic) || !reader.Raw(material.roughness) ||
            !reader.Raw(occlusion_in_orm) || (version >= 3 && !reader.Raw(occlusion_uv_set)) || !reader.Raw(material.emissive) ||
            !reader.Raw(material.emissive_strength) || (version >= 4 && !reader.Raw(material.occlusion_direct)) ||
            (version >= 5 && !reader.Raw(blend))) {
            return false;
        }
        material.blend = blend != 0;
        if (version >= 7) {
            std::uint32_t parameter_count = 0;
            if (!reader.String(material.shader) || !reader.Raw(parameter_count) || parameter_count > 256) {
                return false;
            }
            material.shader_parameters.resize(parameter_count);
            for (ModelMaterial::ShaderParameterValue& parameter : material.shader_parameters) {
                if (!reader.String(parameter.name) || !reader.Array(parameter.words)) {
                    return false;
                }
            }
            std::uint32_t texture_count = 0;
            if (!reader.Raw(texture_count) || texture_count > 64) {
                return false;
            }
            material.shader_textures.resize(texture_count);
            for (ModelMaterial::ShaderTextureValue& texture : material.shader_textures) {
                if (!reader.String(texture.name) || !reader.Raw(texture.texture)) {
                    return false;
                }
            }
        }
        material.double_sided = double_sided != 0;
        material.occlusion_in_orm = occlusion_in_orm != 0;
        material.occlusion_uv_set = occlusion_uv_set;
    }
    if (!reader.Raw(count)) {
        return false;
    }
    model.meshes.resize(count);
    for (ModelMesh& mesh : model.meshes) {
        std::int32_t material_index = 0;
        if (!reader.String(mesh.name) || !reader.Raw(material_index) || !ReadVertices(reader, mesh.vertices, version) ||
            !reader.Array(mesh.indices) || !reader.Array(mesh.skin) || (version >= 7 && !reader.Array(mesh.extra))) {
            return false;
        }
        if (!mesh.extra.empty() && mesh.extra.size() != mesh.vertices.size()) {
            return false;
        }
        mesh.material_index = material_index;
        if (material_index < 0 || static_cast<size_t>(material_index) >= model.materials.size()) {
            return false;
        }
    }
    if (!reader.Raw(count)) {
        return false;
    }
    model.instances.resize(count);
    for (ModelInstance& instance : model.instances) {
        std::int32_t mesh_index = 0;
        if (!reader.String(instance.node_name) || !reader.Raw(mesh_index) || !reader.Raw(instance.transform) || mesh_index < 0 ||
            static_cast<size_t>(mesh_index) >= model.meshes.size()) {
            return false;
        }
        instance.mesh_index = mesh_index;
    }
    if (!reader.Raw(count)) {
        return false;
    }
    model.skeleton.joints.resize(count);
    for (Joint& joint : model.skeleton.joints) {
        std::int32_t parent = 0;
        if (!reader.String(joint.name) || !reader.Raw(parent) || !reader.Raw(joint.rest.translation) ||
            !reader.Raw(joint.rest.rotation) || !reader.Raw(joint.rest.scale) || !reader.Raw(joint.inverse_bind)) {
            return false;
        }
        joint.parent = parent;
    }
    return reader.Raw(model.bounds_min) && reader.Raw(model.bounds_max);
}

int GetModelFileVersion(const std::uint8_t* bytes, size_t size) {
    const char* const headers[] = {kModelFileHeader, kModelFileHeaderVersion8, kModelFileHeaderVersion7, kModelFileHeaderVersion6, kModelFileHeaderVersion5,
                                   kModelFileHeaderVersion4, kModelFileHeaderVersion3, kModelFileHeaderVersion2};
    const int versions[] = {9, 8, 7, 6, 5, 4, 3, 2};
    for (int i = 0; i < 8; ++i) {
        const size_t length = std::strlen(headers[i]);
        if (size >= length && std::memcmp(bytes, headers[i], length) == 0) {
            return versions[i];
        }
    }
    return 0;
}

void WriteModelFileHead(Writer& writer, const ModelFileHead& head) {
    for (const std::vector<std::string>* names : {&head.textures, &head.image_sources}) {
        writer.Raw(static_cast<std::uint32_t>(names->size()));
        for (const std::string& name : *names) {
            writer.String(name);
        }
    }
}

bool ReadModelFileHead(Reader& reader, ModelFileHead& head) {
    for (std::vector<std::string>* names : {&head.textures, &head.image_sources}) {
        std::uint32_t count = 0;
        if (!reader.Raw(count) || count > 65536) {
            return false;
        }
        names->resize(count);
        for (std::string& name : *names) {
            if (!reader.String(name)) {
                return false;
            }
        }
    }
    return true;
}

std::string WriteModelTextureIndex(const ModelTextureIndex& index) {
    std::ostringstream text;
    text << "poligon-model-textures 1\n";
    for (const auto& [model, textures] : index) {
        text << "model " << model << " " << textures.size() << "\n";
        for (const IndexedTexture& texture : textures) {
            text << texture.name << " " << texture.file_bytes << "\n";
        }
    }
    return text.str();
}

bool ParseModelTextureIndex(const std::string& text, ModelTextureIndex& index) {
    std::istringstream stream(text);
    std::string word;
    int version = 0;
    if (!(stream >> word >> version) || word != "poligon-model-textures" || version != 1) {
        return false;
    }
    std::string model;
    size_t count = 0;
    while (stream >> word) {
        if (word != "model" || !(stream >> model >> count) || count > 65536) {
            return false;
        }
        std::vector<IndexedTexture>& textures = index[model];
        textures.resize(count);
        for (IndexedTexture& texture : textures) {
            if (!(stream >> texture.name >> texture.file_bytes)) {
                return false;
            }
        }
    }
    return true;
}

std::uint64_t HashName(const std::string& name) {
    std::uint64_t hash = 0xCBF29CE484222325ull;
    for (const char c : name) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 0x100000001B3ull;
    }
    return hash;
}

} // namespace asset_format
} // namespace poligon
