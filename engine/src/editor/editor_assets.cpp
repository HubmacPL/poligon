// The project's assets: importing, the asset list's settings, what a model holds, animations and sounds
// looked at and heard.
#include "editor_app.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>

#include "json_writer.h"
#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/audio/audio.h"
#include "poligon/core/image.h"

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
    std::string text = stream.str();
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

// What an asset of the list can be set to, beside its source (docs/en/assets.md).
const struct {
    const char* kind;
    const char* name;
    const char* text;
} kSettings[] = {
    {"texture", "format", "bc1 color, bc3 color with transparency, bc4 one channel, bc5 normal map, rgba8 uncompressed"},
    {"texture", "color", "1 colors, 0 data (normals, roughness)"},
    {"texture", "cutout", "the alpha cutoff, for mipmaps of leaves"},
    {"texture", "max_size", "larger images are halved until they fit"},
    {"texture", "channels", "which channels of the image: r, g, b, a, 0, 1"},
    {"model", "lod", "a simpler level's file, most detailed first; may repeat"},
    {"model", "impostor", "a baked impostor file, or bake"},
    {"model", "impostor_frames", "pictures per side, 2 to 32"},
    {"model", "impostor_size", "pixels of each"},
    {"model", "max_size", "largest size of its textures"},
    {"model", "root_motion", "the joint whose motion moves the character"},
    {"model", "root_motion_vertical", "1: also up and down"},
    {"model", "root_motion_turn", "0: without turns"},
    {"model", "keep_joint", "a joint no vertex follows to keep, * for all; may repeat"},
    {"model", "occlusion_direct", "how much its occlusion maps also darken direct light, 0 to 1"},
    {"model", "blend_as_cutout", "a blended material cooked as a cut-out, * for all; may repeat"},
    {"model", "plant_distances", "how far each level of detail is drawn"},
    {"model", "plant_wind", "how it bends and flutters in the wind"},
};

// One asset's lines in the list's text: [first, last).
struct Block {
    std::string kind;
    std::string name;
    size_t first = 0;
    size_t last = 0;
};

std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) {
        lines.push_back(line);
    }
    return lines;
}

std::string JoinLines(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}

std::string Word(const std::string& line, size_t index) {
    std::istringstream words(line.substr(0, line.find('#')));
    std::string word;
    for (size_t i = 0; i <= index; ++i) {
        if (!(words >> word)) {
            return std::string();
        }
    }
    return word;
}

// The rest of a line after its first word, without a comment.
std::string Value(const std::string& line) {
    const std::string own = line.substr(0, line.find(" #"));
    const size_t start = own.find_first_not_of(" \t");
    const size_t space = start == std::string::npos ? start : own.find_first_of(" \t", start);
    const size_t value = space == std::string::npos ? space : own.find_first_not_of(" \t", space);
    return value == std::string::npos ? std::string() : own.substr(value, own.find_last_not_of(" \t") - value + 1);
}

std::vector<Block> FindBlocks(const std::vector<std::string>& lines) {
    std::vector<Block> blocks;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string kind = Word(lines[i], 0);
        if (kind == "texture" || kind == "model" || kind == "shader" || kind == "sound") {
            blocks.push_back({kind, Word(lines[i], 1), i, i + 1});
        } else if (!blocks.empty() && !kind.empty()) {
            blocks.back().last = i + 1;
        }
    }
    return blocks;
}

bool IsAssetName(const std::string& name) {
    return !name.empty() && name.find("..") == std::string::npos && name.front() != '/' &&
           name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./") == std::string::npos;
}

// The images and buffers a glTF file names beside itself.
std::vector<std::string> FindGltfFiles(const std::string& text) {
    std::vector<std::string> files;
    static const std::regex kUri("\"uri\"\\s*:\\s*\"([^\"]+)\"");
    for (std::sregex_iterator match(text.begin(), text.end(), kUri), end; match != end; ++match) {
        const std::string uri = (*match)[1].str();
        if (uri.compare(0, 5, "data:") != 0) {
            files.push_back(uri);
        }
    }
    return files;
}

std::string KindOfFile(const fs::path& path) {
    std::string ending = path.extension().string();
    std::transform(ending.begin(), ending.end(), ending.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* image : {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".hdr"}) {
        if (ending == image) {
            return "texture";
        }
    }
    if (ending == ".wav" || ending == ".ogg") {
        return "sound";
    }
    return ending == ".pshader" ? "shader" : "model";
}

} // namespace

bool EditorApp::WriteAssetList(const std::string& text, std::string& error) {
    AssetList list;
    if (!ParseAssetList(text, list, error)) {
        return false;
    }
    std::ofstream file(config_.asset_list, std::ios::binary);
    file << text;
    file.flush();
    if (!file) {
        error = "cannot write " + config_.asset_list;
        return false;
    }
    return true;
}

// A changed list is cooked at once from outside a frame, otherwise by the watch.
void EditorApp::CookNow(CommandResult& result) {
    ReadAssetNames();
    if (renderer_.IsInFrame() || project_.path.empty()) {
        result.message += (result.message.empty() ? "" : "; ") + std::string("cooked in a moment");
        return;
    }
    std::string text;
    if (!Cook(text)) {
        result.Fail(text);
        return;
    }
    result.message += (result.message.empty() ? "" : "; ") + text;
    seen_sources_.clear();  // looked at: nothing to cook again
}

const LoadedModel* EditorApp::FindLoadedModel(const std::string& name, CommandResult& result) {
    std::string error;
    const LoadedModel* model = assets_ != nullptr ? assets_->LoadModel(renderer_, name, error) : nullptr;
    if (model == nullptr) {
        result.Fail(assets_ == nullptr ? "there are no cooked assets" : error, models_);
        result.error.argument = "model";
    }
    return model;
}

// A model in a pose of one of its clips, all of it in the picture.
bool EditorApp::DrawPose(const std::string& name, int clip, float time, float turn_degrees, RenderTargetHandle target) {
    flecs::world world;
    RegisterEngineTypes(world);
    SceneServices services;
    services.renderer = &renderer_;
    services.assets = assets_;
    Scene scene(world, services);
    const flecs::entity entity = scene.CreateEntity();
    entity.set<ModelRenderer>({scene.GetAssetRef(name), true});
    Animator animator;
    animator.clip = clip;
    animator.time = time;
    animator.speed = 0.0f;
    entity.set<Animator>(animator);
    const LoadedModel* model = scene.GetModel(entity);
    if (model == nullptr) {
        return false;
    }
    world.progress(1.0e-6f);
    world.progress(1.0e-6f);
    const glm::vec3 middle = 0.5f * (model->model.bounds_min + model->model.bounds_max);
    const float radius = std::max(0.01f, 0.5f * glm::length(model->model.bounds_max - model->model.bounds_min));
    Camera camera;
    camera.vertical_fov_degrees = 30.0f;
    const float distance = radius / std::sin(glm::radians(15.0f));
    const float turn = glm::radians(turn_degrees);
    camera.position = glm::dvec3(middle + glm::vec3(std::sin(turn), 0.25f, std::cos(turn)) * distance);
    camera.target = glm::dvec3(middle);
    camera.near_plane = std::max(0.001f, distance - radius * 3.0f);
    camera.far_plane = distance + 4.0f * radius;
    DirectionalLight light;
    light.direction = {-0.4f, -0.8f, -0.6f};
    Environment environment;
    environment.shadows = false;
    const PostSettings kept = renderer_.GetPostSettings();
    PostSettings post;
    post.auto_exposure = false;
    post.temporal_aa = false;
    renderer_.SetPostSettings(post);
    renderer_.BeginFrame(camera, light, environment, target);
    scene.Draw(renderer_);
    renderer_.EndFrame();
    renderer_.SetPostSettings(kept);
    return true;
}

// Before the frame: the pose the Animation window shows.
void EditorApp::UpdateAnimation() {
    if (!animation_visible_ || animation_model_.empty() || assets_ == nullptr) {
        return;
    }
    animation_visible_ = false;
    const LoadedModel* model = assets_->FindModel(animation_model_);
    if (model == nullptr) {
        std::string error;
        model = failed_.count(animation_model_) == 0 ? assets_->LoadModel(renderer_, animation_model_, error) : nullptr;
        if (model == nullptr) {
            failed_.insert(animation_model_);
            return;
        }
    }
    if (animation_target_.id == 0) {
        animation_target_ = renderer_.CreateRenderTarget(320, 320);
    }
    const int clips = model->animations != nullptr ? model->animations->GetClipCount() : 0;
    animation_clip_ = std::clamp(animation_clip_, -1, clips - 1);
    if (animation_playing_ && animation_clip_ >= 0) {
        const float length = model->animations->GetClipDuration(animation_clip_);
        animation_time_ = length > 0.0f ? std::fmod(animation_time_ + ImGui::GetIO().DeltaTime, length) : 0.0f;
    }
    DrawPose(animation_model_, animation_clip_, animation_time_, animation_turn_, animation_target_);
}

void EditorApp::AddAssetCommands() {
    const auto has_list = [this](R& result) {
        if (config_.asset_list.empty()) {
            result.Fail("there is no asset list (open a project)");
            return false;
        }
        return true;
    };
    const auto find = [this, has_list](const CommandCall& call, R& result, std::vector<std::string>& lines, Block& block) {
        if (!has_list(result)) {
            return false;
        }
        lines = SplitLines(ReadText(config_.asset_list));
        std::vector<std::string> names;
        for (const Block& one : FindBlocks(lines)) {
            names.push_back(one.name);
            if (one.name == call.Get("name")) {
                block = one;
                return true;
            }
        }
        result.Fail("the asset list has no \"" + call.Get("name") + "\"", names);
        result.error.argument = "name";
        return false;
    };
    const CommandParameter name = Argument("name", "text", "the asset's name", true);
    CommandParameter kind = Argument("kind", "text", "what it is", false, "by the file's ending");
    kind.choices = {"model", "texture", "sound", "shader"};
    commands_.Add({"asset.list", "List assets", "Every asset of the project's list, with its kind and source.", CommandKind::Query, {}, "", [this, has_list](CommandCall&, R& result) {
                       if (!has_list(result)) {
                           return;
                       }
                       const std::vector<std::string> lines = SplitLines(ReadText(config_.asset_list));
                       JsonWriter json;
                       json.BeginArray();
                       for (const Block& block : FindBlocks(lines)) {
                           std::string source;
                           for (size_t i = block.first; i < block.last; ++i) {
                               source = Word(lines[i], 0) == "source" ? Value(lines[i]) : source;
                           }
                           json.BeginObject().Key("name").Text(block.name).Key("kind").Text(block.kind).Key("source").Text(source).EndObject();
                           result.message += (result.message.empty() ? "" : "\n") + block.kind + " " + block.name + "  " + source;
                       }
                       result.data = json.EndArray().GetText();
                   }});
    commands_.Add({"asset.get", "Asset's settings", "The lines an asset has in the list, and the settings its kind can have.", CommandKind::Query, {name}, "", [find](CommandCall& call, R& result) {
                       std::vector<std::string> lines;
                       Block block;
                       if (!find(call, result, lines, block)) {
                           return;
                       }
                       JsonWriter json;
                       json.BeginObject().Key("kind").Text(block.kind).Key("lines").BeginArray();
                       for (size_t i = block.first + 1; i < block.last; ++i) {
                           if (!Word(lines[i], 0).empty()) {
                               json.Text(lines[i]);
                           }
                           result.message += (result.message.empty() ? "" : "\n") + lines[i];
                       }
                       json.EndArray().Key("settings").BeginArray();
                       for (const auto& setting : kSettings) {
                           if (block.kind == setting.kind) {
                               json.BeginObject().Key("name").Text(setting.name).Key("description").Text(setting.text).EndObject();
                           }
                       }
                       result.data = json.EndArray().EndObject().GetText();
                   }});
    commands_.Add({"asset.set", "Set in the asset list", "Sets one line of an asset (asset.get lists them), and cooks it. A wrong value changes nothing and names why.", CommandKind::File,
                   {name, Argument("setting", "text", "the line's first word", true), Argument("value", "text", "the rest; empty: takes all such lines away", true),
                    Argument("add", "bool", "1: another line beside those there are (lod, keep_joint)", false, "0")},
                   "", [this, find](CommandCall& call, R& result) {
                       std::vector<std::string> lines;
                       Block block;
                       if (!find(call, result, lines, block)) {
                           return;
                       }
                       const std::string setting = call.Get("setting");
                       const std::string value = call.Get("value");
                       if (setting.empty() || setting.find_first_of(" \t#\n") != std::string::npos || value.find('\n') != std::string::npos || setting == "model" || setting == "texture" ||
                           setting == "sound" || setting == "shader") {
                           result.Fail("\"" + setting + "\" is no setting of an asset");
                           result.error.argument = "setting";
                           return;
                       }
                       bool done = false;
                       for (size_t i = block.first + 1; i < block.last;) {
                           if (Word(lines[i], 0) != setting || call.GetBool("add")) {
                               ++i;
                               continue;
                           }
                           if (value.empty() || done) {
                               lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
                               --block.last;
                               done = true;
                               continue;
                           }
                           lines[i] = setting + " " + value;
                           done = true;
                           ++i;
                       }
                       if (!done && !value.empty()) {
                           lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(block.last), setting + " " + value);
                       }
                       std::string error;
                       if (!WriteAssetList(JoinLines(lines), error)) {
                           result.Fail(error);
                           result.error.argument = "value";
                           result.error.file = config_.asset_list;
                           return;
                       }
                       CookNow(result);
                   }});
    commands_.Add({"asset.add", "Add to the asset list", "Adds an asset whose source is in the project's folder of sources already, and cooks it.", CommandKind::File,
                   {name, Argument("source", "text", "the file, relative to the folder of sources", true), kind}, "", [this, has_list](CommandCall& call, R& result) {
                       if (!has_list(result)) {
                           return;
                       }
                       if (!IsAssetName(call.Get("name"))) {
                           result.Fail("\"" + call.Get("name") + "\" is no asset's name: letters, digits, _ - . and /");
                           result.error.argument = "name";
                           return;
                       }
                       std::error_code ec;
                       const fs::path source = fs::path(project_.GetPath(project_.asset_sources)) / call.Get("source");
                       if (!fs::is_regular_file(source, ec)) {
                           result.Fail("there is no " + source.string());
                           result.error.argument = "source";
                           return;
                       }
                       const std::string text = ReadText(config_.asset_list) + "\n" + call.Get("kind", KindOfFile(source)) + " " + call.Get("name") + "\nsource " + call.Get("source") + "\n";
                       std::string error;
                       if (!WriteAssetList(text, error)) {
                           result.Fail(error);
                           result.error.file = config_.asset_list;
                           return;
                       }
                       result.message = "added " + call.Get("name");
                       CookNow(result);
                   }});
    commands_.Add({"asset.import", "Import file", "Copies a model, image or sound (a .gltf with the files it names) into the project's folder of sources, adds it to the asset list and cooks it.", CommandKind::File,
                   {Argument("path", "path", "the file to copy", true), Argument("name", "text", "the asset's name", false, "the file's"), kind,
                    Argument("overwrite", "bool", "1: also over files of these names", false, "0")},
                   "", [this, has_list](CommandCall& call, R& result) {
                       if (!has_list(result)) {
                           return;
                       }
                       const fs::path from = call.Get("path");
                       std::error_code ec;
                       if (!fs::is_regular_file(from, ec)) {
                           result.Fail("there is no file " + from.string());
                           result.error.argument = "path";
                           return;
                       }
                       std::string asset = call.Get("name", from.stem().string());
                       std::replace(asset.begin(), asset.end(), ' ', '_');
                       if (!IsAssetName(asset)) {
                           result.Fail("\"" + asset + "\" is no asset's name: letters, digits, _ - . and /", {"name="});
                           result.error.argument = "name";
                           return;
                       }
                       const fs::path sources = project_.GetPath(project_.asset_sources);
                       const fs::path folder = sources / fs::path(asset).parent_path() / fs::path(asset).filename();
                       std::vector<std::pair<fs::path, fs::path>> copies = {{from, folder / from.filename()}};
                       if (from.extension() == ".gltf") {
                           for (const std::string& beside : FindGltfFiles(ReadText(from))) {
                               const fs::path relative = fs::path(beside).lexically_normal();
                               if (relative.is_absolute() || *relative.begin() == "..") {
                                   result.Fail(from.string() + " names a file outside its own folder: " + beside);
                                   return;
                               }
                               copies.emplace_back(from.parent_path() / relative, folder / relative);
                           }
                       }
                       for (const auto& [source, target] : copies) {
                           if (!fs::is_regular_file(source, ec)) {
                               result.Fail("there is no " + source.string() + ", which the file names");
                               return;
                           }
                           if (fs::exists(target, ec) && !call.GetBool("overwrite") && !fs::equivalent(source, target, ec)) {
                               result.Fail("there is " + target.string() + " already", {"overwrite=1", "name="});
                               return;
                           }
                       }
                       for (const auto& [source, target] : copies) {
                           fs::create_directories(target.parent_path(), ec);
                           fs::copy_file(source, target, fs::copy_options::overwrite_existing, ec);
                           if (ec && !fs::equivalent(source, target)) {
                               result.Fail("cannot copy " + source.string() + ": " + ec.message());
                               return;
                           }
                       }
                       const std::string relative = fs::relative(folder / from.filename(), sources, ec).generic_string();
                       std::vector<std::string> lines = SplitLines(ReadText(config_.asset_list));
                       for (const Block& block : FindBlocks(lines)) {
                           if (block.name == asset) {
                               result.message = "copied over " + relative;
                               CookNow(result);
                               return;
                           }
                       }
                       std::string error;
                       if (!WriteAssetList(JoinLines(lines) + "\n" + call.Get("kind", KindOfFile(from)) + " " + asset + "\nsource " + relative + "\n", error)) {
                           result.Fail(error);
                           result.error.file = config_.asset_list;
                           return;
                       }
                       shown_asset_ = asset;
                       result.message = "imported " + asset + " (" + std::to_string(copies.size()) + (copies.size() == 1 ? " file)" : " files)");
                       result.data = JsonWriter().BeginObject().Key("name").Text(asset).Key("files").Integer(static_cast<long long>(copies.size())).EndObject().GetText();
                       CookNow(result);
                       // Files in centimeters come in a hundred times too large.
                       std::string load_error;
                       const LoadedModel* model = result.ok && assets_ != nullptr && std::find(models_.begin(), models_.end(), asset) != models_.end() ? assets_->LoadModel(renderer_, asset, load_error) : nullptr;
                       if (model != nullptr) {
                           const glm::vec3 size = model->model.bounds_max - model->model.bounds_min;
                           const float largest = std::max(size.x, std::max(size.y, size.z));
                           if (largest > 30.0f) {
                               char text[160];
                               std::snprintf(text, sizeof(text), "\nit is %.0f m large: in centimeters? An entity with it can have Transform.scale 0.01 0.01 0.01", static_cast<double>(largest));
                               result.message += text;
                           }
                       }
                   }});
    commands_.Add({"asset.remove", "Remove from the asset list", "Takes an asset out of the list; its source file stays.", CommandKind::File, {name}, "", [this, find](CommandCall& call, R& result) {
                       std::vector<std::string> lines;
                       Block block;
                       if (!find(call, result, lines, block)) {
                           return;
                       }
                       lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(block.first), lines.begin() + static_cast<std::ptrdiff_t>(block.last));
                       std::string error;
                       if (!WriteAssetList(JoinLines(lines), error)) {
                           result.Fail(error);
                           return;
                       }
                       ReadAssetNames();
                   }});
    commands_.Add({"asset.show", "Show asset", "Shows an asset in the Assets window.", CommandKind::View, {name}, "", [this](CommandCall& call, R&) {
                       shown_asset_ = call.Get("name");
                       closed_windows_.erase("Assets");
                       focus_window_ = "Assets";
                   }});
    const CommandParameter model = Argument("model", "text", "a model of the asset list", true);
    commands_.Add({"model.info", "What a model holds", "A model's size, triangles, materials, levels of detail, joints and clips.", CommandKind::Query, {model}, "", [this](CommandCall& call, R& result) {
                       const LoadedModel* loaded = FindLoadedModel(call.Get("model"), result);
                       if (loaded == nullptr) {
                           return;
                       }
                       const Model& data = loaded->model;
                       size_t triangles = 0;
                       for (const ModelInstance& instance : data.instances) {
                           triangles += data.meshes[static_cast<size_t>(instance.mesh_index)].indices.size() / 3;
                       }
                       const glm::vec3 size = data.bounds_max - data.bounds_min;
                       JsonWriter json;
                       json.BeginObject().Key("size").BeginArray().Number(static_cast<double>(size.x)).Number(static_cast<double>(size.y)).Number(static_cast<double>(size.z)).EndArray();
                       json.Key("triangles").Integer(static_cast<long long>(triangles)).Key("meshes").Integer(static_cast<long long>(data.meshes.size()));
                       json.Key("levels").Integer(static_cast<long long>(loaded->lod_models.size())).Key("impostor").Bool(loaded->impostor.id != 0);
                       json.Key("joints").Integer(static_cast<long long>(data.skeleton.joints.size())).Key("materials").BeginArray();
                       for (const ModelMaterial& material : data.materials) {
                           json.Text(material.name);
                       }
                       json.EndArray().Key("clips").BeginArray();
                       const int clips = loaded->animations != nullptr ? loaded->animations->GetClipCount() : 0;
                       for (int i = 0; i < clips; ++i) {
                           json.BeginObject().Key("name").Text(loaded->animations->GetClipName(i)).Key("seconds").Number(static_cast<double>(loaded->animations->GetClipDuration(i))).EndObject();
                       }
                       result.data = json.EndArray().EndObject().GetText();
                       char text[160];
                       std::snprintf(text, sizeof(text), "%.2f x %.2f x %.2f m, %zu triangles, %zu materials, %zu levels, %zu joints, %d clips", static_cast<double>(size.x),
                                     static_cast<double>(size.y), static_cast<double>(size.z), triangles, data.materials.size(), loaded->lod_models.size(), data.skeleton.joints.size(), clips);
                       result.message = text;
                   }});
    commands_.Add({"animation.show", "Show animation", "Plays a model's clip in the Animation window.", CommandKind::View,
                   {model, Argument("clip", "text", "the clip's name", false, "the first"), Argument("time", "number", "seconds: stands there instead of playing", false, "plays")}, "",
                   [this](CommandCall& call, R& result) {
                       const LoadedModel* loaded = FindLoadedModel(call.Get("model"), result);
                       if (loaded == nullptr) {
                           return;
                       }
                       const int clips = loaded->animations != nullptr ? loaded->animations->GetClipCount() : 0;
                       std::vector<std::string> names;
                       for (int i = 0; i < clips; ++i) {
                           names.push_back(loaded->animations->GetClipName(i));
                       }
                       const auto chosen = std::find(names.begin(), names.end(), call.Get("clip"));
                       if (call.Has("clip") && chosen == names.end()) {
                           result.Fail("the model has no clip \"" + call.Get("clip") + "\"", names);
                           result.error.argument = "clip";
                           return;
                       }
                       animation_model_ = call.Get("model");
                       animation_clip_ = call.Has("clip") ? static_cast<int>(chosen - names.begin()) : names.empty() ? -1 : 0;
                       animation_playing_ = !call.Has("time");
                       animation_time_ = static_cast<float>(call.GetNumber("time", 0.0));
                       closed_windows_.erase("Animation");
                       focus_window_ = "Animation";
                   }});
    commands_.Add({"animation.picture", "Picture of a pose", "Saves a picture of a model in a pose of one of its clips into a PNG file.", CommandKind::File,
                   {model, Argument("path", "path", "the PNG file", true), Argument("clip", "text", "the clip's name", false, "the rest pose"), Argument("time", "number", "seconds into it", false, "0"),
                    Argument("turn", "number", "degrees around the model", false, "30"), Argument("size", "integer", "pixels across", false, "512")},
                   "", [this](CommandCall& call, R& result) {
                       const LoadedModel* loaded = FindLoadedModel(call.Get("model"), result);
                       if (loaded == nullptr) {
                           return;
                       }
                       if (renderer_.IsInFrame()) {
                           result.Fail("a frame is being drawn: from the window's own list there is window.picture");
                           return;
                       }
                       int clip = -1;
                       if (call.Has("clip")) {
                           clip = loaded->animations != nullptr ? loaded->animations->FindClip(call.Get("clip").c_str()) : -1;
                           if (clip < 0) {
                               result.Fail("the model has no clip \"" + call.Get("clip") + "\"", {"model.info lists them"});
                               result.error.argument = "clip";
                               return;
                           }
                       }
                       const int size = std::clamp(static_cast<int>(call.GetNumber("size", 512)), 16, 4096);
                       if (picture_target_.id == 0) {
                           picture_target_ = renderer_.CreateRenderTarget(size, size);
                       }
                       renderer_.ResizeRenderTarget(picture_target_, size, size);
                       Image picture;
                       if (DrawPose(call.Get("model"), clip, static_cast<float>(call.GetNumber("time", 0.0)), static_cast<float>(call.GetNumber("turn", 30.0)), picture_target_)) {
                           renderer_.CaptureRenderTarget(picture_target_, picture);
                       }
                       if (picture.pixels.empty() || !SaveImageToPng(call.Get("path").c_str(), picture)) {
                           result.Fail("cannot write " + call.Get("path"));
                           result.error.argument = "path";
                           return;
                       }
                       result.message = "saved " + call.Get("path");
                   }});
    commands_.Add({"sound.play", "Play sound", "Plays a sound of the asset list and gives how long it is.", CommandKind::View, {Argument("sound", "text", "a sound of the asset list", true)}, "",
                   [this](CommandCall& call, R& result) {
                       if (audio_ == nullptr) {
                           AudioConfig config;
                           config.use_device = !headless_;
                           audio_ = std::make_unique<AudioSystem>(config);
                       }
                       std::vector<std::uint8_t> bytes;
                       const std::string sound = call.Get("sound");
                       std::string error;
                       if (assets_ == nullptr || (!assets_->ReadFile(sound + ".wav", bytes) && !assets_->ReadFile(sound + ".ogg", bytes))) {
                           result.Fail("no sound named \"" + sound + "\"", sounds_);
                           result.error.argument = "sound";
                           return;
                       }
                       const SoundHandle handle = audio_->LoadSoundFromMemory(bytes.data(), bytes.size(), error);
                       if (handle.id == 0) {
                           result.Fail(sound + ": " + error);
                           return;
                       }
                       if (playing_sound_.id != 0) {
                           audio_->Stop(playing_sound_);
                       }
                       playing_sound_ = audio_->Play(handle);
                       char text[64];
                       std::snprintf(text, sizeof(text), "%.2f s", static_cast<double>(audio_->GetSoundDuration(handle)));
                       result.message = text;
                       result.data = JsonWriter().BeginObject().Key("seconds").Number(static_cast<double>(audio_->GetSoundDuration(handle))).EndObject().GetText();
                   }});
    commands_.Add({"sound.stop", "Stop sound", "Stops the sound that is being played.", CommandKind::View, {}, "", [this](CommandCall&, R&) {
                       if (audio_ != nullptr && playing_sound_.id != 0) {
                           audio_->Stop(playing_sound_);
                       }
                   }});
}

// --- The windows ---

void EditorApp::AssetsWindow() {
    if (config_.asset_list.empty()) {
        ImGui::TextDisabled("No asset list: open a project.");
        return;
    }
    ui_.SmallButton("asset.import", {}, "import...");
    ImGui::SameLine();
    ui_.SmallButton("project.cook", {}, "cook");
    const std::vector<std::string> lines = SplitLines(ReadText(config_.asset_list));
    const std::vector<Block> blocks = FindBlocks(lines);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##asset", shown_asset_.empty() ? "choose an asset" : shown_asset_.c_str())) {
        for (const Block& block : blocks) {
            ui_.Selectable("asset.show", {{"name", block.name}}, (block.kind + "  " + block.name).c_str(), block.name == shown_asset_);
        }
        ImGui::EndCombo();
    }
    const auto found = std::find_if(blocks.begin(), blocks.end(), [this](const Block& block) { return block.name == shown_asset_; });
    if (found == blocks.end()) {
        return;
    }
    const Block block = *found;
    if (block.kind == "model" && assets_ != nullptr) {
        const TextureHandle picture = thumbnails_.Get("model", block.name);
        if (picture.id != 0) {
            ImGui::Image(static_cast<ImTextureID>(renderer_.GetDebugUiTexture(picture)), ImVec2(96.0f, 96.0f));
            ImGui::SameLine();
        }
        ImGui::BeginGroup();
        if (const LoadedModel* model = assets_->FindModel(block.name)) {
            const glm::vec3 size = model->model.bounds_max - model->model.bounds_min;
            ImGui::Text("%.2f x %.2f x %.2f m", static_cast<double>(size.x), static_cast<double>(size.y), static_cast<double>(size.z));
            ImGui::Text("%d materials, %d joints", static_cast<int>(model->model.materials.size()), static_cast<int>(model->model.skeleton.joints.size()));
            if (model->animations != nullptr) {
                ui_.SmallButton("animation.show", {{"model", block.name}}, "animations");
            }
        }
        ui_.SmallButton("model.info", {{"model", block.name}});
        ImGui::EndGroup();
    } else if (block.kind == "sound") {
        ui_.SmallButton("sound.play", {{"sound", block.name}});
        ImGui::SameLine();
        ui_.SmallButton("sound.stop");
    }
    ImGui::PushItemWidth(-140.0f);
    for (size_t i = block.first + 1; i < block.last; ++i) {
        const std::string setting = Word(lines[i], 0);
        if (setting.empty()) {
            continue;
        }
        char buffer[300];
        std::snprintf(buffer, sizeof(buffer), "%s", Value(lines[i]).c_str());
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::InputText(setting.c_str(), buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
            ui_.Run("asset.set", {{"name", block.name}, {"setting", setting}, {"value", buffer}});
        }
        for (const auto& known : kSettings) {
            if (setting == known.name && block.kind == known.kind) {
                ShowTooltip(known.text);
            }
        }
        if (setting != "source") {
            ImGui::SameLine();
            ui_.SmallButton("asset.set", {{"name", block.name}, {"setting", setting}, {"value", ""}}, "x");
        }
        ImGui::PopID();
    }
    ImGui::PopItemWidth();
    if (ImGui::BeginCombo("##setting", "add a setting")) {
        for (const auto& known : kSettings) {
            if (block.kind == known.kind && ImGui::Selectable(known.name)) {  // command: asset.set
                CommandCall call;
                call.name = "asset.set";
                call.arguments = {{"name", block.name}, {"setting", known.name}, {"add", "1"}};
                RunPerson(call);  // asks for the value
            }
            if (block.kind == known.kind) {
                ShowTooltip(known.text);
            }
        }
        ImGui::EndCombo();
    }
    ui_.SmallButton("asset.remove", {{"name", block.name}});
}

void EditorApp::AnimationWindow() {
    animation_visible_ = true;
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##model", animation_model_.empty() ? "choose a model" : animation_model_.c_str())) {
        for (const std::string& name : models_) {
            ui_.Selectable("animation.show", {{"model", name}}, name.c_str(), name == animation_model_);
        }
        ImGui::EndCombo();
    }
    const LoadedModel* model = assets_ != nullptr && !animation_model_.empty() ? assets_->FindModel(animation_model_) : nullptr;
    if (model == nullptr) {
        return;
    }
    if (animation_target_.id != 0) {
        const float side = std::min(320.0f, ImGui::GetContentRegionAvail().x);
        ImGui::Image(static_cast<ImTextureID>(renderer_.GetDebugUiTexture(renderer_.GetRenderTargetTexture(animation_target_))), ImVec2(side, side));
        if (ImGui::IsItemHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
            animation_turn_ -= ImGui::GetIO().MouseDelta.x;
        }
    }
    if (model->animations == nullptr) {
        ImGui::TextDisabled("It has no clips.");
        return;
    }
    if (animation_clip_ >= 0) {
        const float length = model->animations->GetClipDuration(animation_clip_);
        if (ImGui::SliderFloat("##time", &animation_time_, 0.0f, length, "%.2f s")) {
            animation_playing_ = false;
        }
        ImGui::SameLine();
        ui_.SmallButton("animation.show",
                        {{"model", animation_model_}, {"clip", model->animations->GetClipName(animation_clip_)}}, "play");
    }
    for (int i = 0; i < model->animations->GetClipCount(); ++i) {
        char label[160];
        std::snprintf(label, sizeof(label), "%s  %.2f s", model->animations->GetClipName(i), static_cast<double>(model->animations->GetClipDuration(i)));
        ui_.Selectable("animation.show", {{"model", animation_model_}, {"clip", model->animations->GetClipName(i)}}, label, i == animation_clip_);
    }
}

} // namespace poligon
