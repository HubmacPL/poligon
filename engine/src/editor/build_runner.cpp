// Builds a game in the background. Windows' own process functions rather than SDL's: a build is stopped
// with everything it started (a job), and runs in the compiler's environment.
#include "build_runner.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <regex>
#include <sstream>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace poligon {

namespace fs = std::filesystem;

namespace {

std::wstring Widen(const std::string& text, unsigned code_page) {
    const int size = MultiByteToWideChar(code_page, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(std::max(0, size)), L'\0');
    MultiByteToWideChar(code_page, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

std::string Narrow(const std::wstring& wide) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<size_t>(std::max(0, size)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), text.data(), size, nullptr, nullptr);
    return text;
}

// A line of a program's output as UTF-8: some write UTF-8, others the console's code page.
std::string ToUtf8(const std::string& line) {
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line.data(), static_cast<int>(line.size()), nullptr, 0) > 0 || line.empty()) {
        return line;
    }
    return Narrow(Widen(line, CP_OEMCP));
}

std::string ToUtf8Lines(const std::string& text) {
    std::string out;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) {
        while (!line.empty() && line.back() == '\r') {  // CMake's linker driver writes two
            line.pop_back();
        }
        out += ToUtf8(line) + "\n";
    }
    return out;
}

std::wstring Quote(const std::string& path) {
    return L"\"" + fs::path(path).wstring() + L"\"";
}

std::wstring GetVariable(const wchar_t* name) {
    wchar_t buffer[4096] = {};
    const DWORD size = GetEnvironmentVariableW(name, buffer, 4096);
    return size > 0 && size < 4096 ? std::wstring(buffer, size) : std::wstring();
}

} // namespace

std::vector<BuildMessage> ParseBuildOutput(const std::string& output, const std::string& folder) {
    // FILE(LINE[,COLUMN]): error C1234: TEXT
    static const std::regex kCompiler(R"(^\s*(?:\[\d+/\d+\]\s*)?(.+?)\((\d+)(?:,(\d+))?\)\s*:\s*(fatal error|error|warning)\s+([A-Z]+[0-9]+)\s*:\s*(.*)$)");
    // SOMETHING : error LNK1234: TEXT
    static const std::regex kLinker(R"(^\s*(.+?)\s*:\s*(fatal error|error|warning)\s+(LNK[0-9]+)\s*:\s*(.*)$)");
    // FILE:LINE:COLUMN: error: TEXT (the shader compiler)
    static const std::regex kShader(R"(^\s*((?:[A-Za-z]:)?[^:\n]+):(\d+):(\d+):\s*(fatal error|error|warning):\s*(.*)$)");
    static const std::regex kCMake(R"(^CMake (Error|Warning)(?: \(dev\))? at (.+?):(\d+)(?: \(.*\))?:?\s*$)");
    static const std::regex kCMakePlain(R"(^CMake Error: (.*)$)");
    std::vector<BuildMessage> messages;
    const auto place = [&folder](const std::string& file) {
        const fs::path path(file);
        if (path.is_absolute()) {
            return path.lexically_normal().string();
        }
        std::error_code ec;
        const fs::path inside = fs::path(folder) / path;
        return fs::exists(inside, ec) ? inside.lexically_normal().string() : file;
    };
    const auto add = [&messages](BuildMessage message) {
        for (const BuildMessage& kept : messages) {
            if (kept.file == message.file && kept.line == message.line && kept.text == message.text && kept.code == message.code) {
                return;
            }
        }
        messages.push_back(std::move(message));
    };
    std::istringstream stream(output);
    bool cmake_text = false;  // the lines under a "CMake Error at"
    for (std::string line; std::getline(stream, line);) {
        line.erase(std::remove(line.begin(), line.end(), ''), line.end());
        if (line.size() > 4000) {
            continue;  // a command line, not a message
        }
        std::smatch match;
        if (cmake_text) {
            const size_t first = line.find_first_not_of(" \t");
            if (first != std::string::npos && (line[0] == ' ' || line[0] == '\t')) {
                BuildMessage& message = messages.back();
                message.text += (message.text.empty() ? "" : " ") + line.substr(first);
                continue;
            }
            cmake_text = first == std::string::npos && messages.back().text.empty();
        }
        if (std::regex_match(line, match, kCompiler)) {
            add({match[4].str() != "warning", place(match[1].str()), std::atoi(match[2].str().c_str()), std::atoi(match[3].str().c_str()), match[5].str(), match[6].str()});
        } else if (std::regex_match(line, match, kLinker)) {
            add({match[2].str() != "warning", "", 0, 0, match[3].str(), match[1].str() + ": " + match[4].str()});
        } else if (std::regex_match(line, match, kShader)) {
            add({match[4].str() != "warning", place(match[1].str()), std::atoi(match[2].str().c_str()), std::atoi(match[3].str().c_str()), "shader", match[5].str()});
        } else if (std::regex_match(line, match, kCMake)) {
            messages.push_back({match[1].str() == "Error", place(match[2].str()), std::atoi(match[3].str().c_str()), 0, "CMake", ""});
            cmake_text = true;
        } else if (std::regex_match(line, match, kCMakePlain)) {
            add({true, "", 0, 0, "CMake", match[1].str()});
        }
    }
    return messages;
}

BuildRunner::~BuildRunner() {
    Stop();
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool BuildRunner::Prepare(const std::string& folder) {
    if (state_ == State::Running) {
        return false;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        output_.clear();
        folder_ = folder;  // CMake names files relative to it, the compiler names them whole
        seconds_ = 0.0;
    }
    stop_ = false;
    finished_ = false;
    state_ = State::Running;
    return true;
}

bool BuildRunner::Start(const std::string& source_folder, const std::string& build_folder, const std::string& preset, const std::string& target) {
    if (!Prepare(source_folder)) {
        return false;
    }
    thread_ = std::thread([this, source_folder, build_folder, preset, target] { Run(source_folder, build_folder, preset, target); });
    return true;
}

bool BuildRunner::StartProgram(const std::string& folder, const std::string& command_line) {
    if (!Prepare(folder)) {
        return false;
    }
    thread_ = std::thread([this, folder, command_line] {
        const auto start = std::chrono::steady_clock::now();
        int code = PrepareEnvironment() ? 0 : 1;
        if (code == 0 && !stop_) {
            // The engine's paths are in the system's code page.
            code = RunProgram(Widen(command_line, CP_ACP), fs::path(folder).wstring());
        }
        Finish(start, code);
    });
    return true;
}

void BuildRunner::Stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (state_ == State::Running) {
        stop_ = true;
        if (job_ != nullptr) {
            TerminateJobObject(job_, 1);
        }
    }
}

bool BuildRunner::TakeFinished() {
    return finished_.exchange(false);
}

double BuildRunner::GetSeconds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return seconds_;
}

std::string BuildRunner::GetOutput() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ToUtf8Lines(output_);
}

std::vector<BuildMessage> BuildRunner::GetMessages() const {
    const std::string output = GetOutput();
    std::lock_guard<std::mutex> lock(mutex_);
    return ParseBuildOutput(output, folder_);
}

// Runs a program without a window, its output added to ours; its exit code, or -1.
int BuildRunner::RunProgram(const std::wstring& command_line, const std::wstring& folder) {
    SECURITY_ATTRIBUTES inherit{};
    inherit.nLength = sizeof(inherit);
    inherit.bInheritHandle = TRUE;
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) {
        return -1;
    }
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    HANDLE nothing = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = write;
    start.hStdError = write;
    start.hStdInput = nothing;
    PROCESS_INFORMATION process{};
    std::wstring line = command_line;
    const BOOL started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
                                        environment_.empty() ? nullptr : environment_.data(), folder.empty() ? nullptr : folder.c_str(), &start, &process);
    CloseHandle(write);
    if (nothing != INVALID_HANDLE_VALUE) {
        CloseHandle(nothing);
    }
    if (!started) {
        std::lock_guard<std::mutex> lock(mutex_);
        output_ += "cannot start " + Narrow(command_line) + " (error " + std::to_string(GetLastError()) + ")\n";
        CloseHandle(read);
        return -1;
    }
    // Everything it starts goes with it.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(job, process.hProcess);
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        job_ = job;
        if (stop_ && job != nullptr) {
            TerminateJobObject(job, 1);
        }
    }
    ResumeThread(process.hThread);
    char buffer[4096];
    DWORD bytes = 0;
    while (ReadFile(read, buffer, sizeof(buffer), &bytes, nullptr) && bytes > 0) {
        std::lock_guard<std::mutex> lock(mutex_);
        output_.append(buffer, bytes);
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(read);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        job_ = nullptr;
    }
    if (job != nullptr) {
        CloseHandle(job);
    }
    return static_cast<int>(code);
}

// The compiler's environment: the one this program was started from when it has it already (a Visual
// Studio command line), otherwise what vcvars64.bat of the newest Visual Studio 2022 sets.
bool BuildRunner::PrepareEnvironment() {
    if (environment_ready_) {
        return true;
    }
    if (!GetVariable(L"VCToolsInstallDir").empty() && GetVariable(L"VSCMD_ARG_TGT_ARCH") == L"x64") {
        environment_ready_ = true;
        return true;
    }
    const std::wstring where = GetVariable(L"ProgramFiles(x86)") + L"\\Microsoft Visual Studio\\Installer\\vswhere.exe";
    const auto run = [this](const std::wstring& command, std::string& text) {
        std::string before;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            before.swap(output_);
        }
        const int code = RunProgram(command, L"");
        std::lock_guard<std::mutex> lock(mutex_);
        text.swap(output_);
        output_ = before;
        return code;
    };
    std::string text;
    run(L"\"" + where + L"\" -latest -products * -version [17.0,18.0) -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath -utf8", text);
    std::string install = text.substr(0, text.find_first_of("\r\n"));
    if (install.empty() || install.find("vswhere") != std::string::npos) {
        std::lock_guard<std::mutex> lock(mutex_);
        output_ += "CMake Error: no Visual Studio 2022 or Build Tools 2022 with the C++ x64 toolset was found\n";
        return false;
    }
    const std::wstring vcvars = Widen(install, CP_UTF8) + L"\\VC\\Auxiliary\\Build\\vcvars64.bat";
    // A separator line, then every variable; in UTF-16, as names and paths may hold any letter.
    run(L"cmd.exe /d /u /s /c \"call \"" + vcvars + L"\" >nul 2>&1 && set\"", text);
    std::wstring block(text.size() / sizeof(wchar_t), L'\0');
    std::memcpy(block.data(), text.data(), block.size() * sizeof(wchar_t));
    std::wstring environment;
    bool has_tools = false;
    for (size_t at = 0; at < block.size();) {
        const size_t end = std::min(block.find(L'\n', at), block.size());
        std::wstring line = block.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) {
            line.pop_back();
        }
        if (line.find(L'=') == std::wstring::npos || line[0] == L'=') {
            continue;
        }
        has_tools = has_tools || line.compare(0, 18, L"VCToolsInstallDir=") == 0;
        environment += line;
        environment += L'\0';
    }
    if (!has_tools) {
        std::lock_guard<std::mutex> lock(mutex_);
        output_ += "CMake Error: " + Narrow(vcvars) + " did not set up the compiler\n";
        return false;
    }
    environment += L'\0';
    environment_ = environment;
    environment_ready_ = true;
    return true;
}

void BuildRunner::Run(std::string source_folder, std::string build_folder, std::string preset, std::string target) {
    const auto start = std::chrono::steady_clock::now();
    int code = PrepareEnvironment() ? 0 : 1;
    const std::wstring folder = fs::path(source_folder).wstring();
    std::error_code ec;
    if (code == 0 && !fs::exists(fs::path(build_folder) / "build.ninja", ec)) {
        std::wstring command = L"cmd.exe /d /s /c \"cmake ";
        if (fs::exists(fs::path(source_folder) / "CMakeUserPresets.json", ec)) {
            command += L"--preset " + Widen(preset, CP_UTF8) + L" -B " + Quote(build_folder);
        } else {
            command += L"-S . -B " + Quote(build_folder) + L" -G Ninja";
        }
        code = RunProgram(command + L"\"", folder);
    }
    if (code == 0 && !stop_) {
        code = RunProgram(L"cmd.exe /d /s /c \"cmake --build " + Quote(build_folder) + L" --target " + Widen(target, CP_UTF8) + L"\"", folder);
    }
    Finish(start, code);
}

void BuildRunner::Finish(std::chrono::steady_clock::time_point start, int code) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        seconds_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }
    state_ = stop_ ? State::Stopped : code == 0 ? State::Succeeded : State::Failed;
    finished_ = true;
}

} // namespace poligon
