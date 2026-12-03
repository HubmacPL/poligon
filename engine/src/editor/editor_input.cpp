// A mouse and a keyboard given by a command: how an agent or a test does what a person does in the windows.
#include <cstdlib>
#include <sstream>

#include <imgui_internal.h>

#include "command_ui.h"
#include "editor_app.h"
#include "json_writer.h"

namespace poligon {

namespace {

// A shortcut, or any key by Dear ImGui's name (Enter, Tab, Backspace, LeftArrow...).
ImGuiKeyChord ParseKey(const std::string& text) {
    if (text == "Ctrl") {
        return ImGuiMod_Ctrl;
    }
    if (text == "Shift") {
        return ImGuiMod_Shift;
    }
    if (text == "Alt") {
        return ImGuiMod_Alt;
    }
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
        if (text == ImGui::GetKeyName(static_cast<ImGuiKey>(key))) {
            return key;
        }
    }
    return ParseShortcut(text);
}

} // namespace

void EditorApp::AddInputCommands() {
    if (renderer_.IsDebugUiActive()) {
        // Last of all that is told Dear ImGui before a frame: the real mouse does not come between.
        ImGuiContextHook hook;
        hook.Type = ImGuiContextHookType_NewFramePre;
        hook.UserData = this;
        hook.Callback = [](ImGuiContext*, ImGuiContextHook* called) { static_cast<EditorApp*>(called->UserData)->GiveInput(); };
        ImGui::AddContextHook(ImGui::GetCurrentContext(), &hook);
    }
    CommandParameter steps;
    steps.name = "steps";
    steps.type = "text";
    steps.description = "separated by ; one each frame: move X Y, down, up, click X Y, double X Y, right X Y, drag X Y X Y, wheel N, key CHORD, hold CHORD, let CHORD, text WORDS, wait FRAMES, real "
                        "(the mouse is the person's again; it is anyway when the steps run out). X Y are pixels of window.picture.";
    steps.initial = "none: how many are left";
    commands_.Add({"window.input", "Give mouse and keys", "Moves the mouse, clicks and types in the editor's window, as a person does. For tests; a game played here takes play.input.", CommandKind::View, {steps}, "",
                   [this](CommandCall& call, CommandResult& result) {
                       if (headless_) {
                           result.Fail("there is no window");
                           return;
                       }
                       std::istringstream all(call.Get("steps"));
                       for (std::string step; std::getline(all, step, ';');) {
                           std::istringstream stream(step);
                           std::vector<std::string> words;
                           for (std::string word; stream >> word;) {
                               words.push_back(word);
                           }
                           if (words.empty()) {
                               continue;
                           }
                           const std::string& what = words[0];
                           const auto add = [this](const std::vector<std::string>& one) { given_input_.push_back(one); };
                           const bool at_place = words.size() == 3;
                           if ((what == "click" || what == "right" || what == "double") && at_place) {
                               add({"move", words[1], words[2]});
                               add({"wait"});
                               for (int i = 0; i < (what == "double" ? 2 : 1); ++i) {
                                   add({what == "right" ? "rdown" : "down"});
                                   add({what == "right" ? "rup" : "up"});
                               }
                               add({"wait"});
                           } else if (what == "drag" && words.size() == 5) {
                               const double from_x = std::atof(words[1].c_str());
                               const double from_y = std::atof(words[2].c_str());
                               const double to_x = std::atof(words[3].c_str());
                               const double to_y = std::atof(words[4].c_str());
                               add({"move", words[1], words[2]});
                               add({"wait"});
                               add({"down"});
                               for (int i = 1; i <= 20; ++i) {
                                   add({"move", std::to_string(from_x + (to_x - from_x) * i / 20.0), std::to_string(from_y + (to_y - from_y) * i / 20.0)});
                               }
                               add({"wait"});
                               add({"up"});
                               add({"wait"});
                           } else if (what == "key" && words.size() == 2) {
                               add({"hold", words[1]});
                               add({"let", words[1]});
                           } else if (what == "wait" && words.size() == 2) {
                               for (int i = 0; i < std::min(std::atoi(words[1].c_str()), 10000); ++i) {
                                   add({"wait"});
                               }
                           } else if ((what == "move" && at_place) || what == "down" || what == "up" || what == "text" || what == "real" ||
                                      ((what == "hold" || what == "let" || what == "wheel") && words.size() == 2)) {
                               add(words);
                           } else {
                               result.Fail("\"" + step + "\" is no step");
                               result.error.argument = "steps";
                               return;
                           }
                           if ((what == "key" || what == "hold" || what == "let") && ParseKey(words[1]) == 0) {
                               given_input_.clear();
                               result.Fail("\"" + words[1] + "\" is no key");
                               result.error.argument = "steps";
                               return;
                           }
                       }
                       result.message = std::to_string(given_input_.size());
                       result.data = JsonWriter().BeginObject().Key("left").Integer(static_cast<long long>(given_input_.size())).EndObject().GetText();
                   }});
}

void EditorApp::GiveInput() {
    ImGuiIO& io = ImGui::GetIO();
    if (!given_input_.empty()) {
        const std::vector<std::string> step = given_input_.front();
        given_input_.pop_front();
        const std::string& what = step[0];
        if (what == "move") {
            has_given_mouse_ = true;
            given_mouse_ = {static_cast<float>(std::atof(step[1].c_str())), static_cast<float>(std::atof(step[2].c_str()))};
        } else if (what == "real") {
            has_given_mouse_ = false;
        } else if (what == "wheel") {
            io.AddMouseWheelEvent(0.0f, static_cast<float>(std::atof(step[1].c_str())));
        } else if (what == "text") {
            std::string text;
            for (size_t i = 1; i < step.size(); ++i) {
                text += (i > 1 ? " " : "") + step[i];
            }
            io.AddInputCharactersUTF8(text.c_str());
        } else if (what == "hold" || what == "let") {
            const bool down = what == "hold";
            const ImGuiKeyChord chord = ParseKey(step[1]);
            for (const ImGuiKey mod : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt}) {
                if ((chord & mod) != 0) {
                    io.AddKeyEvent(mod, down);
                }
            }
            const ImGuiKey key = static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_);
            if (key != ImGuiKey_None) {
                io.AddKeyEvent(key, down);
            }
        } else if (what != "wait") {
            if (has_given_mouse_) {
                io.AddMousePosEvent(given_mouse_.x, given_mouse_.y);
            }
            io.AddMouseButtonEvent(what[0] == 'r' ? ImGuiMouseButton_Right : ImGuiMouseButton_Left, what == "down" || what == "rdown");
        }
    }
    if (has_given_mouse_) {
        io.AddMousePosEvent(given_mouse_.x, given_mouse_.y);
    }
    // When the steps run out the mouse is the person's again; Dear ImGui keeps the given place until the
    // real mouse moves, so a test that looks at the next frames still sees it there.
    if (given_input_.empty()) {
        has_given_mouse_ = false;
    }
}

} // namespace poligon
