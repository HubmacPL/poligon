// The level's look: sun, time of day, sky, fog, post-processing (RenderSettings), changed by commands and in
// the Look window, saved in a file beside the level.
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "editor_app.h"
#include "json_writer.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;
using R = CommandResult;

CommandParameter Argument(const std::string& name, const std::string& type, const std::string& description, bool required = false,
                          const std::string& initial = "") {
    CommandParameter parameter;
    parameter.name = name;
    parameter.type = type;
    parameter.description = description;
    parameter.required = required;
    parameter.initial = initial;
    return parameter;
}

std::string FormatNumbers(const float* values, int count) {
    std::string text;
    for (int i = 0; i < count; ++i) {
        char word[40];
        const std::to_chars_result result = std::to_chars(word, word + sizeof(word), values[i]);
        text += (i > 0 ? " " : "") + std::string(word, result.ptr);
    }
    return text;
}

// One setting as text, and what it may be.
struct LookSetting {
    std::string section;
    std::string name;
    std::string type;  // "bool", "float", "color", "direction", "choice", "file"
    std::string value;
    float low = 0.0f;
    float high = 0.0f;
    std::vector<std::string> choices;
};

// Lists the settings, and sets one when `name` is given.
class LookVisitor : public RenderSettingsVisitor {
public:
    std::vector<LookSetting> settings;
    std::string name;
    std::string value;
    bool found = false;
    std::string error;

    void Section(const char* section) override { section_ = section; }
    void Bool(const char* setting, bool& target) override {
        if (Wanted(setting)) {
            if (value != "0" && value != "1") {
                error = "\"" + value + "\" is not 0 or 1";
                return;
            }
            target = value == "1";
        }
        Add({section_, setting, "bool", target ? "1" : "0", 0.0f, 0.0f, {}});
    }
    void Float(const char* setting, float& target, float low, float high) override {
        if (Wanted(setting)) {
            Read(&target, 1);
        }
        Add({section_, setting, "float", FormatNumbers(&target, 1), low, high, {}});
    }
    void ColorValue(const char* setting, Color& target) override {
        if (Wanted(setting)) {
            Read(&target.r, 3);
        }
        Add({section_, setting, "color", FormatNumbers(&target.r, 3), 0.0f, 0.0f, {}});
    }
    void Direction(const char* setting, glm::vec3& target) override {
        if (Wanted(setting)) {
            Read(&target.x, 3);
        }
        Add({section_, setting, "direction", FormatNumbers(&target.x, 3), 0.0f, 0.0f, {}});
    }
    void Choice(const char* setting, int& target, const char* const* options, int count) override {
        std::vector<std::string> choices(options, options + count);
        if (Wanted(setting)) {
            const auto chosen = std::find(choices.begin(), choices.end(), value);
            if (chosen == choices.end()) {
                error = "\"" + value + "\" is not one of its values";
                allowed = choices;
                return;
            }
            target = static_cast<int>(chosen - choices.begin());
        }
        Add({section_, setting, "choice", target >= 0 && target < count ? options[target] : "", 0.0f, 0.0f, choices});
    }
    void FileName(const char* setting, std::string& target) override {
        if (Wanted(setting)) {
            target = value == "none" ? "" : value;
        }
        Add({section_, setting, "file", target.empty() ? "none" : target, 0.0f, 0.0f, {}});
    }
    std::vector<std::string> allowed;

private:
    bool Wanted(const char* setting) {
        if (!name.empty() && name == setting) {
            found = true;
            return true;
        }
        return false;
    }
    void Read(float* values, int count) {
        std::istringstream stream(value);
        std::vector<float> read;
        for (std::string word; stream >> word;) {
            float number = 0.0f;
            const std::from_chars_result result = std::from_chars(word.data(), word.data() + word.size(), number);
            if (result.ec != std::errc() || result.ptr != word.data() + word.size()) {
                error = "\"" + word + "\" is not a number";
                return;
            }
            read.push_back(number);
        }
        if (static_cast<int>(read.size()) != count) {
            error = "it takes " + std::to_string(count) + (count == 1 ? " number" : " numbers");
            return;
        }
        std::copy(read.begin(), read.end(), values);
    }
    void Add(LookSetting setting) { settings.push_back(std::move(setting)); }

    std::string section_;
};

} // namespace

bool EditorApp::SetLook(const std::string& name, const std::string& value, CommandResult& result) {
    RenderSettings changed = settings_;
    LookVisitor visitor;
    visitor.name = name;
    visitor.value = value;
    VisitRenderSettings(changed, visitor);
    if (!visitor.found) {
        std::vector<std::string> names;
        for (const LookSetting& setting : visitor.settings) {
            names.push_back(setting.name);
        }
        result.Fail("the look has no \"" + name + "\"", names);
        result.error.argument = "name";
        return false;
    }
    if (!visitor.error.empty()) {
        result.Fail(name + ": " + visitor.error, visitor.allowed);
        result.error.argument = "value";
        return false;
    }
    settings_ = changed;
    return true;
}

void EditorApp::AddLookCommands() {
    commands_.Add({"look.list", "Look's settings", "Every setting of the look (sun, sky, time of day, fog, clouds, shadows, post-processing), with its value and range.", CommandKind::Query,
                   {Argument("name", "text", "only those that begin so", false, "all")}, "", [this](CommandCall& call, R& result) {
                       LookVisitor visitor;
                       VisitRenderSettings(settings_, visitor);
                       JsonWriter json;
                       json.BeginArray();
                       for (const LookSetting& setting : visitor.settings) {
                           if (setting.name.compare(0, call.Get("name").size(), call.Get("name")) != 0) {
                               continue;
                           }
                           json.BeginObject().Key("name").Text(setting.name).Key("type").Text(setting.type).Key("value").Text(setting.value);
                           if (setting.low < setting.high) {
                               json.Key("low").Number(static_cast<double>(setting.low)).Key("high").Number(static_cast<double>(setting.high));
                           }
                           if (!setting.choices.empty()) {
                               json.Key("values").Texts(setting.choices);
                           }
                           json.EndObject();
                           result.message += (result.message.empty() ? "" : "\n") + setting.name + " " + setting.value;
                       }
                       result.data = json.EndArray().GetText();
                   }});
    commands_.Add({"look.set", "Set in the look", "Sets one setting of the look as it is shown (look.save keeps it, look.undo takes it back): sky.time_of_day, fog.density, sun.color.", CommandKind::View,
                   {Argument("name", "text", "the setting", true), Argument("value", "text", "its value", true)}, "", [this](CommandCall& call, R& result) {
                       const RenderSettings before = look_live_ ? look_before_ : settings_;
                       if (SetLook(call.Get("name"), call.Get("value"), result)) {
                           look_undo_.push_back(before);
                           look_redo_.clear();
                           look_changed_ = true;
                       }
                       look_live_ = false;
                   }});
    commands_.Add({"look.undo", "Undo in the look", "Takes the last change of the look back.", CommandKind::View, {}, "", [this](CommandCall&, R& result) {
                       if (look_undo_.empty()) {
                           result.Fail("the look was not changed here");
                           return;
                       }
                       look_redo_.push_back(settings_);
                       settings_ = look_undo_.back();
                       look_undo_.pop_back();
                       look_changed_ = true;
                   }});
    commands_.Add({"look.redo", "Redo in the look", "Makes the change that was taken back again.", CommandKind::View, {}, "", [this](CommandCall&, R& result) {
                       if (look_redo_.empty()) {
                           result.Fail("nothing was taken back");
                           return;
                       }
                       look_undo_.push_back(settings_);
                       settings_ = look_redo_.back();
                       look_redo_.pop_back();
                       look_changed_ = true;
                   }});
    commands_.Add({"look.save", "Save the look", "Writes the look into the file the level names (render_settings); a level without one gets LEVEL_look.txt.", CommandKind::File, {}, "", [this](CommandCall& call, R& result) {
                       if (document_.GetPath().empty() || document_.IsPrefab()) {
                           result.Fail("the level has no file yet", {"level.save_as"});
                           return;
                       }
                       const fs::path level = document_.GetPath();
                       std::string name = document_.GetLevel().render_settings;
                       if (name.empty()) {
                           name = level.stem().string() + "_look.txt";
                           EditorStep step;
                           step.label = "look.save";
                           step.author = call.author;
                           document_.BeginChange(step);
                           document_.GetLevel().render_settings = name;
                           document_.EndChange();
                       }
                       const std::string path = (level.parent_path() / name).lexically_normal().string();
                       if (!SaveRenderSettings(path.c_str(), settings_)) {
                           result.Fail("cannot write " + path);
                           return;
                       }
                       look_changed_ = false;
                       result.message = "saved " + path + (document_.IsDirty() ? " (save the level too)" : "");
                       result.data = JsonWriter().BeginObject().Key("path").Text(path).EndObject().GetText();
                   }});
    commands_.Add({"look.reload", "Read the look again", "Reads the level's look from its file again.", CommandKind::View, {}, "", [this](CommandCall&, R&) {
                       look_undo_.push_back(settings_);
                       LoadLookOfLevel();
                       look_changed_ = false;
                   }});
}

void EditorApp::LookWindow() {
    ui_.SmallButton("look.save", {}, look_changed_ ? "save *" : "save");
    ImGui::SameLine();
    if (!look_undo_.empty()) {
        ui_.SmallButton("look.undo", {}, "undo");
        ImGui::SameLine();
    }
    if (!look_redo_.empty()) {
        ui_.SmallButton("look.redo", {}, "redo");
        ImGui::SameLine();
    }
    ImGui::TextDisabled("%s", document_.GetLevel().render_settings.empty() ? "no file yet" : document_.GetLevel().render_settings.c_str());
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##look_filter", "find: time, fog, sun...", look_filter_, sizeof(look_filter_));
    LookVisitor visitor;
    VisitRenderSettings(settings_, visitor);
    std::string section;
    bool open = true;
    ImGui::PushItemWidth(190.0f);
    for (const LookSetting& setting : visitor.settings) {
        if (look_filter_[0] != '\0') {
            if (setting.name.find(look_filter_) == std::string::npos) {
                continue;
            }
        } else if (setting.section != section) {
            section = setting.section;
            const bool common = section == "sun" || section == "sky" || section == "fog";
            open = ImGui::CollapsingHeader(section.c_str(), common ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
        }
        if (look_filter_[0] == '\0' && !open) {
            continue;
        }
        const std::string label = setting.name.substr(setting.name.find('.') + 1) + "##" + setting.name;
        const auto run = [&](const std::string& value) { ui_.Run("look.set", {{"name", setting.name}, {"value", value}}); };
        // Shown at once while it is dragged; one step when it is let go.
        const auto live = [&](const std::string& value) {
            if (!look_live_) {
                look_live_ = true;
                look_before_ = settings_;
            }
            CommandResult ignored;
            SetLook(setting.name, value, ignored);
            look_value_ = value;
        };
        const auto let_go = [&]() {
            if (ImGui::IsItemDeactivatedAfterEdit() && look_live_) {
                run(look_value_);
            }
        };
        float numbers[3] = {};
        std::istringstream stream(setting.value);
        for (float& number : numbers) {
            stream >> number;
        }
        if (setting.type == "bool") {
            bool on = setting.value == "1";
            if (ImGui::Checkbox(label.c_str(), &on)) {  // command: look.set
                run(on ? "1" : "0");
            }
        } else if (setting.type == "float") {
            if (ImGui::SliderFloat(label.c_str(), numbers, setting.low, setting.high, "%.3f")) {
                live(FormatNumbers(numbers, 1));
            }
            let_go();
        } else if (setting.type == "color") {
            if (ImGui::ColorEdit3(label.c_str(), numbers, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)) {
                live(FormatNumbers(numbers, 3));
            }
            let_go();
        } else if (setting.type == "direction") {
            if (ImGui::DragFloat3(label.c_str(), numbers, 0.01f)) {
                live(FormatNumbers(numbers, 3));
            }
            let_go();
        } else if (setting.type == "choice") {
            if (ImGui::BeginCombo(label.c_str(), setting.value.c_str())) {
                for (const std::string& choice : setting.choices) {
                    ui_.Selectable("look.set", {{"name", setting.name}, {"value", choice}}, choice.c_str(), choice == setting.value);
                }
                ImGui::EndCombo();
            }
        } else {
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s", setting.value.c_str());
            if (ImGui::InputText(label.c_str(), buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
                run(buffer);
            }
        }
        ShowTooltip(setting.name);
    }
    ImGui::PopItemWidth();
}

} // namespace poligon
