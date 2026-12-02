// The editor's other windows: files, console, history, the command list, questions.
#include "editor_app.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace poligon {

namespace {

namespace fs = std::filesystem;

bool Matches(const std::string& text, const char* filter) {
    const auto lower = [](std::string value) {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    };
    return filter[0] == '\0' || lower(text).find(lower(filter)) != std::string::npos;
}

std::string LastPart(const std::string& name) {
    return name.substr(name.find_last_of('/') + 1);
}

} // namespace

// --- Files ---

std::vector<EditorApp::Item> EditorApp::ListItems() const {
    std::vector<Item> items;
    const auto add = [&](ItemKind kind, const std::vector<std::string>& names) {
        for (const std::string& name : names) {
            items.push_back({kind, name, LastPart(name), ""});
        }
    };
    if (browse_ == "Levels") {
        for (const std::string& level : levels_) {
            const std::string path = LevelPath(level + ".level");
            items.push_back({ItemKind::Level, path, LastPart(level), path});
        }
    } else if (browse_ == "Prefabs") {
        add(ItemKind::Prefab, prefabs_);
    } else if (browse_ == "Materials") {
        add(ItemKind::Material, materials_);
    } else if (browse_ == "Models") {
        add(ItemKind::Model, models_);
    } else if (browse_ == "Sounds") {
        add(ItemKind::Sound, sounds_);
    } else if (!browse_folder_.empty() || !project_.folder.empty()) {
        const fs::path folder = fs::path(project_.folder) / browse_folder_;
        std::error_code ec;
        if (!browse_folder_.empty()) {
            items.push_back({ItemKind::Folder, fs::path(browse_folder_).parent_path().generic_string(), "..", ""});
        }
        std::vector<Item> found;
        for (const auto& entry : fs::directory_iterator(folder, ec)) {
            const std::string name = entry.path().filename().string();
            const std::string path = entry.path().string();
            if (name[0] == '.') {
                continue;
            }
            if (entry.is_directory(ec)) {
                found.push_back({ItemKind::Folder, (fs::path(browse_folder_) / name).generic_string(), name, path});
                continue;
            }
            std::string ending = entry.path().extension().string();
            std::transform(ending.begin(), ending.end(), ending.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool image = ending == ".png" || ending == ".jpg" || ending == ".jpeg" || ending == ".tga" || ending == ".bmp";
            found.push_back({ending == ".level" ? ItemKind::Level : image ? ItemKind::Image : ItemKind::File, path, name, path});
        }
        std::sort(found.begin(), found.end(), [](const Item& a, const Item& b) {
            return (a.kind == ItemKind::Folder) != (b.kind == ItemKind::Folder) ? a.kind == ItemKind::Folder : a.label < b.label;
        });
        items.insert(items.end(), found.begin(), found.end());
    }
    return items;
}

void EditorApp::ItemTile(const Item& item, float size) {
    ImGui::BeginGroup();
    ImGui::PushID((std::to_string(static_cast<int>(item.kind)) + item.name).c_str());
    TextureHandle picture;
    const char* word = "";
    switch (item.kind) {
    case ItemKind::Prefab:
        picture = thumbnails_.Get("prefab", item.name);
        word = "prefab";
        break;
    case ItemKind::Material:
        picture = thumbnails_.Get("material", item.name);
        word = "material";
        break;
    case ItemKind::Model:
        picture = thumbnails_.Get("model", item.name);
        word = "model";
        break;
    case ItemKind::Image:
        picture = thumbnails_.Get("image", item.path);
        word = "image";
        break;
    case ItemKind::Level:
        word = "level";
        break;
    case ItemKind::Sound:
        word = "sound";
        break;
    case ItemKind::Folder:
        word = "folder";
        break;
    case ItemKind::File:
        word = "file";
        break;
    }
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("tile", ImVec2(size, size));  // command: level.open, entity.add_prefab, entity.add, material.show, files.open (by the double click and the drag below)
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 end(corner.x + size, corner.y + size);
    draw->AddRectFilled(corner, end, ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), 4.0f);
    if (picture.id != 0) {
        draw->AddImage(static_cast<ImTextureID>(renderer_.GetDebugUiTexture(picture)), ImVec2(corner.x + 2.0f, corner.y + 2.0f), ImVec2(end.x - 2.0f, end.y - 2.0f));
    } else {
        const ImVec2 text = ImGui::CalcTextSize(word);
        draw->AddText(ImVec2(corner.x + (size - text.x) * 0.5f, corner.y + (size - text.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled), word);
    }
    const bool draggable = item.kind == ItemKind::Prefab || item.kind == ItemKind::Model || item.kind == ItemKind::Level || item.kind == ItemKind::Sound ||
                           item.kind == ItemKind::Material;
    if (draggable && ImGui::BeginDragDropSource()) {
        const std::string payload = static_cast<char>('a' + static_cast<int>(item.kind)) + item.name;
        ImGui::SetDragDropPayload("poligon_item", payload.data(), payload.size());
        ImGui::Text("%s %s", word, item.name.c_str());
        ImGui::EndDragDropSource();
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (item.kind == ItemKind::Folder) {
            browse_folder_ = item.name;
        } else if (item.kind == ItemKind::File) {
            ui_.Run("files.open", {{"path", item.path}});
        } else {
            DropItem(item, FindPlace(GetRay(GetViewCamera(), 0.5f, 0.5f, scene_size_.x / std::max(1.0f, scene_size_.y))));
        }
    }
    const std::string file = item.kind == ItemKind::Prefab ? (fs::path(config_.prefab_folder) / (item.name + ".prefab")).string()
                             : item.kind == ItemKind::Material ? MaterialPath(item.name) : item.kind == ItemKind::Folder ? std::string() : item.path;
    if (item.kind == ItemKind::Sound && ImGui::BeginPopupContextItem("tile_menu")) {
        ui_.MenuItem("sound.play", {{"sound", item.name}});
        ui_.MenuItem("sound.stop");
        ImGui::EndPopup();
    }
    if (!file.empty() && ImGui::BeginPopupContextItem("tile_menu")) {
        if (item.kind == ItemKind::Prefab) {
            ui_.MenuItem("prefab.open", {{"prefab", item.name}});
        } else if (item.kind == ItemKind::Level) {
            ui_.MenuItem("level.open", {{"path", item.name}});
            if (!project_.folder.empty()) {
                const std::string inside = fs::path(file).lexically_relative(fs::path(project_.folder)).generic_string();
                ui_.MenuItem("project.set", {{"setting", "start_level"}, {"value", inside}}, "The game starts with it", project_.start_level == inside);
            }
        } else if (item.kind == ItemKind::Material) {
            ui_.MenuItem("material.show", {{"name", item.name}}, "Edit");
        }
        if (item.kind != ItemKind::Image) {
            ui_.MenuItem("files.open", {{"path", file}}, "Open in a text editor");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Delete...")) {  // view: asks; files.delete is in the question
            delete_asked_ = file;
            delete_users_ = FindUsers(file);
        }
        ImGui::EndPopup();
    }
    ShowTooltip(item.name + (item.kind == ItemKind::File ? "\ndouble click: open in a text editor" : draggable ? item.kind == ItemKind::Level ? "\ndouble click: open" : item.kind == ItemKind::Material ? "\ndrag onto an entity; double click: edit" : "\ndrag into the scene, or double click: in the middle of the view" : ""));
    std::string label = item.label;
    while (label.size() > 3 && ImGui::CalcTextSize(label.c_str()).x > size) {
        label = label.substr(0, label.size() - 3) + "..";
    }
    ImGui::TextUnformatted(label.c_str());
    ImGui::PopID();
    ImGui::EndGroup();
}

// Something from the files put into the scene.
void EditorApp::DropItem(const Item& item, const glm::dvec3& place) {
    char position[100];
    std::snprintf(position, sizeof(position), "%.17g %.17g %.17g", place.x, place.y, place.z);
    if (item.kind == ItemKind::Level) {
        ui_.Run("level.open", {{"path", item.name}});
    } else if (item.kind == ItemKind::Material) {
        ui_.Run("material.show", {{"name", item.name}});
    } else if (item.kind == ItemKind::Prefab) {
        ui_.Run("entity.add_prefab", {{"prefab", item.name}, {"position", position}, {"stand", "1"}});
    } else if (item.kind == ItemKind::Model && ImGui::GetIO().KeyShift) {
        char x[40];
        char z[40];
        std::snprintf(x, sizeof(x), "%.17g", place.x);
        std::snprintf(z, sizeof(z), "%.17g", place.z);
        ui_.Run("object.add", {{"asset", item.name}, {"x", x}, {"z", z}});
    } else if (item.kind == ItemKind::Model) {
        std::string name = LastPart(item.name);
        std::replace(name.begin(), name.end(), '.', '_');
        ui_.Run("entity.add", {{"name", name}, {"model", item.name}, {"position", position}, {"stand", "1"}});
    } else if (item.kind == ItemKind::Sound) {
        std::string name = LastPart(item.name);
        std::replace(name.begin(), name.end(), '.', '_');
        ui_.Run("entity.add", {{"name", name}, {"sound", item.name}, {"position", position}});
    }
}

void EditorApp::FilesWindow() {
    const char* const folders[] = {"Levels", "Prefabs", "Materials", "Models", "Sounds", "Project"};
    if (ImGui::BeginTabBar("folders")) {
        for (const char* folder : folders) {
            if (std::strcmp(folder, "Project") == 0 && project_.folder.empty()) {
                continue;
            }
            const bool chosen = browse_ == folder;
            if (ImGui::BeginTabItem(folder, nullptr, (chosen && show_all_) || browse_asked_ == folder ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None)) {
                browse_ = folder;
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
        browse_asked_.clear();
    }
    ImGui::SetNextItemWidth(160.0f);
    ImGui::InputTextWithHint("##filter", "filter", browse_filter_, sizeof(browse_filter_));
    ImGui::SameLine();
    ui_.SmallButton("files.refresh", {}, "read again");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100.0f);
    ImGui::SliderFloat("##size", &tile_size_, 48.0f, 160.0f, "%.0f");
    if (browse_ == "Materials" && !config_.material_folder.empty()) {
        ImGui::SameLine();
        ui_.SmallButton("material.new");
    }
    if (browse_ == "Project") {
        ImGui::SameLine();
        ImGui::TextDisabled("%s/%s", project_.name.c_str(), browse_folder_.c_str());
    }
    if (browse_ == "Prefabs" && !config_.prefab_folder.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(drop an entity from the Level window here: save as prefab)");
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("poligon_entity")) {
                ui_.Run("prefab.save", {{"entity", std::string(static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize))}});
            }
            ImGui::EndDragDropTarget();
        }
    }
    if (ImGui::BeginChild("items")) {
        const float width = ImGui::GetContentRegionAvail().x;
        const int columns = std::max(1, static_cast<int>(width / (tile_size_ + ImGui::GetStyle().ItemSpacing.x)));
        int column = 0;
        const std::vector<Item> items = ListItems();
        for (const Item& item : items) {
            if (!Matches(item.name, browse_filter_)) {
                continue;
            }
            if (column > 0) {
                ImGui::SameLine();
            }
            ItemTile(item, tile_size_);
            column = (column + 1) % columns;
        }
        if (items.empty()) {
            ImGui::TextDisabled("nothing here");
        }
    }
    ImGui::EndChild();
}

// --- Console ---

void EditorApp::Say(const std::string& message, bool is_error) {
    message_ = message.substr(0, message.find('\n'));
    message_is_error_ = is_error;
    console_.push_back({message, is_error});
    if (console_.size() > 2000) {
        console_.erase(console_.begin(), console_.begin() + 500);
    }
    console_moved_ = true;
    std::fprintf(is_error ? stderr : stdout, "editor: %s\n", message.c_str());
    std::fflush(is_error ? stderr : stdout);
}

void EditorApp::ConsoleWindow() {
    const float line = ImGui::GetFrameHeightWithSpacing();
    if (ImGui::BeginChild("lines", ImVec2(0.0f, -line))) {
        for (const ConsoleLine& entry : console_) {
            if (entry.is_error) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.3f, 1.0f));
            }
            ImGui::TextWrapped("%s", entry.text.c_str());
            if (entry.is_error) {
                ImGui::PopStyleColor();
            }
        }
        if (console_moved_) {
            ImGui::SetScrollHereY(1.0f);
            console_moved_ = false;
        }
    }
    ImGui::EndChild();
    // Up and down bring back what was typed.
    const auto history = [](ImGuiInputTextCallbackData* data) {
        EditorApp& app = *static_cast<EditorApp*>(data->UserData);
        const int count = static_cast<int>(app.typed_.size());
        if (data->EventKey == ImGuiKey_UpArrow && count > 0) {
            app.typed_at_ = app.typed_at_ < 0 ? count - 1 : std::max(0, app.typed_at_ - 1);
        } else if (data->EventKey == ImGuiKey_DownArrow) {
            app.typed_at_ = app.typed_at_ >= 0 && app.typed_at_ + 1 < count ? app.typed_at_ + 1 : -1;
        }
        data->DeleteChars(0, data->BufTextLen);
        if (app.typed_at_ >= 0) {
            data->InsertChars(0, app.typed_[static_cast<size_t>(app.typed_at_)].c_str());
        }
        return 0;
    };
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputTextWithHint("##command", "a command, for example: entity.add name=box position=\"0 1 0\"   (describe lists them)", console_text_, sizeof(console_text_),
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory, history, this) &&
        console_text_[0] != '\0') {
        const std::string text = console_text_;
        typed_.push_back(text);
        typed_at_ = -1;
        console_text_[0] = '\0';
        CommandCall call;
        std::string error;
        if (ParseCommand(text, call, error)) {
            RunPerson(call);
        } else {
            Say(error, true);
        }
        ImGui::SetKeyboardFocusHere(-1);
    }
}

// --- History ---

void EditorApp::HistoryWindow() {
    const std::vector<EditorStep> done = document_.GetHistory();
    const std::vector<EditorStep> undone = document_.GetRedoHistory();
    ImGui::TextDisabled("click: the level as it was after that step");
    const auto label = [](const EditorStep& step, size_t number) {
        std::string text = step.label.empty() ? "(a change)" : step.label.substr(0, 120);
        return step.author + "   " + text + "##step" + std::to_string(number);
    };
    ui_.Selectable("history.undo", {{"steps", std::to_string(done.size())}}, "(as opened)", done.empty());
    for (size_t i = 0; i < done.size(); ++i) {
        const size_t back = done.size() - 1 - i;
        const bool is_ai = done[i].author != "person";
        if (is_ai) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.8f, 1.0f, 1.0f));
        }
        if (back == 0) {
            ImGui::Selectable(label(done[i], i).c_str(), true);  // view: the step the level is at; nothing to do
        } else {
            ui_.Selectable("history.undo", {{"steps", std::to_string(back)}}, label(done[i], i).c_str(), false);
        }
        if (is_ai) {
            ImGui::PopStyleColor();
        }
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    for (size_t i = 0; i < undone.size(); ++i) {
        ui_.Selectable("history.redo", {{"steps", std::to_string(i + 1)}}, label(undone[i], done.size() + i).c_str(), false);
    }
    ImGui::PopStyleColor();
}

// --- Every command, found by typing (Ctrl+P) ---

void EditorApp::CommandList() {
    if (command_list_ && !ImGui::IsPopupOpen("Commands")) {
        if (command_list_open_) {  // closed by a click beside it
            command_list_open_ = false;
            command_list_ = false;
            return;
        }
        ImGui::OpenPopup("Commands");
        command_list_open_ = true;
        command_filter_[0] = '\0';
        if (!show_all_) {
            command_chosen_.clear();
        }
        command_values_.clear();
        if (!command_asked_.name.empty()) {
            command_chosen_ = command_asked_.name;
            command_values_ = command_asked_.arguments;
            command_asked_ = CommandCall();
        }
    }
    const ImVec2 middle = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(ImVec2(middle.x, 80.0f), ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
    if (!ImGui::BeginPopup("Commands")) {
        command_list_open_ = false;
        command_list_ = false;
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // view: closes the list
        command_list_ = false;
    }
    if (!command_list_) {
        command_list_open_ = false;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const auto run = [this](const std::string& name, const std::map<std::string, std::string>& values) {
        command_list_ = false;
        command_list_open_ = false;
        ImGui::CloseCurrentPopup();
        CommandCall call;
        call.name = name;
        call.arguments = values;
        RunPerson(call);
    };
    const Command* chosen = commands_.Find(command_chosen_);
    if (chosen == nullptr) {
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(540.0f);
        const bool entered = ImGui::InputTextWithHint("##find", "a command's name or title", command_filter_, sizeof(command_filter_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Close")) {  // view: closes the list
            command_list_ = false;
        }
        const Command* first = nullptr;
        if (ImGui::BeginChild("list", ImVec2(600.0f, 380.0f))) {
            for (const Command& command : commands_.GetCommands()) {
                if (!Matches(command.name + " " + command.title + " " + command.description, command_filter_)) {
                    continue;
                }
                first = first == nullptr ? &command : first;
                const std::string label = command.title + "   " + command.name + (command.shortcut.empty() ? "" : "   " + command.shortcut) + "##" + command.name;
                if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_NoAutoClosePopups)) {  // command: the one chosen
                    command_chosen_ = command.name;
                }
                ShowTooltip(command.description);
            }
        }
        ImGui::EndChild();
        if (entered && first != nullptr) {
            command_chosen_ = first->name;
        }
        // One without arguments runs at once; a file is asked for by the system's dialog.
        const Command* now = commands_.Find(command_chosen_);
        const bool asks = now != nullptr && std::any_of(now->parameters.begin(), now->parameters.end(), [](const CommandParameter& parameter) {
                              return parameter.type != "path" && parameter.name != "discard" && parameter.name != "overwrite";
                          });
        if (now != nullptr && !asks && !show_all_) {
            run(now->name, {});
        }
    } else {
        ImGui::Text("%s   %s", chosen->title.c_str(), chosen->name.c_str());
        ImGui::TextWrapped("%s", chosen->description.c_str());
        ImGui::Separator();
        bool first_field = ImGui::IsWindowAppearing();
        for (const CommandParameter& parameter : chosen->parameters) {
            if (first_field && command_values_[parameter.name].empty()) {
                ImGui::SetKeyboardFocusHere();
                first_field = false;
            }
            char buffer[512];
            std::snprintf(buffer, sizeof(buffer), "%s", command_values_[parameter.name].c_str());
            if (!parameter.choices.empty()) {
                if (ImGui::BeginCombo(parameter.name.c_str(), buffer)) {
                    for (const std::string& choice : parameter.choices) {
                        if (ImGui::Selectable(choice.c_str())) {  // view: an argument of the command below
                            command_values_[parameter.name] = choice;
                        }
                    }
                    ImGui::EndCombo();
                }
            } else if (ImGui::InputTextWithHint((parameter.name + (parameter.required ? " *" : "")).c_str(), parameter.initial.c_str(), buffer, sizeof(buffer))) {
                command_values_[parameter.name] = buffer;
            }
            ShowTooltip(parameter.description + " (" + parameter.type + ")");
        }
        std::map<std::string, std::string> values;
        for (const auto& [name, value] : command_values_) {
            if (!value.empty()) {
                values[name] = value;
            }
        }
        const std::string name = chosen->name;
        if (ImGui::Button("Run") ||  // command: the one chosen
            (ImGui::IsKeyPressed(ImGuiKey_Enter, false) && !show_all_)) {  // command: the one chosen
            run(name, values);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("back")) {  // view: to the list
            command_chosen_.clear();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("close")) {  // view: closes the list
            command_list_ = false;
        }
    }
    ImGui::EndPopup();
}

// --- Questions ---

void EditorApp::Dialogs() {
    if (!replace_asked_.name.empty()) {
        ImGui::OpenPopup("Replace");
        if (ImGui::BeginPopupModal("Replace", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(replace_reason_.c_str());
            std::map<std::string, std::string> arguments = replace_asked_.arguments;
            arguments["overwrite"] = "1";
            bool close = ui_.Button(replace_asked_.name, arguments, "Replace it");
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // view: nothing is done
                close = true;
            }
            if (close) {
                replace_asked_ = CommandCall();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    if (!delete_asked_.empty()) {
        ImGui::OpenPopup("Delete");
        if (ImGui::BeginPopupModal("Delete", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            std::string error;
            const bool can = CanDelete(delete_asked_, error);
            const bool is_prefab = fs::path(delete_asked_).extension() == ".prefab";
            ImGui::TextUnformatted(delete_asked_.c_str());
            if (!can) {
                ImGui::TextUnformatted(error.c_str());
            }
            for (size_t i = 0; i < delete_users_.size() && i < 12; ++i) {
                ImGui::Text("used by %s", delete_users_[i].c_str());
            }
            if (delete_users_.size() > 12) {
                ImGui::Text("and %d more", static_cast<int>(delete_users_.size()) - 12);
            }
            bool close = false;
            if (can && is_prefab && !delete_users_.empty()) {
                ImGui::TextUnformatted("Delete those entities first, or unpack them (right click in the Level window).");
            } else if (can) {
                close = ui_.Button("files.delete", {{"path", delete_asked_}, {"force", "1"}}, "Move to the recycle bin");
                ImGui::SameLine();
            }
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // view: nothing is done
                close = true;
            }
            if (close) {
                delete_asked_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    if (ask_unsaved_) {
        ImGui::OpenPopup("Unsaved changes");
        if (ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s has changes that are not saved.", document_.GetPath().empty() ? "The new level" : document_.GetPath().c_str());
            bool go = false;
            bool close = false;
            if (!document_.GetPath().empty()) {
                if (ui_.Button("level.save", {}, "Save")) {
                    ask_unsaved_ = false;
                    ImGui::CloseCurrentPopup();
                    // After it, and only when it could be saved.
                    pressed_.push_back([this, call = asked_] {
                        if (!document_.IsDirty()) {
                            RunPerson(call);
                        }
                    });
                }
                ImGui::SameLine();
            }
            if (ImGui::Button("Do not save")) {  // command: the one asked about, with discard=1
                go = true;
                close = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // view: nothing is done
                close = true;
            }
            if (close) {
                ask_unsaved_ = false;
                ImGui::CloseCurrentPopup();
                if (go) {
                    CommandCall call = asked_;
                    call.arguments["discard"] = "1";
                    RunPerson(call);
                }
            }
            ImGui::EndPopup();
        }
    }
    if (conflict_) {
        ImGui::OpenPopup("Changed on disk");
        if (ImGui::BeginPopupModal("Changed on disk", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s was changed by another program,", document_.GetPath().c_str());
            ImGui::TextUnformatted("and there are changes here that are not saved.");
            if (ui_.Button("level.reload", {}, "Read the file (Ctrl+Z brings yours back)")) {
                conflict_ = false;
            }
            ImGui::SameLine();
            if (ui_.Button("level.keep", {}, "Keep mine (saving writes over it)")) {
                conflict_ = false;
            }
            if (!conflict_) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    if (!recovered_file_.empty() && !conflict_ && !ask_unsaved_) {
        ImGui::OpenPopup("Recover");
        if (ImGui::BeginPopupModal("Recover", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("An editor ended before it saved this level. There is a copy of its changes.");
            if (!crash_text_.empty()) {
                ImGui::TextDisabled("%s", crash_text_.c_str());
            }
            const bool restored = ui_.Button("recovery.restore", {}, "Take the copy (Ctrl+Z goes back to the file)");
            ImGui::SameLine();
            const bool discarded = ui_.Button("recovery.discard", {}, "Throw the copy away");
            if (restored || discarded || recovered_file_.empty()) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
}

} // namespace poligon
