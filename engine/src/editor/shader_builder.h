#pragma once

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "build_runner.h"
#include "poligon/scene/project.h"

namespace poligon {

// A material shader of the project: FOLDER/NAME.material.hlsl, built into the cooked folder as
// NAME.pshader.
struct ShaderFile {
    std::string name;
    std::string path;
};

// Builds a project's material shaders with poligon_shader_tool, on a thread of its own.
class ShaderBuilder {
public:
    // `program`: the editor's; the tool and the engine's shader files are found from it. `work`: where the
    // tool keeps its own files.
    ShaderBuilder(const Project& project, const std::string& program, const std::string& work);
    ~ShaderBuilder();

    // False when there is no tool (an editor outside a package) or no project.
    bool IsAvailable(std::string& error) const;
    std::vector<ShaderFile> List() const;
    // Not built yet, or older than its source or a file it includes.
    bool IsOutdated(const ShaderFile& shader) const;
    std::string GetPackagePath(const std::string& name) const;
    // Starts building these; false when a build is running or cannot be.
    bool Start(const std::vector<ShaderFile>& shaders, std::string& error);
    bool IsRunning() const { return running_; }
    void Wait();
    // True once after a build ended: what was built, and what was said.
    bool TakeFinished(std::vector<std::string>& built, std::vector<BuildMessage>& messages);
    // The text of a new material shader.
    static std::string MakeSource(const std::string& name);

private:
    std::string GetDepfile(const std::string& name) const;
    void Run(std::vector<ShaderFile> shaders);

    const Project& project_;
    std::string work_;
    std::string tool_;
    std::string library_;
    std::string internal_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> finished_{false};
    // Written by the thread before finished_, read after it.
    std::vector<std::string> built_;
    std::vector<BuildMessage> messages_;
};

} // namespace poligon
