// The local connection to a running editor: a named pipe that only this user on this machine can open.
#include "poligon/editor/connection.h"

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>

namespace poligon {

namespace {

const char* const kPipePrefix = "\\\\.\\pipe\\poligon-editor-";
// A request longer than this is refused (a whole level as text fits many times over).
constexpr size_t kMaxRequest = 64u * 1024u * 1024u;

std::string PipeName(unsigned process) {
    return kPipePrefix + std::to_string(process);
}

// A security descriptor that lets in the user who runs the editor and nobody else.
class OwnerOnly {
public:
    OwnerOnly() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return;
        }
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::vector<unsigned char> user(size);
        LPSTR sid = nullptr;
        if (size > 0 && GetTokenInformation(token, TokenUser, user.data(), size, &size) &&
            ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &sid)) {
            // P: nothing is inherited. Denied to what comes over the network, allowed to the user.
            const std::string text = std::string("D:P(D;;GA;;;NU)(A;;GA;;;") + sid + ")";
            ConvertStringSecurityDescriptorToSecurityDescriptorA(text.c_str(), SDDL_REVISION_1, &descriptor_, nullptr);
            LocalFree(sid);
        }
        CloseHandle(token);
        attributes_.nLength = sizeof(attributes_);
        attributes_.lpSecurityDescriptor = descriptor_;
    }
    ~OwnerOnly() {
        if (descriptor_ != nullptr) {
            LocalFree(descriptor_);
        }
    }
    OwnerOnly(const OwnerOnly&) = delete;
    OwnerOnly& operator=(const OwnerOnly&) = delete;
    bool IsGood() const { return descriptor_ != nullptr; }
    SECURITY_ATTRIBUTES* Get() { return &attributes_; }

private:
    PSECURITY_DESCRIPTOR descriptor_ = nullptr;
    SECURITY_ATTRIBUTES attributes_{};
};

} // namespace

struct EditorServer::Impl {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE stop = nullptr;
    HANDLE io = nullptr;  // of the one operation that goes on at a time
    std::thread thread;
    std::mutex mutex;
    std::condition_variable answered;
    bool waiting = false;  // a request waits for Poll
    bool taken = false;    // and was taken
    bool done = false;     // its answer is there
    bool stopping = false;
    std::string request;
    std::string answer;
    bool ok = false;

    // Waits for an overlapped operation; false when it failed or the server stops.
    bool Wait(OVERLAPPED& overlapped, bool pending, DWORD& bytes) {
        if (pending) {
            const HANDLE handles[2] = {overlapped.hEvent, stop};
            if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0) {
                CancelIo(pipe);
                GetOverlappedResult(pipe, &overlapped, &bytes, TRUE);
                return false;
            }
        }
        return GetOverlappedResult(pipe, &overlapped, &bytes, TRUE) != FALSE;
    }

    bool Read(std::string& line) {
        line.clear();
        std::vector<char> buffer(64 * 1024);
        while (line.size() <= kMaxRequest) {
            OVERLAPPED overlapped{};
            overlapped.hEvent = io;
            DWORD bytes = 0;
            const BOOL at_once = ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr, &overlapped);
            const bool good = (at_once || GetLastError() == ERROR_IO_PENDING) && Wait(overlapped, !at_once, bytes);
            if (!good || bytes == 0) {
                return false;
            }
            line.append(buffer.data(), bytes);
            const size_t end = line.find('\n');
            if (end != std::string::npos) {
                line.resize(end);
                return true;
            }
        }
        return false;
    }

    bool Write(const std::string& text) {
        size_t written = 0;
        while (written < text.size()) {
            OVERLAPPED overlapped{};
            overlapped.hEvent = io;
            DWORD bytes = 0;
            const DWORD size = static_cast<DWORD>(std::min<size_t>(text.size() - written, 1024 * 1024));
            const BOOL at_once = WriteFile(pipe, text.data() + written, size, nullptr, &overlapped);
            const bool good = (at_once || GetLastError() == ERROR_IO_PENDING) && Wait(overlapped, !at_once, bytes);
            if (!good) {
                return false;
            }
            written += bytes;
        }
        return true;
    }

    void Serve() {
        while (WaitForSingleObject(stop, 0) != WAIT_OBJECT_0) {
            OVERLAPPED overlapped{};
            overlapped.hEvent = io;
            DWORD bytes = 0;
            const BOOL at_once = ConnectNamedPipe(pipe, &overlapped);
            const DWORD error = at_once ? ERROR_SUCCESS : GetLastError();
            const bool connected = at_once || error == ERROR_PIPE_CONNECTED || (error == ERROR_IO_PENDING && Wait(overlapped, true, bytes));
            std::string line;
            while (connected && Read(line)) {
                std::unique_lock<std::mutex> lock(mutex);
                request = line;
                done = false;
                taken = false;
                waiting = true;
                answered.wait(lock, [this] { return done || stopping; });
                waiting = false;
                if (stopping) {
                    break;
                }
                const std::string reply = (ok ? "ok " : "failed ") + std::to_string(answer.size()) + "\n" + answer;
                lock.unlock();
                if (!Write(reply)) {
                    break;
                }
            }
            DisconnectNamedPipe(pipe);
        }
    }
};

EditorServer::EditorServer() : impl_(std::make_unique<Impl>()) {}

EditorServer::~EditorServer() {
    Impl& impl = *impl_;
    if (impl.thread.joinable()) {
        {
            std::lock_guard<std::mutex> lock(impl.mutex);
            impl.stopping = true;
        }
        impl.answered.notify_all();
        SetEvent(impl.stop);
        impl.thread.join();
    }
    if (impl.pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(impl.pipe);
    }
    for (const HANDLE handle : {impl.stop, impl.io}) {
        if (handle != nullptr) {
            CloseHandle(handle);
        }
    }
}

bool EditorServer::Start(std::string& error) {
    Impl& impl = *impl_;
    OwnerOnly owner;
    if (!owner.IsGood()) {
        error = "cannot make the pipe's access list (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    impl.pipe = CreateNamedPipeA(PipeName(GetCurrentProcessId()).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 64 * 1024, 64 * 1024, 0,
                                 owner.Get());
    if (impl.pipe == INVALID_HANDLE_VALUE) {
        error = "cannot make the pipe " + PipeName(GetCurrentProcessId()) + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    impl.stop = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    impl.io = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (impl.stop == nullptr || impl.io == nullptr) {
        error = "cannot make the connection's events (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    impl.thread = std::thread([this] { impl_->Serve(); });
    return true;
}

bool EditorServer::Take(std::string& command, bool& as_json) {
    Impl& impl = *impl_;
    std::string request;
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        if (!impl.waiting || impl.done || impl.taken) {
            return false;
        }
        impl.taken = true;
        request = impl.request;
    }
    const size_t space = request.find(' ');
    const std::string format = request.substr(0, space);
    if (space == std::string::npos || (format != "text" && format != "json")) {
        Answer(false, "a request is \"text COMMAND\" or \"json COMMAND\"");
        return false;
    }
    command = request.substr(space + 1);
    as_json = format == "json";
    return true;
}

void EditorServer::Answer(bool ok, const std::string& answer) {
    Impl& impl = *impl_;
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        impl.answer = answer;
        impl.ok = ok;
        impl.done = true;
    }
    impl.answered.notify_all();
}

bool EditorServer::Poll(const Handler& handler) {
    std::string command;
    bool as_json = false;
    if (!Take(command, as_json)) {
        return false;
    }
    std::string answer;
    const bool ok = handler(command, as_json, answer);
    Answer(ok, answer);
    return true;
}

std::vector<unsigned> FindEditors() {
    std::vector<unsigned> processes;
    WIN32_FIND_DATAA found{};
    const HANDLE search = FindFirstFileA("\\\\.\\pipe\\*", &found);
    if (search == INVALID_HANDLE_VALUE) {
        return processes;
    }
    const std::string prefix = "poligon-editor-";
    do {
        const std::string name = found.cFileName;
        if (name.compare(0, prefix.size(), prefix) == 0) {
            processes.push_back(static_cast<unsigned>(std::strtoul(name.c_str() + prefix.size(), nullptr, 10)));
        }
    } while (FindNextFileA(search, &found));
    FindClose(search);
    std::sort(processes.begin(), processes.end());
    return processes;
}

bool SendToEditor(unsigned process, const std::string& command, bool as_json, bool& ok, std::string& answer) {
    ok = false;
    const std::string name = PipeName(process);
    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 100; ++attempt) {
        // SECURITY_IDENTIFICATION: whoever made the pipe may see who asks, not act as them.
        pipe = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY) {
            break;
        }
        WaitNamedPipeA(name.c_str(), 100);  // another program is being answered
    }
    if (pipe == INVALID_HANDLE_VALUE) {
        answer = "cannot reach the editor of process " + std::to_string(process) + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    std::string request = std::string(as_json ? "json " : "text ") + command;
    std::replace(request.begin(), request.end(), '\n', ' ');
    request += '\n';
    size_t sent = 0;
    while (sent < request.size()) {
        DWORD bytes = 0;
        if (!WriteFile(pipe, request.data() + sent, static_cast<DWORD>(std::min<size_t>(request.size() - sent, 1024 * 1024)), &bytes, nullptr)) {
            answer = "the editor closed the connection";
            CloseHandle(pipe);
            return false;
        }
        sent += bytes;
    }
    std::string reply;
    size_t expected = std::string::npos;
    std::vector<char> buffer(64 * 1024);
    while (expected == std::string::npos || reply.size() < expected) {
        DWORD bytes = 0;
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes, nullptr) || bytes == 0) {
            answer = "the editor ended before it answered";
            CloseHandle(pipe);
            return false;
        }
        reply.append(buffer.data(), bytes);
        const size_t end = reply.find('\n');
        if (expected == std::string::npos && end != std::string::npos) {
            ok = reply.compare(0, 3, "ok ") == 0;
            expected = end + 1 + static_cast<size_t>(std::strtoull(reply.c_str() + reply.find(' '), nullptr, 10));
        }
    }
    CloseHandle(pipe);
    answer = reply.substr(reply.find('\n') + 1);
    return true;
}

} // namespace poligon
