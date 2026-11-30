// The editor's command layer: calls as text, results, the registry, live edits and the record. The
// commands on a document are in document_commands.cpp.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>

#include "poligon/core/fatal_error.h"
#include "poligon/editor/commands.h"
#include "document_commands.h"
#include "json_writer.h"

namespace poligon {

// --- Calls ---

std::string CommandCall::Get(const std::string& argument, const std::string& otherwise) const {
    const auto found = arguments.find(argument);
    return found != arguments.end() ? found->second : otherwise;
}

double CommandCall::GetNumber(const std::string& argument, double otherwise) const {
    const auto found = arguments.find(argument);
    return found != arguments.end() ? std::strtod(found->second.c_str(), nullptr) : otherwise;
}

bool CommandCall::GetBool(const std::string& argument, bool otherwise) const {
    const auto found = arguments.find(argument);
    return found != arguments.end() ? found->second == "1" : otherwise;
}

namespace {

bool IsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// One word, quotes taken off; false when a quote is not closed.
bool ReadValue(const std::string& line, size_t& at, std::string& value, std::string& error) {
    value.clear();
    if (at >= line.size() || line[at] != '"') {
        while (at < line.size() && !IsSpace(line[at])) {
            value += line[at++];
        }
        return true;
    }
    for (++at; at < line.size(); ++at) {
        if (line[at] == '"') {
            ++at;
            if (at < line.size() && !IsSpace(line[at])) {
                error = "a space is missing after the closing quote";
                return false;
            }
            return true;
        }
        if (line[at] == '\\' && at + 1 < line.size()) {
            ++at;
            value += line[at] == 'n' ? '\n' : line[at];
        } else {
            value += line[at];
        }
    }
    error = "a quote is not closed";
    return false;
}

std::string WriteValue(const std::string& value) {
    const bool plain = !value.empty() && value.find_first_of(" \t\r\n\"\\#") == std::string::npos;
    if (plain) {
        return value;
    }
    std::string out = "\"";
    for (const char c : value) {
        if (c == '\n') {
            out += "\\n";
        } else if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (c != '\r') {
            out += c;
        }
    }
    return out + "\"";
}

std::string Trim(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

} // namespace

bool ParseCommand(const std::string& line, CommandCall& call, std::string& error) {
    call.name.clear();
    call.arguments.clear();
    size_t at = 0;
    while (true) {
        while (at < line.size() && IsSpace(line[at])) {
            ++at;
        }
        if (at == line.size()) {
            break;
        }
        std::string name;
        while (at < line.size() && !IsSpace(line[at]) && line[at] != '=') {
            name += line[at++];
        }
        const bool is_argument = at < line.size() && line[at] == '=';
        std::string value;
        if (is_argument) {
            ++at;
            if (!ReadValue(line, at, value, error)) {
                return false;
            }
        }
        if (name == "@author" || name == "@series") {
            if (!is_argument || value.empty() || !call.name.empty()) {
                error = name + " takes a value and stands before the command";
                return false;
            }
            (name == "@author" ? call.author : call.series) = value;
        } else if (call.name.empty()) {
            if (is_argument) {
                error = "a command's name comes first, then NAME=VALUE arguments";
                return false;
            }
            call.name = name;
        } else if (!is_argument || name.empty()) {
            error = "\"" + name + "\" is not an argument: arguments are NAME=VALUE (a value with spaces in quotes)";
            return false;
        } else if (!call.arguments.emplace(name, value).second) {
            error = "argument \"" + name + "\" is given twice";
            return false;
        }
    }
    if (call.name.empty()) {
        error = "no command";
        return false;
    }
    return true;
}

std::string FormatCommand(const CommandCall& call) {
    std::string out = call.name;
    for (const auto& [name, value] : call.arguments) {
        out += " " + name + "=" + WriteValue(value);
    }
    return out;
}

// --- Results ---

void CommandResult::Fail(const std::string& reason, const std::vector<std::string>& allowed) {
    ok = false;
    error.reason = reason;
    error.allowed = allowed;
}

std::string JsonText(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

std::string FormatCommandResult(const CommandResult& result) {
    std::string out;
    if (!result.ok) {
        out = "error: ";
        if (!result.error.file.empty()) {
            out += result.error.file + (result.error.line > 0 ? ":" + std::to_string(result.error.line) : std::string()) + ": ";
        }
        if (!result.error.argument.empty()) {
            out += result.error.argument + ": ";
        }
        out += result.error.reason;
        if (!result.error.allowed.empty()) {
            out += "\nallowed:";
            size_t shown = 0;
            for (const std::string& value : result.error.allowed) {
                if (++shown > 24) {
                    out += " ... (" + std::to_string(result.error.allowed.size()) + " in all)";
                    break;
                }
                out += " " + value;
            }
        }
        return out;
    }
    out = result.message;
    size_t shown = 0;
    for (const CommandChange& change : result.changes) {
        if (++shown > 24) {
            out += "\n  ... " + std::to_string(result.changes.size()) + " changes in all";
            break;
        }
        out += (out.empty() ? "" : "\n") + std::string("  ") + change.what + " " + change.where;
        if (change.what == "changed") {
            out += ": " + change.before + " -> " + change.after;
        } else if (!change.after.empty()) {
            out += ": " + change.after;
        }
    }
    if (out.empty()) {
        out = result.data.empty() ? "done" : result.data;
    }
    return out;
}

std::string CommandResultToJson(const CommandCall& call, const CommandResult& result) {
    JsonWriter json;
    json.BeginObject().Key("ok").Bool(result.ok).Key("command").Text(call.name);
    if (!result.message.empty()) {
        json.Key("message").Text(result.message);
    }
    if (!result.ok) {
        json.Key("error").BeginObject().Key("reason").Text(result.error.reason);
        if (!result.error.file.empty()) {
            json.Key("file").Text(result.error.file).Key("line").Integer(result.error.line);
        }
        if (!result.error.argument.empty()) {
            json.Key("argument").Text(result.error.argument);
        }
        if (!result.error.allowed.empty()) {
            json.Key("allowed").Texts(result.error.allowed);
        }
        json.EndObject();
    }
    json.Key("changes").BeginArray();
    for (const CommandChange& change : result.changes) {
        json.BeginObject().Key("what").Text(change.what).Key("where").Text(change.where);
        if (!change.before.empty() || change.what == "changed") {
            json.Key("before").Text(change.before);
        }
        if (!change.after.empty() || change.what == "changed") {
            json.Key("after").Text(change.after);
        }
        json.EndObject();
    }
    json.EndArray();
    if (!result.data.empty()) {
        json.Key("data").Raw(result.data);
    }
    json.EndObject();
    return json.GetText();
}

// --- What changed ---

namespace {

struct LevelParts {
    std::vector<std::string> order;             // the keys of `values`
    std::map<std::string, std::string> values;  // "sign" -> "", "sign.Transform.position" -> "1 2 3"
    std::vector<std::string> lines;             // the level's own lines
};

LevelParts SplitLevel(const std::string& text) {
    LevelParts parts;
    std::vector<std::string> path;
    std::vector<std::map<std::string, int>> seen(1);
    std::istringstream stream(text);
    for (std::string raw; std::getline(stream, raw);) {
        const std::string line = Trim(raw);
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const size_t space = line.find(' ');
        const std::string word = line.substr(0, space);
        const std::string rest = space == std::string::npos ? std::string() : Trim(line.substr(space + 1));
        std::string key;
        if (word == "entity" || (word == "child" && !path.empty())) {
            std::string name = rest;
            if (name.empty()) {
                name = "#" + std::to_string(seen.back()["#"]++);
            }
            path.push_back((path.empty() ? std::string() : path.back() + "/") + name);
            seen.emplace_back();
            key = path.back();
        } else if (word == "end" && !path.empty()) {
            path.pop_back();
            seen.pop_back();
            continue;
        } else if (!path.empty()) {
            key = path.back() + "." + word + (word.rfind("without_", 0) == 0 ? " " + rest : std::string());
        } else {
            parts.lines.push_back(line);
            continue;
        }
        if (parts.values.emplace(key, word == "entity" || word == "child" ? std::string() : rest).second) {
            parts.order.push_back(key);
        }
    }
    return parts;
}

} // namespace

std::vector<CommandChange> DiffLevels(const std::string& before_text, const std::string& after_text) {
    const LevelParts before = SplitLevel(before_text);
    const LevelParts after = SplitLevel(after_text);
    std::vector<CommandChange> changes;

    // The level's own lines: a setting's line is found again by its first word, others as they are.
    std::vector<std::string> gone;
    std::vector<std::string> added = after.lines;
    for (const std::string& line : before.lines) {
        const auto same = std::find(added.begin(), added.end(), line);
        if (same != added.end()) {
            added.erase(same);
        } else {
            gone.push_back(line);
        }
    }
    const auto split = [](const std::string& line) {
        const size_t space = line.find(' ');
        return std::make_pair(line.substr(0, space), space == std::string::npos ? std::string() : line.substr(space + 1));
    };
    for (const std::string& line : gone) {
        const auto [word, value] = split(line);
        const auto match = std::find_if(added.begin(), added.end(), [&](const std::string& other) { return split(other).first == word; });
        if (match != added.end()) {
            changes.push_back({"changed", word, value, split(*match).second});
            added.erase(match);
        } else {
            changes.push_back({"removed", word, value, ""});
        }
    }
    for (const std::string& line : added) {
        changes.push_back({"added", split(line).first, "", split(line).second});
    }

    // The entities: what is inside an entity that is new or gone is not listed on its own.
    const auto is_inside = [](const std::string& key, const std::vector<std::string>& whole) {
        for (const std::string& entity : whole) {
            if (key.size() > entity.size() && key.compare(0, entity.size(), entity) == 0 && (key[entity.size()] == '.' || key[entity.size()] == '/')) {
                return true;
            }
        }
        return false;
    };
    const auto is_entity = [](const LevelParts& parts, const std::string& key) {
        const size_t slash = key.find_last_of('/');
        return key.find('.', slash == std::string::npos ? 0 : slash) == std::string::npos && parts.values.count(key) != 0;
    };
    std::vector<std::string> whole;
    for (const std::string& key : before.order) {
        const auto now = after.values.find(key);
        const std::string& old = before.values.at(key);
        if (now == after.values.end()) {
            if (!is_inside(key, whole)) {
                changes.push_back({"removed", key, old, ""});
                if (is_entity(before, key)) {
                    whole.push_back(key);
                }
            }
        } else if (now->second != old) {
            changes.push_back({"changed", key, old, now->second});
        }
    }
    whole.clear();
    for (const std::string& key : after.order) {
        if (before.values.count(key) == 0 && !is_inside(key, whole)) {
            changes.push_back({"added", key, "", after.values.at(key)});
            if (is_entity(after, key)) {
                whole.push_back(key);
            }
        }
    }
    return changes;
}

// --- The registry ---

struct EditorCommands::Impl {
    EditorDocument& document;
    std::vector<Command> commands;
    std::map<std::string, size_t> by_name;
    std::function<void(const CommandCall&, const CommandResult&)> listener;
    std::map<std::string, int> series_number;  // author -> the number of the series they are in
    int depth = 0;                             // commands run by commands

    bool live = false;
    std::string live_entity;
    std::string live_before;
    std::vector<std::pair<std::string, CommandCall>> live_calls;  // target -> its last command

    // Whether the call's text arguments fit the command's parameters.
    bool Check(const Command& command, CommandCall& call, CommandResult& result);
    EditorStep MakeStep(const CommandCall& call) const;
    bool Holds(const CommandCall& call) const;
};

namespace {

// How alike two names are: letters that follow each other in both.
size_t CommonPrefix(const std::string& a, const std::string& b) {
    size_t n = 0;
    while (n < a.size() && n < b.size() && a[n] == b[n]) {
        ++n;
    }
    return n;
}

bool IsNumber(const std::string& text, double& value) {
    char* end = nullptr;
    value = std::strtod(text.c_str(), &end);
    return !text.empty() && *end == '\0' && std::isfinite(value);
}

} // namespace

bool EditorCommands::Impl::Check(const Command& command, CommandCall& call, CommandResult& result) {
    std::vector<std::string> names;
    for (const CommandParameter& parameter : command.parameters) {
        names.push_back(parameter.name);
    }
    for (const auto& [name, value] : call.arguments) {
        if (std::find(names.begin(), names.end(), name) == names.end()) {
            result.Fail(command.name + " has no argument \"" + name + "\"", names);
            result.error.argument = name;
            return false;
        }
    }
    for (const CommandParameter& parameter : command.parameters) {
        const auto found = call.arguments.find(parameter.name);
        if (found == call.arguments.end()) {
            if (parameter.required) {
                result.Fail(command.name + " needs " + parameter.name + " (" + parameter.description + ")");
                result.error.argument = parameter.name;
                return false;
            }
            continue;
        }
        const std::string& value = found->second;
        const auto refuse = [&](const std::string& reason, const std::vector<std::string>& allowed = {}) {
            result.Fail(reason, allowed);
            result.error.argument = parameter.name;
            return false;
        };
        if (!parameter.choices.empty() && std::find(parameter.choices.begin(), parameter.choices.end(), value) == parameter.choices.end()) {
            return refuse("\"" + value + "\" is not one of its values", parameter.choices);
        }
        double number = 0.0;
        if (parameter.type == "bool" && value != "0" && value != "1") {
            return refuse("\"" + value + "\" is not 0 or 1", {"0", "1"});
        }
        if (parameter.type == "number" || parameter.type == "integer") {
            if (!IsNumber(value, number) || (parameter.type == "integer" && number != std::floor(number))) {
                return refuse("\"" + value + "\" is not a " + (parameter.type == "integer" ? "whole number" : "number"));
            }
            if (parameter.minimum < parameter.maximum && (number < parameter.minimum || number > parameter.maximum)) {
                std::ostringstream range;
                range << parameter.minimum << " to " << parameter.maximum;
                return refuse(value + " is out of its range", {range.str()});
            }
        }
        if (parameter.type == "position") {
            std::istringstream stream(value);
            std::string word;
            int count = 0;
            while (stream >> word && IsNumber(word, number)) {
                ++count;
                word.clear();
            }
            if (count != 3 || !word.empty()) {
                return refuse("\"" + value + "\" is not three numbers", {"X Y Z"});
            }
        }
    }
    return true;
}

EditorStep EditorCommands::Impl::MakeStep(const CommandCall& call) const {
    EditorStep step;
    step.label = FormatCommand(call);
    step.commands = {step.label};
    step.author = call.author;
    step.series = call.series;
    if (step.series.empty() && call.author != "person") {
        const auto number = series_number.find(call.author);
        step.series = call.author + " " + std::to_string(number != series_number.end() ? number->second : 1);
    }
    return step;
}

// Whether the call is about the entity a person holds (or something above or below it).
bool EditorCommands::Impl::Holds(const CommandCall& call) const {
    if (!live || live_entity.empty() || call.author == "person") {
        return false;
    }
    std::string targets = call.Get("entity");
    if (targets.empty()) {
        for (const flecs::entity selected : document.GetSelectedEntities()) {
            targets += document.GetEntityPath(selected) + " ";
        }
    }
    const auto is_under = [](const std::string& path, const std::string& top) {
        return path == top || (path.size() > top.size() && path.compare(0, top.size(), top) == 0 && path[top.size()] == '/');
    };
    std::istringstream target_stream(targets);
    for (std::string target; target_stream >> target;) {
        std::istringstream held_stream(live_entity);
        for (std::string held; held_stream >> held;) {
            if (is_under(target, held) || is_under(held, target)) {
                return true;
            }
        }
    }
    return false;
}

EditorCommands::EditorCommands(EditorDocument& document) : impl_(new Impl{document, {}, {}, {}, {}}) {
    AddDocumentCommands(*this, impl_->series_number);
}

EditorCommands::~EditorCommands() = default;

EditorDocument& EditorCommands::GetDocument() {
    return impl_->document;
}

void EditorCommands::Add(Command command) {
    if (!impl_->by_name.emplace(command.name, impl_->commands.size()).second) {
        FatalError(("EditorCommands: two commands named " + command.name).c_str());
    }
    impl_->commands.push_back(std::move(command));
}

const Command* EditorCommands::Find(const std::string& name) const {
    const auto found = impl_->by_name.find(name);
    return found != impl_->by_name.end() ? &impl_->commands[found->second] : nullptr;
}

const std::vector<Command>& EditorCommands::GetCommands() const {
    return impl_->commands;
}

void EditorCommands::SetListener(std::function<void(const CommandCall&, const CommandResult&)> listener) {
    impl_->listener = std::move(listener);
}

CommandResult EditorCommands::Run(CommandCall call) {
    Impl& impl = *impl_;
    CommandResult result;
    const Command* found = Find(call.name);
    if (found == nullptr) {
        // The names nearest to it.
        std::vector<std::string> names;
        for (const Command& command : impl.commands) {
            names.push_back(command.name);
        }
        std::stable_sort(names.begin(), names.end(), [&](const std::string& a, const std::string& b) {
            return CommonPrefix(a, call.name) > CommonPrefix(b, call.name);
        });
        names.resize(std::min<size_t>(names.size(), 12));
        result.Fail("no command named \"" + call.name + "\" (the command \"describe\" lists them)", names);
    } else if (impl.Check(*found, call, result)) {
        const Command command = *found;
        static const std::set<std::string> kLevelOnly = {"object", "terrain", "water", "world", "ground", "plants", "land"};
        if (impl.document.IsPrefab() && command.kind == CommandKind::Change && kLevelOnly.count(call.name.substr(0, call.name.find('.'))) != 0) {
            result.Fail("a prefab is open: it has no land and no things put by hand");
        } else if (command.kind != CommandKind::Change || impl.depth > 0) {
            ++impl.depth;
            command.run(call, result);
            --impl.depth;
        } else if (impl.Holds(call)) {
            result.Fail("a person is moving or changing " + impl.live_entity + " just now; try again when it is let go");
        } else {
            // A change in the middle of a person's drag: the drag so far is a step, and goes on after.
            const bool split = impl.live;
            const std::string held = impl.live_entity;
            if (split) {
                EndLive();
            }
            const std::string before = impl.document.GetLevelText();
            impl.document.BeginChange(impl.MakeStep(call));
            ++impl.depth;
            command.run(call, result);
            --impl.depth;
            if (result.ok) {
                impl.document.LabelChange(impl.MakeStep(call));  // with what the command found out
                impl.document.EndChange();
                result.changes = DiffLevels(before, impl.document.GetLevelText());
            } else {
                impl.document.CancelChange();
            }
            if (split) {
                BeginLive(held);
            }
        }
    }
    if (impl.depth == 0 && impl.listener) {
        impl.listener(call, result);
    }
    return result;
}

CommandResult EditorCommands::Run(const std::string& line, const std::string& author) {
    CommandCall call;
    call.author = author;
    std::string error;
    if (!ParseCommand(line, call, error)) {
        CommandResult result;
        result.Fail(error);
        return result;
    }
    return Run(call);
}

CommandResult EditorCommands::RunScript(const std::string& text, const std::string& author, int& failed_line) {
    CommandResult result;
    std::istringstream stream(text);
    int number = 0;
    int run = 0;
    failed_line = 0;
    for (std::string raw; std::getline(stream, raw);) {
        ++number;
        const std::string line = Trim(raw);
        if (line.empty() || line[0] == '#' || (run == 0 && line == "poligon-commands 1")) {
            continue;
        }
        result = Run(line, author);
        if (!result.ok) {
            failed_line = number;
            return result;
        }
        ++run;
    }
    CommandResult done;
    done.message = std::to_string(run) + " commands run";
    return done;
}

void EditorCommands::BeginLive(const std::string& entity_path) {
    Impl& impl = *impl_;
    if (impl.live) {
        return;
    }
    impl.live = true;
    impl.live_entity = entity_path;
    impl.live_calls.clear();
    impl.live_before = impl.document.GetLevelText();
    impl.document.BeginChange(EditorStep{});
}

CommandResult EditorCommands::RunLive(CommandCall call) {
    Impl& impl = *impl_;
    if (!impl.live) {
        return Run(call);
    }
    CommandResult result;
    const Command* command = Find(call.name);
    if (command == nullptr || command->kind != CommandKind::Change) {
        FatalError(("EditorCommands::RunLive: " + call.name + " is not a command that changes the level").c_str());
    }
    if (impl.Check(*command, call, result)) {
        ++impl.depth;
        command->run(call, result);
        --impl.depth;
    }
    if (result.ok) {
        // The last value of each target is what the step comes to.
        std::string target = call.name;
        for (const char* argument : {"entity", "member", "object", "name", "component"}) {
            target += "|" + call.Get(argument);
        }
        const auto same = std::find_if(impl.live_calls.begin(), impl.live_calls.end(), [&](const auto& kept) { return kept.first == target; });
        if (same != impl.live_calls.end()) {
            impl.live_calls.erase(same);
        }
        impl.live_calls.emplace_back(target, call);
    }
    return result;
}

void EditorCommands::EndLive() {
    Impl& impl = *impl_;
    if (!impl.live) {
        return;
    }
    impl.live = false;
    impl.live_entity.clear();
    CommandResult result;
    if (!impl.live_calls.empty()) {
        EditorStep step = impl.MakeStep(impl.live_calls.back().second);
        step.commands.clear();
        for (const auto& [target, call] : impl.live_calls) {
            step.commands.push_back(FormatCommand(call));
        }
        impl.document.LabelChange(step);
    }
    impl.document.EndChange();
    result.changes = DiffLevels(impl.live_before, impl.document.GetLevelText());
    if (!result.changes.empty() && impl.listener && !impl.live_calls.empty()) {
        impl.listener(impl.live_calls.back().second, result);
    }
    impl.live_calls.clear();
}

bool EditorCommands::IsLive() const {
    return impl_->live;
}

std::vector<std::string> EditorCommands::GetRecord(bool& complete) const {
    std::vector<std::string> record;
    complete = true;
    for (const EditorStep& step : impl_->document.GetHistory()) {
        complete = complete && !step.commands.empty();
        record.insert(record.end(), step.commands.begin(), step.commands.end());
    }
    return record;
}

} // namespace poligon
