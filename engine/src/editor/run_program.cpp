#include "run_program.h"

#include <algorithm>
#include <chrono>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace poligon {

namespace {

// The engine's paths are in the system's code page, as std::filesystem's.
std::wstring Widen(const std::string& text) {
    const int size = MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(static_cast<size_t>(std::max(size, 1)), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, wide.data(), size);
    wide.resize(wide.size() - 1);
    return wide;
}

} // namespace

int RunProgram(const std::string& command_line, const std::string& folder, std::string& output, double seconds) {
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
    const std::wstring in = Widen(folder);
    const BOOL started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, in.empty() ? nullptr : in.c_str(), &start, &process);
    CloseHandle(write);
    if (!started) {
        output += "cannot start " + command_line + "\n";
        CloseHandle(read);
        return -1;
    }
    const auto begin = std::chrono::steady_clock::now();
    bool out_of_time = false;
    char buffer[4096];
    DWORD bytes = 0;
    if (seconds > 0.0) {
        DWORD waiting = 0;
        while (PeekNamedPipe(read, nullptr, 0, nullptr, &waiting, nullptr)) {
            if (waiting > 0 && ReadFile(read, buffer, sizeof(buffer), &bytes, nullptr)) {
                output.append(buffer, bytes);
                continue;
            }
            if (std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count() > seconds) {
                TerminateProcess(process.hProcess, 1);
                out_of_time = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    } else {
        while (ReadFile(read, buffer, sizeof(buffer), &bytes, nullptr) && bytes > 0) {
            output.append(buffer, bytes);
        }
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(read);
    return out_of_time ? -2 : static_cast<int>(code);
}

} // namespace poligon
