// Buttons, menu entries and shortcuts of commands. The only file with plain ImGui buttons.
#include "command_ui.h"

#include <cstring>

#include "poligon/core/fatal_error.h"

namespace poligon {

namespace {

CommandCall MakeCall(const std::string& name, const std::map<std::string, std::string>& arguments) {
    CommandCall call;
    call.name = name;
    call.arguments = arguments;
    return call;
}

} // namespace

ImGuiKeyChord ParseShortcut(const std::string& text) {
    ImGuiKeyChord chord = 0;
    size_t start = 0;
    while (start < text.size()) {
        const size_t plus = std::min(text.find('+', start), text.size());
        const std::string part = text.substr(start, plus - start);
        start = plus + 1;
        if (part == "Ctrl") {
            chord |= ImGuiMod_Ctrl;
        } else if (part == "Shift") {
            chord |= ImGuiMod_Shift;
        } else if (part == "Alt") {
            chord |= ImGuiMod_Alt;
        } else if (part.size() == 1 && part[0] >= 'A' && part[0] <= 'Z') {
            chord |= ImGuiKey_A + (part[0] - 'A');
        } else if (part == "Delete") {
            chord |= ImGuiKey_Delete;
        } else if (part == "End") {
            chord |= ImGuiKey_End;
        } else if (part == "Escape") {
            chord |= ImGuiKey_Escape;
        } else if (part.size() == 2 && part[0] == 'F' && part[1] >= '1' && part[1] <= '9') {
            chord |= ImGuiKey_F1 + (part[1] - '1');
        } else {
            return 0;
        }
    }
    return chord;
}

void ShowTooltip(const std::string& text) {
    if (!text.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

const Command& CommandUi::Find(const std::string& name) const {
    const Command* command = commands_.Find(name);
    if (command == nullptr) {
        FatalError(("the editor has a button without a command: " + name).c_str());
    }
    return *command;
}

void CommandUi::Tooltip(const Command& command) const {
    std::string text = command.description + "\n" + command.name;
    if (!command.shortcut.empty()) {
        text += "   (" + command.shortcut + ")";
    }
    ShowTooltip(text);
}

void CommandUi::Run(const std::string& name, const std::map<std::string, std::string>& arguments) const {
    Find(name);
    run_(MakeCall(name, arguments));
}

bool CommandUi::Button(const std::string& name, const std::map<std::string, std::string>& arguments, const char* label) const {
    const Command& command = Find(name);
    const bool pressed = ImGui::Button(label != nullptr ? label : command.title.c_str());
    Tooltip(command);
    if (pressed) {
        run_(MakeCall(name, arguments));
    }
    return pressed;
}

bool CommandUi::SmallButton(const std::string& name, const std::map<std::string, std::string>& arguments, const char* label) const {
    const Command& command = Find(name);
    const bool pressed = ImGui::SmallButton(label != nullptr ? label : command.title.c_str());
    Tooltip(command);
    if (pressed) {
        run_(MakeCall(name, arguments));
    }
    return pressed;
}

bool CommandUi::MenuItem(const std::string& name, const std::map<std::string, std::string>& arguments, const char* label, bool checked, bool enabled) const {
    const Command& command = Find(name);
    const bool pressed =
        ImGui::MenuItem(label != nullptr ? label : command.title.c_str(), command.shortcut.empty() ? nullptr : command.shortcut.c_str(), checked, enabled);
    Tooltip(command);
    if (pressed) {
        run_(MakeCall(name, arguments));
    }
    return pressed;
}

bool CommandUi::Selectable(const std::string& name, const std::map<std::string, std::string>& arguments, const char* label, bool selected) const {
    const Command& command = Find(name);
    const bool pressed = ImGui::Selectable(label, selected);
    Tooltip(command);
    if (pressed) {
        run_(MakeCall(name, arguments));
    }
    return pressed;
}

void CommandUi::Shortcuts(bool plain_keys) const {
    for (const Command& command : commands_.GetCommands()) {
        if (command.shortcut.empty()) {
            continue;
        }
        const ImGuiKeyChord chord = ParseShortcut(command.shortcut);
        if (chord == 0) {
            FatalError(("the shortcut of " + command.name + " is not one: " + command.shortcut).c_str());
        }
        const bool plain = (chord & (ImGuiMod_Ctrl | ImGuiMod_Alt)) == 0;
        if ((plain_keys || !plain) && ImGui::IsKeyChordPressed(chord)) {
            const CommandCall call = MakeCall(command.name, {});
            run_(call);
            return;  // the list may have grown
        }
    }
}

} // namespace poligon
