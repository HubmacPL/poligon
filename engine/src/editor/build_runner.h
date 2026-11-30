#pragma once

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace poligon {

// One error or warning of a build, as data.
struct BuildMessage {
    bool is_error = true;
    std::string file;  // absolute when it can be found; empty for the linker's
    int line = 0;
    int column = 0;
    std::string code;  // "C2065", "LNK2019", "CMake"
    std::string text;
};

// The messages in the output of CMake, Ninja, the compiler, the linker and the shader compiler. Files that
// are not absolute are looked for in `folder`.
std::vector<BuildMessage> ParseBuildOutput(const std::string& output, const std::string& folder);

// Builds a game with the installed Build Tools on a thread of its own: configures it when it was not yet,
// then builds one target.
class BuildRunner {
public:
    enum class State { Idle, Running, Succeeded, Failed, Stopped };

    ~BuildRunner();
    // False when a build is running. `preset` is used to configure when `build_folder` has no build yet.
    bool Start(const std::string& source_folder, const std::string& build_folder, const std::string& preset, const std::string& target);
    // A program of ours instead (a release), run in the compiler's environment; `folder` as source_folder.
    bool StartProgram(const std::string& folder, const std::string& command_line);
    // Ends the compiler and everything it started.
    void Stop();
    State GetState() const { return state_; }
    bool IsRunning() const { return state_ == State::Running; }
    // True once after a build ended.
    bool TakeFinished();
    double GetSeconds() const;
    std::string GetOutput() const;
    std::vector<BuildMessage> GetMessages() const;

private:
    bool Prepare(const std::string& folder);
    void Finish(std::chrono::steady_clock::time_point start, int code);
    void Run(std::string source_folder, std::string build_folder, std::string preset, std::string target);
    int RunProgram(const std::wstring& command_line, const std::wstring& folder);
    bool PrepareEnvironment();

    std::thread thread_;
    std::atomic<State> state_{State::Idle};
    std::atomic<bool> finished_{false};
    std::atomic<bool> stop_{false};
    mutable std::mutex mutex_;
    std::string output_;
    std::string folder_;
    double seconds_ = 0.0;
    void* job_ = nullptr;
    // The compiler's environment, found at the first build: "NAME=VALUE\0...\0\0".
    std::wstring environment_;
    bool environment_ready_ = false;
};

} // namespace poligon
