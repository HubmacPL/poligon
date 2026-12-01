// The editor's materials and shaders: files read, written and watched, the commands, the Material window.
#include "editor_app.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "document_commands.h"
#include "json_writer.h"
#include "poligon/assets/assets.h"
#include "poligon/core/image.h"
#include "poligon/render/shader_package.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;
using R = CommandResult;

CommandParameter Argument(const std::string& name, const std::string& type, const std::string& description, bool required = false,
                          const std::string& initial = "") {
    CommandParameter parameter;
    parameter.name = name;
    parameter.type = type;
    parameter.description = description;
    parameter.required = required;
    parameter.initial = initial;
    return parameter;
}

std::string ReadText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

bool IsFileName(const std::string& name) {
    return !name.empty() && name.front() != '/' && name.back() != '/' && name.find("..") == std::string::npos && name.find_first_of(" \\:*?\"<>|#") == std::string::npos;
}

// A parameter's default in the shader, as text.
std::string DefaultText(const ShaderPackage& package, const ShaderParameter& parameter) {
    std::string text;
    for (int i = 0; i < parameter.rows * parameter.columns; ++i) {
        const size_t at = parameter.offset + static_cast<size_t>(i) * 4;
        if (at + 4 > package.parameters.defaults.size()) {
            break;
        }
        char word[40];
        if (parameter.type == ShaderValueType::Float) {
            float value;
            std::memcpy(&value, &package.parameters.defaults[at], 4);
            std::snprintf(word, sizeof(word), "%.9g", static_cast<double>(value));
        } else {
            std::int32_t value;
            std::memcpy(&value, &package.parameters.defaults[at], 4);
            std::snprintf(word, sizeof(word), parameter.type == ShaderValueType::Uint ? "%u" : "%d", value);
        }
        text += (text.empty() ? "" : " ") + std::string(word);
    }
    return text;
}

void ReadFloats(const std::string& text, float* values, int count) {
    std::istringstream stream(text);
    for (int i = 0; i < count; ++i) {
        stream >> values[i];
    }
}

std::string FormatFloats(const float* values, int count) {
    std::string text;
    for (int i = 0; i < count; ++i) {
        char word[40];
        std::snprintf(word, sizeof(word), "%s%.6g", i > 0 ? " " : "", static_cast<double>(values[i]));
        text += word;
    }
    return text;
}

} // namespace

// --- Files ---

std::string EditorApp::MaterialPath(const std::string& name) const {
    return (fs::path(config_.material_folder) / (name + ".material")).string();
}

// The text a material has just now: while a slider is dragged not yet its file's.
bool EditorApp::ReadMaterialText(const std::string& name, std::string& text) const {
    if (!live_material_.empty() && name == live_material_) {
        text = live_material_text_;
        return true;
    }
    std::error_code ec;
    if (config_.material_folder.empty() || !fs::is_regular_file(MaterialPath(name), ec)) {
        return false;
    }
    text = ReadText(MaterialPath(name));
    return true;
}

bool EditorApp::ReadMaterial(const std::string& name, MaterialAsset& material, CommandResult& result) {
    std::string text;
    if (!ReadMaterialText(name, text)) {
        ReadAssetNames();
        result.Fail("no material named \"" + name + "\"", materials_);
        result.error.argument = "name";
        return false;
    }
    std::string error;
    if (!ParseMaterial(text, material, error)) {
        result.Fail(name + ": " + error);
        result.error.file = MaterialPath(name);
        result.error.line = std::atoi(error.c_str() + (error.compare(0, 5, "line ") == 0 ? 5 : 0));
        return false;
    }
    return true;
}

// `text` empty: the file is deleted. Not remembered when it is an undo.
bool EditorApp::WriteMaterialFile(const std::string& name, const std::string& text, bool remember, std::string& error) {
    std::error_code ec;
    const std::string path = MaterialPath(name);
    const std::string before = fs::is_regular_file(path, ec) ? ReadText(path) : std::string();
    if (text.empty()) {
        fs::remove(path, ec);
    } else {
        fs::create_directories(fs::path(path).parent_path(), ec);
        std::ofstream file(path, std::ios::binary);
        file << text;
        file.flush();
        if (!file) {
            error = "cannot write " + path;
            return false;
        }
    }
    if (remember && before != text) {
        material_undo_.push_back({name, before, text});
        material_redo_.clear();
    }
    live_material_.clear();
    MaterialsChanged(name);
    ReadAssetNames();
    seen_materials_ = new_materials_ = LookAtFiles(config_.material_folder, ".material");
    return true;
}

void EditorApp::MaterialsChanged(const std::string& name) {
    document_.GetScene().ForgetMaterials();
    if (name.empty()) {
        thumbnails_.Clear();
        return;
    }
    thumbnails_.Renew("material", name);
    thumbnails_.Renew("material_large", name);
}

// Materials and shaders another program wrote, as prefabs.
void EditorApp::WatchMaterials() {
    const auto now = std::chrono::steady_clock::now();
    if (now - material_time_ < std::chrono::milliseconds(500) || !live_material_.empty()) {
        return;
    }
    material_time_ = now;
    const std::string materials = LookAtFiles(config_.material_folder, ".material");
    if (materials != seen_materials_) {
        if (materials == new_materials_) {
            seen_materials_ = materials;
            MaterialsChanged("");
            ReadAssetNames();
            Say("materials read again");
        }
        new_materials_ = materials;
    }
    const std::string shaders = project_.path.empty() ? std::string() : LookAtFiles(project_.GetPath(project_.shaders), ".hlsl");
    if (shaders != seen_shaders_) {
        if (shaders == new_shaders_ && !shader_builder_.IsRunning()) {
            seen_shaders_ = shaders;
            commands_.Run("shader.build wait=0", "editor");
        }
        new_shaders_ = shaders;
    }
}

// --- Shaders ---

bool EditorApp::BuildShaders(const std::vector<ShaderFile>& shaders, bool wait, std::string& error) {
    if (!renderer_.IsInFrame()) {
        shader_builder_.Wait();  // one that is running
        FinishShaders();
    }
    if (!shader_builder_.Start(shaders, error)) {
        return false;
    }
    if (wait) {
        shader_builder_.Wait();
        FinishShaders();
    }
    return true;
}

// Outside a frame: the renderer takes the new ones in place of the old.
void EditorApp::FinishShaders() {
    std::vector<std::string> built;
    if (!shader_builder_.TakeFinished(built, shader_messages_)) {
        return;
    }
    shader_packages_.clear();
    std::string text;
    for (const std::string& name : built) {
        text += " " + name;
        std::string error;
        if (assets_ != nullptr && !assets_->ReloadMaterialShader(renderer_, name, error)) {
            shader_messages_.push_back({true, "", 0, 0, "", name + ": " + error});
        }
    }
    if (!built.empty()) {
        MaterialsChanged("");
        Say("shaders built:" + text);
    }
    bool failed = false;
    for (const BuildMessage& message : shader_messages_) {
        if (message.is_error) {
            failed = true;
            const std::string file = message.file.empty() ? std::string() : fs::path(message.file).filename().string() + ":" + std::to_string(message.line) + ": ";
            Say("shader: " + file + message.text, true);
        }
    }
    if (failed) {
        closed_windows_.erase("Problems");
        focus_window_ = "Problems";
    }
}

// What a cooked shader declares; nullptr when there is none of that name.
const ShaderPackage* EditorApp::GetShaderPackage(const std::string& name) {
    const auto found = shader_packages_.find(name);
    if (found != shader_packages_.end()) {
        return found->second.get();
    }
    std::unique_ptr<ShaderPackage>& kept = shader_packages_[name];
    std::vector<std::uint8_t> bytes;
    std::string error;
    auto package = std::make_unique<ShaderPackage>();
    if (assets_ != nullptr && assets_->ReadFile(name + ".pshader", bytes) && ParseShaderPackage(bytes.data(), bytes.size(), *package, error) &&
        package->kind == ShaderPackageKind::Material) {
        kept = std::move(package);
    }
    return kept.get();
}

std::vector<MaterialMember> EditorApp::ListMembers(const MaterialAsset& material) {
    std::vector<MaterialMember> members = ListMaterialMembers();
    if (material.shader.empty()) {
        return members;
    }
    // Of the standard material's values a shader has these; its textures and parameters are its own.
    members.erase(std::remove_if(members.begin(), members.end(),
                                 [](const MaterialMember& member) {
                                     static const std::set<std::string> kKept = {"shader", "color", "uv_scale", "blend", "alpha_cutoff", "double_sided", "casts_ambient_occlusion",
                                                                                 "wind_bend", "wind_flutter"};
                                     return kKept.count(member.name) == 0;
                                 }),
                  members.end());
    const ShaderPackage* package = GetShaderPackage(material.shader);
    if (package == nullptr) {
        return members;
    }
    for (const ShaderTexture& texture : package->textures) {
        members.push_back({"texture." + texture.name, "texture", "", "A texture of the shader.", 0.0, 0.0, {}});
    }
    for (const ShaderParameter& parameter : package->parameters.parameters) {
        if (parameter.array_count == 0) {
            members.push_back({"parameter." + parameter.name, ShaderValueTypeName(parameter), DefaultText(*package, parameter), "A parameter of the shader.", 0.0, 0.0, {}});
        }
    }
    return members;
}

// --- Commands ---

void EditorApp::AddMaterialCommands() {
    const CommandParameter name = Argument("name", "text", "the material's name, with folders: props/gold", true);
    commands_.Add({"material.list", "List materials", "Every material, its shader, and how many entities of the level use it.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       ReadAssetNames();
                       JsonWriter json;
                       json.BeginArray();
                       for (const std::string& material_name : materials_) {
                           MaterialAsset material;
                           R read;
                           const bool good = ReadMaterial(material_name, material, read);
                           int used = 0;
                           Scene& scene = document_.GetScene();
                           for (const flecs::entity entity : scene.ListEntities(true)) {
                               if (const MaterialOverride* over = entity.try_get<MaterialOverride>()) {
                                   for (const AssetRef one : {over->material, over->material_2, over->material_3, over->material_4}) {
                                       used += one.id != 0 && scene.GetAssetName(one) == material_name ? 1 : 0;
                                   }
                               }
                           }
                           json.BeginObject().Key("name").Text(material_name).Key("shader").Text(material.shader).Key("used").Integer(used);
                           if (!good) {
                               json.Key("error").Text(read.error.reason);
                           }
                           json.EndObject();
                           result.message += (result.message.empty() ? "" : "\n") + material_name + (material.shader.empty() ? "" : " (" + material.shader + ")");
                       }
                       result.data = json.EndArray().GetText();
                   }});
    commands_.Add({"material.describe", "Describe material", "What a material can set: values, textures and its shader's parameters, with their defaults, and what it sets. Without a name: the standard material's.",
                   CommandKind::Query, {Argument("name", "text", "the material's name", false, "none")}, "", [this](CommandCall& call, R& result) {
                       MaterialAsset material;
                       if (call.Has("name") && !ReadMaterial(call.Get("name"), material, result)) {
                           return;
                       }
                       JsonWriter json;
                       json.BeginObject().Key("shader").Text(material.shader).Key("members").BeginArray();
                       for (const MaterialMember& member : ListMembers(material)) {
                           json.BeginObject().Key("name").Text(member.name).Key("type").Text(member.type).Key("default").Text(member.initial);
                           if (const std::string* value = material.Find(member.name)) {
                               json.Key("value").Text(*value);
                           }
                           json.Key("description").Text(member.description);
                           if (member.minimum < member.maximum) {
                               json.Key("minimum").Number(member.minimum).Key("maximum").Number(member.maximum);
                           }
                           if (!member.choices.empty()) {
                               json.Key("values").Texts(member.choices);
                           }
                           json.EndObject();
                       }
                       result.data = json.EndArray().EndObject().GetText();
                       result.message = call.Has("name") ? WriteMaterial(material) : std::string();
                   }});
    commands_.Add({"material.new", "New material", "Makes a material, and shows it.", CommandKind::File,
                   {name, Argument("shader", "text", "a material shader it uses", false, "the standard material"), Argument("from", "text", "a material it begins as", false, "none")}, "",
                   [this](CommandCall& call, R& result) {
                       const std::string material_name = call.Get("name");
                       std::error_code ec;
                       if (config_.material_folder.empty()) {
                           result.Fail("there is no folder of materials");
                           return;
                       }
                       if (!IsFileName(material_name)) {
                           result.Fail("\"" + material_name + "\" is no name for a file: letters, digits, _ and - with / between folders");
                           result.error.argument = "name";
                           return;
                       }
                       if (fs::exists(MaterialPath(material_name), ec)) {
                           result.Fail("there is a material " + material_name, {"another name"});
                           result.error.argument = "name";
                           return;
                       }
                       MaterialAsset material;
                       if (call.Has("from") && !ReadMaterial(call.Get("from"), material, result)) {
                           result.error.argument = "from";
                           return;
                       }
                       std::string error;
                       if (call.Has("shader")) {
                           if (call.Get("shader") != "-" && GetShaderPackage(call.Get("shader")) == nullptr) {
                               result.Fail("no built shader named \"" + call.Get("shader") + "\"", ListShaderNames());
                               result.error.argument = "shader";
                               return;
                           }
                           material.Set("shader", call.Get("shader"), error);
                       }
                       if (!WriteMaterialFile(material_name, WriteMaterial(material), true, error)) {
                           result.Fail(error);
                           return;
                       }
                       ShowMaterial(material_name);
                       result.message = "made " + MaterialPath(material_name);
                       result.data = JsonWriter().BeginObject().Key("path").Text(MaterialPath(material_name)).EndObject().GetText();
                   }});
    commands_.Add({"material.set", "Set in material", "Sets one value of a material, in its file (material.undo takes it back): roughness, texture.base_color, parameter.sway, shader.", CommandKind::File,
                   {name, Argument("member", "text", "what (material.describe lists them)", true), Argument("value", "text", "its value; empty: no longer set by the material", true)}, "",
                   [this](CommandCall& call, R& result) {
                       MaterialAsset material;
                       live_material_.clear();
                       if (!ReadMaterial(call.Get("name"), material, result)) {
                           return;
                       }
                       const std::string member = call.Get("member");
                       const std::vector<MaterialMember> members = ListMembers(material);
                       std::vector<std::string> names;
                       for (const MaterialMember& one : members) {
                           names.push_back(one.name);
                       }
                       if (std::find(names.begin(), names.end(), member) == names.end() && material.Find(member) == nullptr) {
                           result.Fail("the material has no \"" + member + "\"", names);
                           result.error.argument = "member";
                           return;
                       }
                       const std::string value = call.Get("value");
                       if (member == "shader" && !value.empty() && value != "-" && GetShaderPackage(value) == nullptr) {
                           result.Fail("no built shader named \"" + value + "\"", ListShaderNames());
                           result.error.argument = "value";
                           return;
                       }
                       if (member.compare(0, 8, "texture.") == 0 && !value.empty() && value != "-" && !config_.asset_list.empty() &&
                           std::find(textures_.begin(), textures_.end(), value) == textures_.end()) {
                           result.Fail("the asset list has no texture \"" + value + "\"", textures_);
                           result.error.argument = "value";
                           return;
                       }
                       std::string error;
                       if (!material.Set(member, value, error)) {
                           result.Fail(error);
                           result.error.argument = "value";
                           return;
                       }
                       // A shader parameter takes as many numbers as it has.
                       const ShaderPackage* package = material.shader.empty() ? nullptr : GetShaderPackage(material.shader);
                       if (member.compare(0, 10, "parameter.") == 0 && package != nullptr && !value.empty()) {
                           const ShaderParameter* parameter = package->FindParameter(member.substr(10));
                           std::istringstream stream(value);
                           int count = 0;
                           for (std::string word; stream >> word;) {
                               ++count;
                           }
                           if (parameter != nullptr && count != parameter->rows * parameter->columns) {
                               result.Fail(member + " is " + ShaderValueTypeName(*parameter) + ", which takes " + std::to_string(parameter->rows * parameter->columns) + " numbers",
                                           {"a value like \"" + DefaultText(*package, *parameter) + "\""});
                               result.error.argument = "value";
                               return;
                           }
                       }
                       if (!WriteMaterialFile(call.Get("name"), KeepComments(ReadText(MaterialPath(call.Get("name"))), WriteMaterial(material)), true, error)) {
                           result.Fail(error);
                           return;
                       }
                       result.data = JsonText(WriteMaterial(material));
                   }});
    commands_.Add({"material.undo", "Undo in materials", "Takes the last change of a material file made here back.", CommandKind::File, {}, "", [this](CommandCall&, R& result) {
                       if (material_undo_.empty()) {
                           result.Fail("no material was changed here");
                           return;
                       }
                       const MaterialStep step = material_undo_.back();
                       std::string error;
                       if (!WriteMaterialFile(step.name, step.before, false, error)) {
                           result.Fail(error);
                           return;
                       }
                       material_undo_.pop_back();
                       material_redo_.push_back(step);
                       result.message = step.name + (step.before.empty() ? " is gone" : " is as before");
                   }});
    commands_.Add({"material.redo", "Redo in materials", "Makes the change of a material file that was taken back again.", CommandKind::File, {}, "", [this](CommandCall&, R& result) {
                       if (material_redo_.empty()) {
                           result.Fail("nothing was taken back");
                           return;
                       }
                       const MaterialStep step = material_redo_.back();
                       std::string error;
                       if (!WriteMaterialFile(step.name, step.after, false, error)) {
                           result.Fail(error);
                           return;
                       }
                       material_redo_.pop_back();
                       material_undo_.push_back(step);
                       result.message = step.name;
                   }});
    commands_.Add({"material.show", "Show material", "Shows a material in the Material window.", CommandKind::View, {name}, "", [this](CommandCall& call, R& result) {
                       MaterialAsset material;
                       if (ReadMaterial(call.Get("name"), material, result) || !result.error.file.empty()) {
                           result = R();
                           ShowMaterial(call.Get("name"));
                       }
                   }});
    commands_.Add({"material.picture", "Picture of a material", "Saves a picture of a sphere with the material into a PNG file.", CommandKind::File,
                   {name, Argument("path", "path", "the PNG file", true), Argument("size", "integer", "pixels across", false, "256")}, "", [this](CommandCall& call, R& result) {
                       MaterialAsset material;
                       if (!ReadMaterial(call.Get("name"), material, result)) {
                           return;
                       }
                       if (renderer_.IsInFrame()) {
                           result.Fail("a frame is being drawn: from the window there is the Material window's own picture");
                           return;
                       }
                       Image picture;
                       if (!thumbnails_.Draw("material", call.Get("name"), std::clamp(static_cast<int>(call.GetNumber("size", 256)), 16, 2048), picture) ||
                           !SaveImageToPng(call.Get("path").c_str(), picture)) {
                           result.Fail("cannot write " + call.Get("path"));
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "saved " + call.Get("path");
                   }});
    commands_.Add({"entity.set_material", "Give material", "Puts a material over what entities draw: over a part of their model, or over all of it.", CommandKind::Change,
                   {Argument("entity", "entities", "paths separated by spaces", false, "the selected ones"), Argument("material", "text", "a material's name; - takes it away", true),
                    Argument("part", "text", "a material of the model by name (spaces as _) or #N", false, "all")},
                   "", [this](CommandCall& call, R& result) {
                       std::vector<flecs::entity> entities;
                       if (!GetEntities(document_, call, result, entities)) {
                           return;
                       }
                       Scene& scene = document_.GetScene();
                       const std::string material = call.Get("material");
                       const std::string part = call.Get("part");
                       if (material != "-" && std::find(materials_.begin(), materials_.end(), material) == materials_.end()) {
                           result.Fail("no material named \"" + material + "\"", materials_);
                           result.error.argument = "material";
                           return;
                       }
                       for (const flecs::entity entity : entities) {
                           const std::vector<std::string> parts = scene.GetMaterialParts(entity);
                           if (!part.empty() && part[0] != '#' && std::find(parts.begin(), parts.end(), part) == parts.end()) {
                               result.Fail(document_.GetEntityPath(entity) + " has no part \"" + part + "\"", parts);
                               result.error.argument = "part";
                               return;
                           }
                           if (!entity.has<ModelRenderer>() && !entity.has<ShapeRenderer>()) {
                               result.Fail(document_.GetEntityPath(entity) + " draws nothing", {"ModelRenderer", "ShapeRenderer"});
                               return;
                           }
                           // The place that is over this part already, or the first free one.
                           const MaterialOverride now = entity.has<MaterialOverride>() ? entity.get<MaterialOverride>() : MaterialOverride{};
                           const AssetRef materials[4] = {now.material, now.material_2, now.material_3, now.material_4};
                           const AssetRef parts_now[4] = {now.part, now.part_2, now.part_3, now.part_4};
                           int slot = -1;
                           for (int i = 0; i < 4 && slot < 0; ++i) {
                               if (materials[i].id != 0 && scene.GetAssetName(parts_now[i]) == part) {
                                   slot = i;
                               }
                           }
                           for (int i = 0; i < 4 && slot < 0 && material != "-"; ++i) {
                               if (materials[i].id == 0) {
                                   slot = i;
                               }
                           }
                           if (slot < 0) {
                               if (material == "-") {
                                   continue;
                               }
                               result.Fail(document_.GetEntityPath(entity) + " has four materials over it already");
                               return;
                           }
                           int others = 0;
                           for (int i = 0; i < 4; ++i) {
                               others += i != slot && materials[i].id != 0 ? 1 : 0;
                           }
                           if (material == "-" && others == 0) {
                               document_.RemoveComponent(entity, document_.GetWorld().component<MaterialOverride>().id());
                               continue;
                           }
                           const std::string number = slot == 0 ? "" : "_" + std::to_string(slot + 1);
                           std::string error;
                           if (!document_.SetMember(entity, "MaterialOverride.material" + number, material, error) ||
                               !document_.SetMember(entity, "MaterialOverride.part" + number, part.empty() || material == "-" ? "-" : part, error)) {
                               result.Fail(error);
                               return;
                           }
                       }
                   }});

    const CommandParameter wait = Argument("wait", "bool", "0: goes on meanwhile", false, "1 from another program, 0 in the window");
    commands_.Add({"shader.list", "List shaders", "The project's material shaders and the cooked ones materials may use, with what they declare.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       JsonWriter json;
                       json.BeginArray();
                       const std::vector<ShaderFile> files = shader_builder_.List();
                       for (const std::string& shader : ListShaderNames()) {
                           const auto file = std::find_if(files.begin(), files.end(), [&](const ShaderFile& one) { return one.name == shader; });
                           json.BeginObject().Key("name").Text(shader);
                           if (file != files.end()) {
                               json.Key("source").Text(file->path).Key("outdated").Bool(shader_builder_.IsOutdated(*file));
                           }
                           const ShaderPackage* package = GetShaderPackage(shader);
                           json.Key("built").Bool(package != nullptr);
                           if (package != nullptr) {
                               json.Key("parameters").BeginArray();
                               for (const ShaderParameter& parameter : package->parameters.parameters) {
                                   json.BeginObject().Key("name").Text(parameter.name).Key("type").Text(ShaderValueTypeName(parameter)).Key("default").Text(DefaultText(*package, parameter)).EndObject();
                               }
                               json.EndArray().Key("textures").BeginArray();
                               for (const ShaderTexture& texture : package->textures) {
                                   json.Text(texture.name);
                               }
                               json.EndArray();
                           }
                           json.EndObject();
                           result.message += (result.message.empty() ? "" : "\n") + shader;
                       }
                       result.data = json.EndArray().GetText();
                   }});
    commands_.Add({"shader.new", "New shader", "Makes a material shader in the project's shaders folder, builds it, and opens it in a text editor when a person asks.", CommandKind::File,
                   {Argument("name", "text", "its name: letters, digits and _", true), Argument("material", "text", "also makes a material that uses it, of this name", false, "none"), wait}, "",
                   [this](CommandCall& call, R& result) {
                       std::string error;
                       if (!shader_builder_.IsAvailable(error)) {
                           result.Fail(error);
                           return;
                       }
                       const std::string shader = call.Get("name");
                       if (!IsProjectName(shader)) {
                           result.Fail("\"" + shader + "\" cannot be a shader's name: letters, digits and _, not starting with a digit");
                           result.error.argument = "name";
                           return;
                       }
                       const fs::path path = fs::path(project_.GetPath(project_.shaders)) / (shader + ".material.hlsl");
                       std::error_code ec;
                       if (fs::exists(path, ec)) {
                           result.Fail("there is a shader " + shader, {"another name"});
                           result.error.argument = "name";
                           return;
                       }
                       fs::create_directories(path.parent_path(), ec);
                       std::ofstream(path, std::ios::binary) << ShaderBuilder::MakeSource(shader);
                       if (!fs::exists(path, ec)) {
                           result.Fail("cannot write " + path.string());
                           return;
                       }
                       seen_shaders_ = new_shaders_ = LookAtFiles(project_.GetPath(project_.shaders), ".hlsl");
                       if (call.Has("material")) {
                           const std::string material_name = call.Get("material");
                           if (!IsFileName(material_name) || fs::exists(MaterialPath(material_name), ec)) {
                               result.Fail("\"" + material_name + "\" is no name for a new material");
                               result.error.argument = "material";
                               return;
                           }
                           MaterialAsset material;
                           material.shader = shader;
                           if (!WriteMaterialFile(material_name, WriteMaterial(material), true, error)) {
                               result.Fail(error);
                               return;
                           }
                           ShowMaterial(material_name);
                       }
                       if (call.author == "person") {
                           commands_.Run("files.open path=\"" + path.generic_string() + "\"", "person");
                       }
                       const bool waits = call.GetBool("wait", answering_ || headless_ || call.author == "script") && !renderer_.IsInFrame();
                       if (!BuildShaders({{shader, path.string()}}, waits, error)) {
                           result.Fail(error);
                           return;
                       }
                       result.message = "made " + path.string();
                       result.data = JsonWriter().BeginObject().Key("path").Text(path.string()).EndObject().GetText();
                   }});
    commands_.Add({"shader.build", "Build shaders", "Builds the project's material shaders that changed (also done by itself); what uses them is drawn by the new ones. Errors are data, and in the Problems window.",
                   CommandKind::File, {Argument("name", "text", "only this one, changed or not", false, "all that changed"), wait}, "", [this](CommandCall& call, R& result) {
                       std::vector<ShaderFile> build;
                       for (const ShaderFile& shader : shader_builder_.List()) {
                           if (call.Has("name") ? shader.name == call.Get("name") : shader_builder_.IsOutdated(shader)) {
                               build.push_back(shader);
                           }
                       }
                       if (call.Has("name") && build.empty()) {
                           result.Fail("the project has no shader \"" + call.Get("name") + "\"", ListShaderNames());
                           result.error.argument = "name";
                           return;
                       }
                       if (build.empty()) {
                           shader_messages_.clear();
                           result.message = "all shaders are up to date";
                           return;
                       }
                       std::string error;
                       const bool waits = call.GetBool("wait", answering_ || headless_ || call.author == "script") && !renderer_.IsInFrame();
                       if (!BuildShaders(build, waits, error)) {
                           result.Fail(error);
                           return;
                       }
                       if (waits) {
                           FillShaderResult(result);
                       } else {
                           result.message = "building";
                       }
                   }});
    commands_.Add({"shader.status", "Shaders' state", "Whether shaders are being built, and the errors and warnings of the last build.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       R status;
                       FillShaderResult(status);
                       result.data = status.data;
                       result.message = shader_builder_.IsRunning() ? "building" : status.ok ? "ready" : status.error.reason;
                   }});
}

void EditorApp::FillShaderResult(CommandResult& result) const {
    JsonWriter json;
    json.BeginObject().Key("building").Bool(shader_builder_.IsRunning());
    for (const bool is_error : {true, false}) {
        json.Key(is_error ? "errors" : "warnings").BeginArray();
        for (const BuildMessage& message : shader_messages_) {
            if (message.is_error == is_error) {
                json.BeginObject().Key("file").Text(message.file).Key("line").Integer(message.line).Key("column").Integer(message.column).Key("text").Text(message.text).EndObject();
            }
        }
        json.EndArray();
    }
    result.data = json.EndObject().GetText();
    for (const BuildMessage& message : shader_messages_) {
        if (message.is_error) {
            const std::string data = result.data;
            result.Fail(message.text);
            result.data = data;
            result.error.file = message.file;
            result.error.line = message.line;
            return;
        }
    }
    result.message = "shaders are built";
}

// The project's own, and those of the asset list.
std::vector<std::string> EditorApp::ListShaderNames() const {
    std::vector<std::string> names = shader_assets_;
    for (const ShaderFile& shader : shader_builder_.List()) {
        if (std::find(names.begin(), names.end(), shader.name) == names.end()) {
            names.push_back(shader.name);
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

// Comments and blank lines before a line that is still there stay before it.
std::string EditorApp::KeepComments(const std::string& old_text, const std::string& new_text) {
    const auto key_of = [](const std::string& line) {
        std::istringstream words(line);
        std::string first;
        std::string second;
        words >> first;
        if (first == "texture" || first == "parameter") {
            words >> second;
        }
        return first + " " + second;
    };
    std::map<std::string, std::string> before;
    std::string waiting;
    std::istringstream old_stream(old_text);
    for (std::string line; std::getline(old_stream, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#') {
            waiting += line + "\n";
        } else {
            before[key_of(line)] = waiting;
            waiting.clear();
        }
    }
    std::string text;
    std::istringstream new_stream(new_text);
    for (std::string line; std::getline(new_stream, line);) {
        const auto kept = before.find(key_of(line));
        text += (kept != before.end() ? kept->second : std::string()) + line + "\n";
    }
    return text + waiting;
}

// --- The window ---

void EditorApp::ShowMaterial(const std::string& name) {
    shown_material_ = name;
    closed_windows_.erase("Material");
    focus_window_ = "Material";
}

void EditorApp::MaterialWindow() {
    if (config_.material_folder.empty()) {
        ImGui::TextDisabled("The project has no folder of materials.");
        return;
    }
    if (shown_material_.empty() && !materials_.empty()) {
        shown_material_ = materials_[0];
    }
    ImGui::SetNextItemWidth(-200.0f);
    if (ImGui::BeginCombo("##material", shown_material_.empty() ? "no material" : shown_material_.c_str())) {
        for (const std::string& name : materials_) {
            ui_.Selectable("material.show", {{"name", name}}, name.c_str(), name == shown_material_);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ui_.SmallButton("material.new", {}, "new");
    ImGui::SameLine();
    ui_.SmallButton("shader.new", {}, "new shader");
    if (!material_undo_.empty()) {
        ui_.SmallButton("material.undo", {}, "undo");
        ImGui::SameLine();
    }
    if (!material_redo_.empty()) {
        ui_.SmallButton("material.redo", {}, "redo");
    }
    if (shown_material_.empty()) {
        return;
    }
    const std::string name = shown_material_;
    MaterialAsset material;
    CommandResult read;
    const TextureHandle picture = thumbnails_.Get("material_large", name);
    const float side = std::min(220.0f, ImGui::GetContentRegionAvail().x);
    if (picture.id != 0) {
        ImGui::Image(static_cast<ImTextureID>(renderer_.GetDebugUiTexture(picture)), ImVec2(side, side));
    } else {
        ImGui::Dummy(ImVec2(side, side));
    }
    if (!document_.GetSelectedEntities().empty()) {
        ui_.SmallButton("entity.set_material", {{"material", name}}, "give to the selected");
    }
    if (!ReadMaterial(name, material, read)) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "%s", read.error.reason.c_str());
        return;
    }
    const auto& errors = document_.GetScene().GetMaterialErrors();
    const auto error = errors.find(name);
    const std::string wrong = error != errors.end() ? error->second : thumbnails_.GetMaterialError(name);
    if (!wrong.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.3f, 1.0f));
        ImGui::TextWrapped("%s", wrong.c_str());
        ImGui::PopStyleColor();
    }
    for (const MaterialMember& member : ListMembers(material)) {
        MaterialWidget(name, material, member);
    }
    if (!material.shader.empty()) {
        const std::vector<ShaderFile> files = shader_builder_.List();
        const auto file = std::find_if(files.begin(), files.end(), [&](const ShaderFile& one) { return one.name == material.shader; });
        if (file != files.end()) {
            ui_.SmallButton("files.open", {{"path", file->path}}, "open the shader");
        }
    }
}

// One value: while it is dragged only shown, when it is let go written into the file by material.set.
void EditorApp::MaterialWidget(const std::string& material_name, MaterialAsset& material, const MaterialMember& member) {
    const std::string* set = material.Find(member.name);
    const std::string now = set != nullptr ? *set : member.initial;
    const std::string label = (member.name.compare(0, 8, "texture.") == 0 || member.name.compare(0, 10, "parameter.") == 0 ? member.name.substr(member.name.find('.') + 1) : member.name) +
                              "##" + member.name;
    const auto run = [&](const std::string& value) { ui_.Run("material.set", {{"name", material_name}, {"member", member.name}, {"value", value}}); };
    const auto live = [&](const std::string& value) {
        MaterialAsset changed = material;
        std::string error;
        if (changed.Set(member.name, value, error)) {
            live_material_ = material_name;
            live_material_text_ = WriteMaterial(changed);
            live_value_ = value;
            MaterialsChanged(material_name);
        }
    };
    const auto let_go = [&]() {
        if (ImGui::IsItemDeactivatedAfterEdit() && live_material_ == material_name) {
            run(live_value_);
        }
    };
    if (set == nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_TextDisabled));  // not set: the one below shows through
    }
    float numbers[4] = {};
    const bool ranged = member.minimum < member.maximum;
    const std::string& type = member.type;
    if (type == "shader" || type == "texture" || type == "choice") {
        if (ImGui::BeginCombo(label.c_str(), now.empty() ? "-" : now.c_str())) {
            const std::vector<std::string> choices = type == "shader" ? ListShaderNames() : type == "texture" ? textures_ : member.choices;
            if (type != "choice") {
                ui_.Selectable("material.set", {{"name", material_name}, {"member", member.name}, {"value", "-"}}, "-", now == "-");
            }
            for (const std::string& choice : choices) {
                ui_.Selectable("material.set", {{"name", material_name}, {"member", member.name}, {"value", choice}}, choice.c_str(), choice == now);
            }
            ImGui::EndCombo();
        }
    } else if (type == "bool") {
        bool on = now == "1";
        if (ImGui::Checkbox(label.c_str(), &on)) {  // command: material.set
            run(on ? "1" : "0");
        }
    } else if (type == "color" || (type == "float3" && member.name.find("color") != std::string::npos) || (type == "float3" && member.name.find("tint") != std::string::npos)) {
        const int count = type == "color" ? 4 : 3;
        ReadFloats(now, numbers, count);
        const ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR;
        if (count == 4 ? ImGui::ColorEdit4(label.c_str(), numbers, flags) : ImGui::ColorEdit3(label.c_str(), numbers, flags)) {
            live(FormatFloats(numbers, count));
        }
        let_go();
    } else if (type == "float" || type == "float2" || type == "float3" || type == "float4" || type == "vec2") {
        const int count = type == "float" ? 1 : type == "float2" || type == "vec2" ? 2 : type == "float3" ? 3 : 4;
        ReadFloats(now, numbers, count);
        if (ImGui::DragScalarN(label.c_str(), ImGuiDataType_Float, numbers, count, 0.005f, nullptr, nullptr, "%.3f")) {
            for (float& number : numbers) {
                number = ranged ? std::clamp(number, static_cast<float>(member.minimum), static_cast<float>(member.maximum)) : number;
            }
            live(FormatFloats(numbers, count));
        }
        let_go();
    } else {
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer), "%s", now.c_str());
        if (ImGui::InputText(label.c_str(), buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
            run(buffer);
        }
    }
    if (set == nullptr) {
        ImGui::PopStyleColor();
    }
    ShowTooltip(member.description + "\n" + member.name + (set == nullptr ? "   (not set here)" : ""));
    if (set != nullptr && member.name != "shader") {
        ImGui::SameLine();
        ImGui::PushID(member.name.c_str());
        ui_.SmallButton("material.set", {{"name", material_name}, {"member", member.name}, {"value", ""}}, "x");
        ImGui::PopID();
    }
}

} // namespace poligon
