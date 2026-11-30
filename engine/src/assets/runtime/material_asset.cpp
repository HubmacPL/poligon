// Materials as files of text: read, written, put over a Material.
#include "poligon/assets/material_asset.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "poligon/assets/assets.h"

namespace poligon {

namespace {

// A member of Material and how its text goes there.
struct Field {
    MaterialMember member;
    int count = 1;  // numbers
    std::function<void(Material&, const std::vector<double>&, const std::string&)> set;
};

Field Number(const char* name, float Material::* field, const char* initial, const char* description, double minimum, double maximum) {
    return {{name, "float", initial, description, minimum, maximum, {}}, 1, [field](Material& material, const std::vector<double>& values, const std::string&) {
                material.*field = static_cast<float>(values[0]);
            }};
}

Field Flag(const char* name, bool Material::* field, const char* initial, const char* description) {
    return {{name, "bool", initial, description, 0.0, 0.0, {}}, 1, [field](Material& material, const std::vector<double>& values, const std::string&) {
                material.*field = values[0] != 0.0;
            }};
}

Field OfColor(const char* name, Color Material::* field, const char* initial, const char* description) {
    return {{name, "color", initial, description, 0.0, 0.0, {}}, 4, [field](Material& material, const std::vector<double>& values, const std::string&) {
                material.*field = Color{static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2]), static_cast<float>(values[3])};
            }};
}

const std::vector<Field>& Fields() {
    static const std::vector<Field> fields = {
        OfColor("color", &Material::color, "1 1 1 1", "Red, green, blue, opacity; times the base color texture."),
        Number("roughness", &Material::roughness, "0.8", "0 is a mirror, 1 wholly matte.", 0.0, 1.0),
        Number("metallic", &Material::metallic, "0", "0 is no metal (wood, stone, leaves), 1 bare metal.", 0.0, 1.0),
        {{"uv_scale", "vec2", "1 1", "How often the textures repeat across and down.", 0.0, 0.0, {}}, 2,
         [](Material& material, const std::vector<double>& values, const std::string&) {
             material.uv_scale = glm::vec2(static_cast<float>(values[0]), static_cast<float>(values[1]));
         }},
        {{"blend", "choice", "Opaque", "Opaque is solid, Cutout drawn where the alpha is above alpha_cutoff, Blend see-through by its alpha.", 0.0, 0.0, {"Opaque", "Cutout", "Blend"}},
         0,
         [](Material& material, const std::vector<double>&, const std::string& text) {
             material.blend = text == "Blend" ? BlendMode::Blend : text == "Cutout" ? BlendMode::Cutout : BlendMode::Opaque;
         }},
        Number("alpha_cutoff", &Material::alpha_cutoff, "0", "Pixels whose alpha is below it are not drawn (leaves: 0.5); 0 draws all.", 0.0, 1.0),
        Flag("double_sided", &Material::double_sided, "0", "Both sides of every triangle are drawn: leaves, cloth."),
        Flag("back_faces_keep_normal", &Material::back_faces_keep_normal, "0", "The back of a double-sided surface is lit like its front (grass)."),
        OfColor("emissive", &Material::emissive, "0 0 0 1", "Light it gives off itself."),
        Number("emissive_strength", &Material::emissive_strength, "1", "Times the emissive color; above 1 it glows.", 0.0, 1000.0),
        Number("occlusion_direct", &Material::occlusion_direct, "0", "How much the occlusion texture also darkens direct light.", 0.0, 1.0),
        Flag("occlusion_in_orm", &Material::occlusion_in_orm, "0", "The red of the orm texture is occlusion."),
        {{"occlusion_uv_set", "int", "0", "Which texture coordinates the occlusion texture uses.", 0.0, 1.0, {}}, 1,
         [](Material& material, const std::vector<double>& values, const std::string&) { material.occlusion_uv_set = static_cast<int>(values[0]); }},
        Number("normal_up", &Material::normal_up, "0", "How far the surface is lit as if it faced up (grass: 1).", 0.0, 1.0),
        Flag("casts_ambient_occlusion", &Material::casts_ambient_occlusion, "1", "Darkens what is near it; off for grass."),
        Number("wind_bend", &Material::wind_bend, "0", "How far it leans in the wind.", 0.0, 100.0),
        Number("wind_flutter", &Material::wind_flutter, "0", "How much it shivers in the wind.", 0.0, 100.0),
    };
    return fields;
}

struct TextureSlot {
    const char* name;
    TextureHandle Material::* field;
    const char* description;
};

const TextureSlot kTextures[] = {
    {"base_color", &Material::texture, "Its colors (and alpha)."},
    {"normal", &Material::normal_texture, "Fine relief (cooked with color 0)."},
    {"orm", &Material::orm_texture, "Occlusion, roughness, metalness in red, green, blue (color 0)."},
    {"emissive", &Material::emissive_texture, "Where it gives off light."},
    {"occlusion", &Material::occlusion_texture, "What light does not reach (color 0)."},
};

bool ReadNumbers(const std::string& text, std::vector<double>& values) {
    std::istringstream stream(text);
    for (std::string word; stream >> word;) {
        char* end = nullptr;
        const double value = std::strtod(word.c_str(), &end);
        if (*end != '\0' || !std::isfinite(value)) {
            return false;
        }
        values.push_back(value);
    }
    return true;
}

std::string Trim(const std::string& text) {
    const size_t start = text.find_first_not_of(" \t\r");
    return start == std::string::npos ? std::string() : text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}

// Whether a value may be one of `member`, as far as it can be told without the shader.
bool Check(const std::string& member, const std::string& value, std::string& error) {
    if (member.compare(0, 8, "texture.") == 0 && member.size() > 8) {
        if (value.find(' ') != std::string::npos) {
            error = "a texture is one name of the asset list, or -";
            return false;
        }
        return true;
    }
    std::vector<double> values;
    if (member.compare(0, 10, "parameter.") == 0 && member.size() > 10) {
        if (!ReadNumbers(value, values) || values.empty() || values.size() > 16) {
            error = "\"" + value + "\" is no list of numbers";
            return false;
        }
        return true;
    }
    for (const Field& field : Fields()) {
        if (field.member.name != member) {
            continue;
        }
        if (field.count == 0) {
            if (std::find(field.member.choices.begin(), field.member.choices.end(), value) == field.member.choices.end()) {
                error = "\"" + value + "\" is not one of";
                for (const std::string& choice : field.member.choices) {
                    error += " " + choice;
                }
                return false;
            }
            return true;
        }
        if (!ReadNumbers(value, values) || static_cast<int>(values.size()) != field.count) {
            error = member + " takes " + std::to_string(field.count) + (field.count == 1 ? " number" : " numbers") + ", given \"" + value + "\"";
            return false;
        }
        if (field.member.type == "bool" && values[0] != 0.0 && values[0] != 1.0) {
            error = "\"" + value + "\" is not 0 or 1";
            return false;
        }
        if (field.member.minimum < field.member.maximum && (values[0] < field.member.minimum || values[0] > field.member.maximum)) {
            std::ostringstream text;
            text << value << " is out of the range of " << member << ", " << field.member.minimum << " to " << field.member.maximum;
            error = text.str();
            return false;
        }
        return true;
    }
    error = "a material has no \"" + member + "\"";
    return false;
}

// A shader parameter's value from text, as the words SetParameterWords takes.
bool SetShaderParameter(Material& material, const std::string& name, const std::string& text, std::string& error) {
    std::vector<double> values;
    ReadNumbers(text, values);
    const ShaderParameter* parameter = material.shader.package != nullptr ? material.shader.package->FindParameter(name) : nullptr;
    std::vector<std::uint32_t> words;
    for (const double value : values) {
        std::uint32_t word = 0;
        if (parameter != nullptr && parameter->type != ShaderValueType::Float) {
            const std::int64_t whole = static_cast<std::int64_t>(value);
            if (static_cast<double>(whole) != value || (parameter->type == ShaderValueType::Uint && whole < 0)) {
                error = "parameter " + name + " takes whole numbers";
                return false;
            }
            word = static_cast<std::uint32_t>(whole);
        } else {
            const float number = static_cast<float>(value);
            std::memcpy(&word, &number, sizeof(word));
        }
        words.push_back(word);
    }
    return material.SetParameterWords(name.c_str(), words.data(), static_cast<int>(words.size()), &error);
}

} // namespace

const std::vector<MaterialMember>& ListMaterialMembers() {
    static const std::vector<MaterialMember> members = []() {
        std::vector<MaterialMember> list;
        list.push_back({"shader", "shader", "", "A material shader; - for the standard material.", 0.0, 0.0, {}});
        for (const Field& field : Fields()) {
            list.push_back(field.member);
        }
        for (const TextureSlot& slot : kTextures) {
            list.push_back({std::string("texture.") + slot.name, "texture", "", slot.description, 0.0, 0.0, {}});
        }
        return list;
    }();
    return members;
}

const std::string* MaterialAsset::Find(const std::string& member) const {
    for (const auto& [name, value] : values) {
        if (name == member) {
            return &value;
        }
    }
    return member == "shader" && !shader.empty() ? &shader : nullptr;
}

bool MaterialAsset::Set(const std::string& member, const std::string& value, std::string& error) {
    if (member == "shader") {
        if (value.find(' ') != std::string::npos) {
            error = "a shader is one name";
            return false;
        }
        shader = value == "-" ? "" : value;
        return true;
    }
    const auto found = std::find_if(values.begin(), values.end(), [&](const auto& one) { return one.first == member; });
    if (value.empty()) {
        if (found == values.end()) {
            error = "it does not set " + member;
            return false;
        }
        values.erase(found);
        return true;
    }
    if (!Check(member, value, error)) {
        return false;
    }
    if (found != values.end()) {
        found->second = value;
        return true;
    }
    // In the order of the members, textures and parameters after them: the file stays stable.
    const auto rank = [](const std::string& name) {
        for (size_t i = 0; i < ListMaterialMembers().size(); ++i) {
            if (ListMaterialMembers()[i].name == name) {
                return i;
            }
        }
        return ListMaterialMembers().size() + (name.compare(0, 8, "texture.") == 0 ? 0 : 1);
    };
    auto at = values.begin();
    while (at != values.end() && rank(at->first) <= rank(member)) {
        ++at;
    }
    values.insert(at, {member, value});
    return true;
}

bool ParseMaterial(const std::string& text, MaterialAsset& material, std::string& error) {
    material = MaterialAsset();
    std::istringstream stream(text);
    int number = 0;
    bool started = false;
    const auto fail = [&](const std::string& reason) {
        error = "line " + std::to_string(number) + ": " + reason;
        return false;
    };
    for (std::string raw; std::getline(stream, raw);) {
        ++number;
        std::string line = Trim(raw);
        const size_t comment = line.find(" #");
        if (comment != std::string::npos) {
            line = Trim(line.substr(0, comment));
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        if (!started) {
            if (line != "poligon-material 1") {
                return fail("the file must start with \"poligon-material 1\"");
            }
            started = true;
            continue;
        }
        const size_t space = line.find(' ');
        std::string member = line.substr(0, space);
        std::string value = space == std::string::npos ? std::string() : Trim(line.substr(space));
        if (member == "texture" || member == "parameter") {
            const size_t second = value.find(' ');
            member += "." + value.substr(0, second);
            value = second == std::string::npos ? std::string() : Trim(value.substr(second));
        }
        if (value.empty()) {
            return fail(member + " needs a value");
        }
        if (material.Find(member) != nullptr) {
            return fail(member + " is there twice");
        }
        std::string reason;
        if (!material.Set(member, value, reason)) {
            return fail(reason);
        }
    }
    if (!started) {
        error = "the file must start with \"poligon-material 1\"";
        return false;
    }
    return true;
}

std::string WriteMaterial(const MaterialAsset& material) {
    std::string text = "poligon-material 1\n";
    if (!material.shader.empty()) {
        text += "shader " + material.shader + "\n";
    }
    for (const auto& [member, value] : material.values) {
        std::string line = member;
        const size_t dot = line.find('.');
        if (dot != std::string::npos) {
            line[dot] = ' ';
        }
        text += line + " " + value + "\n";
    }
    return text;
}

MaterialSource MakeMaterialFolderSource(const std::string& folder) {
    return [folder](const std::string& name, std::string& text) {
        std::ifstream file(std::filesystem::path(folder) / (name + ".material"), std::ios::binary);
        if (!file) {
            return false;
        }
        std::ostringstream stream;
        stream << file.rdbuf();
        text = stream.str();
        return true;
    };
}

bool ApplyMaterial(const MaterialAsset& asset, Renderer& renderer, AssetLibrary* assets, Material& material, std::string& error) {
    error.clear();
    const auto complain = [&error](const std::string& reason) {
        if (error.empty()) {
            error = reason;
        }
    };
    // Over a model's own material its textures stay, also for a shader that has textures of those names.
    const Material below = material;
    if (!asset.shader.empty()) {
        std::string reason;
        const MaterialShaderHandle shader = assets != nullptr ? assets->LoadMaterialShader(renderer, asset.shader, reason) : MaterialShaderHandle{};
        if (shader.id == 0) {
            complain("shader " + asset.shader + ": " + (assets != nullptr ? reason : "there are no cooked assets"));
        } else if (shader.id != below.shader.id) {
            material.SetShader(shader);
            if (below.shader.id == 0) {
                for (const TextureSlot& slot : kTextures) {
                    if ((below.*(slot.field)).id != 0 && shader.package->FindTexture(slot.name) != nullptr) {
                        material.SetTexture(slot.name, below.*(slot.field));
                    }
                }
            }
        }
    }
    for (const auto& [member, text] : asset.values) {
        std::string reason;
        if (member.compare(0, 10, "parameter.") == 0) {
            if (material.shader.id != 0 && !SetShaderParameter(material, member.substr(10), text, reason)) {
                complain(reason);
            } else if (material.shader.id == 0 && asset.shader.empty()) {
                complain("the standard material has no parameter " + member.substr(10));
            }
            continue;
        }
        if (member.compare(0, 8, "texture.") == 0) {
            const std::string slot_name = member.substr(8);
            TextureHandle texture;
            if (text != "-") {
                texture = assets != nullptr ? assets->LoadTexture(renderer, text, reason) : TextureHandle{};
                if (texture.id == 0) {
                    complain("texture " + text + ": " + (assets != nullptr ? reason : "there are no cooked assets"));
                    continue;
                }
            }
            const auto slot = std::find_if(std::begin(kTextures), std::end(kTextures), [&](const TextureSlot& one) { return slot_name == one.name; });
            if (material.shader.id != 0 && material.shader.package->FindTexture(slot_name) != nullptr) {
                material.SetTexture(slot_name.c_str(), texture, &reason);
            } else if (slot != std::end(kTextures)) {
                material.*(slot->field) = texture;
            } else {
                complain("there is no texture " + slot_name);
            }
            continue;
        }
        for (const Field& field : Fields()) {
            if (field.member.name == member) {
                std::vector<double> values;
                if (field.count > 0) {
                    ReadNumbers(text, values);
                }
                field.set(material, values, text);
            }
        }
    }
    return error.empty();
}

} // namespace poligon
