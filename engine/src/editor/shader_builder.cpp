// A project's material shaders, built while the editor runs.
#include "shader_builder.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "poligon/editor/project_template.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace poligon {

namespace {

namespace fs = std::filesystem;

constexpr char kEnding[] = ".material.hlsl";

std::string ReadText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

// The folder a CMake file sets a variable to; `package` stands for POLIGON_PACKAGE_DIR.
std::string ReadSet(const std::string& cmake, const std::string& variable, const std::string& package) {
    const size_t at = cmake.find("set(" + variable + " \"");
    if (at == std::string::npos) {
        return std::string();
    }
    const size_t start = at + 6 + variable.size();
    std::string value = cmake.substr(start, cmake.find('"', start) - start);
    const std::string mark = "${POLIGON_PACKAGE_DIR}";
    if (value.compare(0, mark.size(), mark) == 0) {
        value = package + value.substr(mark.size());
    }
    return value;
}

std::wstring Widen(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(static_cast<size_t>(std::max(size, 1)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), size);
    wide.resize(wide.size() - 1);
    return wide;
}

// Runs a program without a window; its exit code, or -1, and what it wrote.
int RunProgram(const std::string& command_line, std::string& output) {
    SECURITY_ATTRIBUTES inherit{};
    inherit.nLength = sizeof(inherit);
    inherit.bInheritHandle = TRUE;
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) {
        return -1;
    }
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = write;
    start.hStdError = write;
    PROCESS_INFORMATION process{};
    std::wstring line = Widen(command_line);
    const BOOL started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process);
    CloseHandle(write);
    if (!started) {
        output += "cannot start " + command_line + "\n";
        CloseHandle(read);
        return -1;
    }
    char buffer[4096];
    DWORD bytes = 0;
    while (ReadFile(read, buffer, sizeof(buffer), &bytes, nullptr) && bytes > 0) {
        output.append(buffer, bytes);
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(read);
    return static_cast<int>(code);
}

} // namespace

ShaderBuilder::ShaderBuilder(const Project& project, const std::string& program, const std::string& work) : project_(project), work_(work) {
    const std::string package = FindPoligonPackage(program);
    if (package.empty()) {
        return;
    }
    const std::string cmake = ReadText(fs::path(package) / "cmake" / "poligonConfig.cmake");
    library_ = ReadSet(cmake, "POLIGON_SHADER_LIBRARY_DIR", package);
    internal_ = ReadSet(cmake, "POLIGON_SHADER_INTERNAL_DIR", package);
    std::error_code ec;
    for (const fs::path& tool : {fs::absolute(program, ec).parent_path() / "poligon_shader_tool.exe", fs::path(package) / "shader_tool" / "poligon_shader_tool.exe"}) {
        if (tool_.empty() && fs::exists(tool, ec)) {
            tool_ = tool.string();
        }
    }
}

ShaderBuilder::~ShaderBuilder() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool ShaderBuilder::IsAvailable(std::string& error) const {
    if (project_.path.empty() || project_.shaders.empty() || project_.cooked.empty()) {
        error = "no project with a shaders folder is open";
        return false;
    }
    if (tool_.empty() || library_.empty() || internal_.empty()) {
        error = "there is no shader tool beside this editor (poligon_shader_tool of poligon-dev)";
        return false;
    }
    return true;
}

std::vector<ShaderFile> ShaderBuilder::List() const {
    std::vector<ShaderFile> shaders;
    const std::string folder = project_.path.empty() ? std::string() : project_.GetPath(project_.shaders);
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) {
        return shaders;
    }
    const size_t length = sizeof(kEnding) - 1;
    for (const auto& file : fs::recursive_directory_iterator(folder, ec)) {
        const std::string name = fs::relative(file.path(), folder, ec).generic_string();
        if (name.size() > length && name.compare(name.size() - length, length, kEnding) == 0) {
            shaders.push_back({name.substr(0, name.size() - length), file.path().string()});
        }
    }
    std::sort(shaders.begin(), shaders.end(), [](const ShaderFile& a, const ShaderFile& b) { return a.name < b.name; });
    return shaders;
}

std::string ShaderBuilder::GetPackagePath(const std::string& name) const {
    return (fs::path(project_.GetPath(project_.cooked)) / (name + ".pshader")).string();
}

std::string ShaderBuilder::GetDepfile(const std::string& name) const {
    return (fs::path(work_) / name / "shader.d").string();
}

bool ShaderBuilder::IsOutdated(const ShaderFile& shader) const {
    std::error_code ec;
    const fs::file_time_type built = fs::last_write_time(GetPackagePath(shader.name), ec);
    if (ec || fs::last_write_time(shader.path, ec) > built) {
        return true;
    }
    // Make's syntax: what it was made of after the first ": ", spaces in names as "\ ".
    const std::string text = ReadText(GetDepfile(shader.name));
    size_t at = text.find(": ");
    if (at == std::string::npos) {
        return true;
    }
    std::string name;
    for (at += 2; at <= text.size(); ++at) {
        const char character = at < text.size() ? text[at] : ' ';
        if (character == '\\' && at + 1 < text.size() && (text[at + 1] == ' ' || text[at + 1] == '\r' || text[at + 1] == '\n')) {
            if (text[at + 1] == ' ') {
                name += ' ';
            }
            ++at;
        } else if (character == ' ' || character == '\n' || character == '\r') {
            if (!name.empty()) {
                const fs::file_time_type time = fs::last_write_time(name, ec);
                if (ec || time > built) {
                    return true;
                }
            }
            name.clear();
        } else {
            name += character;
        }
    }
    return false;
}

bool ShaderBuilder::Start(const std::vector<ShaderFile>& shaders, std::string& error) {
    if (!IsAvailable(error)) {
        return false;
    }
    if (running_) {
        error = "shaders are being built";
        return false;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    running_ = true;
    finished_ = false;
    thread_ = std::thread(&ShaderBuilder::Run, this, shaders);
    return true;
}

void ShaderBuilder::Run(std::vector<ShaderFile> shaders) {
    built_.clear();
    messages_.clear();
    for (const ShaderFile& shader : shaders) {
        const fs::path output = GetPackagePath(shader.name);
        const fs::path work = fs::path(work_) / shader.name;
        std::error_code ec;
        fs::create_directories(output.parent_path(), ec);
        fs::create_directories(work, ec);
        // Beside it first: the one that is there stays when this one does not compile.
        const fs::path part = work / "new.pshader";
        const auto quoted = [](const std::string& text) { return "\"" + text + "\""; };
        const std::string line = quoted(tool_) + " material " + quoted(shader.path) + " " + quoted(part.string()) + " --name " +
                                 quoted(fs::path(shader.name).filename().string()) + " --library " + quoted(library_) + " --internal " + quoted(internal_) + " --work " +
                                 quoted(work.string()) + " --depfile " + quoted(GetDepfile(shader.name));
        std::string said;
        const int code = RunProgram(line, said);
        std::vector<BuildMessage> messages = ParseBuildOutput(said, fs::path(shader.path).parent_path().string());
        if (code == 0) {
            fs::rename(part, output, ec);
            if (ec) {
                messages.push_back({true, "", 0, 0, "", "cannot write " + output.string()});
            } else {
                fs::last_write_time(output, fs::file_time_type::clock::now(), ec);
                built_.push_back(shader.name);
            }
        } else if (std::none_of(messages.begin(), messages.end(), [](const BuildMessage& message) { return message.is_error; })) {
            messages.push_back({true, shader.path, 1, 0, "", said.empty() ? "the shader tool failed" : said});
        }
        messages_.insert(messages_.end(), messages.begin(), messages.end());
    }
    running_ = false;
    finished_ = true;
}

void ShaderBuilder::Wait() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool ShaderBuilder::TakeFinished(std::vector<std::string>& built, std::vector<BuildMessage>& messages) {
    if (!finished_.exchange(false)) {
        return false;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    built = built_;
    messages = messages_;
    return true;
}

std::string ShaderBuilder::MakeSource(const std::string& name) {
    return "// " + name +
           ": a material shader (Poligon, docs/en/shaders.md). Vertex, Light and Ambient may be added the same\n"
           "// way; what is left out is the engine's.\n"
           "#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_SKINNED | MATERIAL_PATH_INSTANCED)\n"
           "#define MATERIAL_HAS_SURFACE\n"
           "#define MATERIAL_HAS_PARAMETERS\n"
           "\n"
           "// What a material sets: names, types and the values it has when it sets none.\n"
           "struct MaterialParameters {\n"
           "    float3 tint;\n"
           "    float roughness;\n"
           "    float glow;\n"
           "};\n"
           "static const MaterialParameters kMaterialDefaults = {float3(1.0, 1.0, 1.0), 0.6, 0.0};\n"
           "\n"
           "#include \"poligon/material.hlsli\"\n"
           "\n"
           "POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)\n"
           "\n"
           "MaterialSurface Surface(SurfaceInput input) {\n"
           "    MaterialSurface surface = DefaultSurface(input);\n"
           "    float4 texel = base_color.Sample(base_color_sampler, input.uv0);\n"
           "    surface.base_color = texel.rgb * input.color.rgb * material.tint;\n"
           "    surface.alpha = texel.a * input.color.a;\n"
           "    surface.roughness = material.roughness;\n"
           "    surface.emission = surface.base_color * material.glow;\n"
           "    return surface;\n"
           "}\n";
}

} // namespace poligon
