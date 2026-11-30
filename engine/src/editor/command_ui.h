#pragma once

#include <functional>
#include <string>
#include <vector>

#include <imgui.h>

#include "poligon/editor/commands.h"

namespace poligon {

// Buttons, menu entries and list entries that run a command. Every one of the editor's goes through
// here, so that none does what a command cannot: a name without a command stops the program, and the
// test editor_buttons_have_commands refuses plain ImGui buttons in the editor's sources.
class CommandUi {
public:
    // `run` is how a person's command is run (it may ask first, or for a file).
    CommandUi(EditorCommands& commands, std::function<void(const CommandCall&)> run) : commands_(commands), run_(std::move(run)) {}

    EditorCommands& GetCommands() const { return commands_; }
    // The command as a person asks for it.
    void Run(const CommandCall& call) const { run_(call); }
    void Run(const std::string& name, const std::map<std::string, std::string>& arguments = {}) const;

    // The label is the command's title when left out; the tooltip its description.
    bool Button(const std::string& name, const std::map<std::string, std::string>& arguments = {}, const char* label = nullptr) const;
    bool SmallButton(const std::string& name, const std::map<std::string, std::string>& arguments = {}, const char* label = nullptr) const;
    bool MenuItem(const std::string& name, const std::map<std::string, std::string>& arguments = {}, const char* label = nullptr, bool checked = false,
                  bool enabled = true) const;
    bool Selectable(const std::string& name, const std::map<std::string, std::string>& arguments, const char* label, bool selected) const;

    // The keys of the commands' shortcuts that were pressed this frame. `plain_keys`: also those
    // without Ctrl or Alt.
    void Shortcuts(bool plain_keys) const;

private:
    const Command& Find(const std::string& name) const;
    void Tooltip(const Command& command) const;

    EditorCommands& commands_;
    std::function<void(const CommandCall&)> run_;
};

// "Ctrl+Shift+S" as Dear ImGui's keys; 0 when it is none.
ImGuiKeyChord ParseShortcut(const std::string& text);

// A gray mark in the last widget's tooltip: shown when the mouse rests on it.
void ShowTooltip(const std::string& text);

} // namespace poligon
