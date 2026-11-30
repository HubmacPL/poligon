#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace poligon {

// How another program on this machine drives a running editor: a named pipe of Windows, one per editor
// (\\.\pipe\poligon-editor-PROCESS). Only programs of the same user on the same machine can open it;
// the pipe refuses connections over the network. `poligon editor-command` is the program for it.
//
// A request is one line: "text" or "json" (how the answer is wanted), a space, and a command as text
// (poligon/editor/commands.h). The answer is a line "ok N" or "failed N" and then N bytes.

// The editor's end. Requests come in on a thread of its own and wait there; Poll answers them on the
// thread that calls it.
class EditorServer {
public:
    using Handler = std::function<bool(const std::string& command, bool as_json, std::string& answer)>;

    EditorServer();
    ~EditorServer();
    EditorServer(const EditorServer&) = delete;
    EditorServer& operator=(const EditorServer&) = delete;

    // False and `error` when the pipe cannot be made.
    bool Start(std::string& error);
    // Answers the request that waits, if any; true when there was one.
    bool Poll(const Handler& handler);
    // The same in two steps, for a command that takes a while: the request that waits (false: none, or
    // one that is taken and not answered yet), and its answer.
    bool Take(std::string& command, bool& as_json);
    void Answer(bool ok, const std::string& answer);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The process numbers of the editors running on this machine that this user can reach.
std::vector<unsigned> FindEditors();

// Sends a command to an editor and waits for its answer. False when the editor could not be reached
// (`answer` says why); `ok` is whether the command succeeded.
bool SendToEditor(unsigned process, const std::string& command, bool as_json, bool& ok, std::string& answer);

} // namespace poligon
