#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "poligon/editor/editor.h"

namespace poligon {

// The editor's one layer of commands (docs/en/editor.md, Commands): everything the editor does is a
// command with a name and named arguments. Buttons, menus, shortcuts and the command list run them;
// so do an agent (poligon editor-command), a script and a test, with the same result.
//
//     poligon::EditorCommands commands(document);
//     poligon::CommandResult result = commands.Run("entity.add name=crate position=\"3 0.5 2\"");
//     if (!result.ok) { std::puts(poligon::FormatCommandResult(result).c_str()); }
//
// As text a command is one line: its name, then NAME=VALUE for each argument; a value with spaces
// stands in quotes ("...", with \" \\ and \n inside). Before the name may stand @author=NAME and
// @series=NAME. Lines of a script that are empty or begin with # are passed over.

enum class CommandKind {
    Query,   // reads, changes nothing
    Change,  // changes the level: one step in the history, recorded
    View,    // the selection, the camera, the windows: no step
    File,    // files: open, save, build
};

// An argument. `type` says how its text is read and checked: "text", "number", "integer", "bool" (0 or
// 1), "position" (three numbers), "entity" (a path: names from the top down joined by /, or #N for the
// N-th entity without a name among its siblings), "entities" (paths separated by spaces), "component" (a component's name), "path" (a file).
struct CommandParameter {
    std::string name;
    std::string type = "text";
    std::string description;
    bool required = false;
    std::string initial;                // its value when left out, as text for people
    std::vector<std::string> choices;   // the allowed values, if it is one of a few
    double minimum = 0.0;               // numbers: the allowed range, when minimum < maximum
    double maximum = 0.0;
};

struct CommandCall {
    std::string name;
    std::map<std::string, std::string> arguments;
    // Who asks: "person" (the windows), or a name ("ai", "script"). The history keeps it.
    std::string author = "person";
    // Steps of one author's one series are taken back by one undo. Empty: a person's steps stand
    // alone; another author's go on with the series they are in (history.new_series begins another).
    std::string series;

    bool Has(const std::string& argument) const { return arguments.count(argument) != 0; }
    std::string Get(const std::string& argument, const std::string& otherwise = "") const;
    double GetNumber(const std::string& argument, double otherwise = 0.0) const;
    bool GetBool(const std::string& argument, bool otherwise = false) const;
};

struct CommandChange {
    std::string what;   // "added", "removed", "changed"
    std::string where;  // "sign", "sign.Transform.position", "terrain.size", or the level's line
    std::string before;
    std::string after;
};

struct CommandError {
    std::string reason;
    std::string file;                  // when the fault is in a file
    int line = 0;
    std::string argument;              // when it is in an argument
    std::vector<std::string> allowed;  // what would have been right
};

struct CommandResult {
    bool ok = true;
    std::string message;  // a sentence for people
    CommandError error;
    std::vector<CommandChange> changes;
    std::string data;     // what was asked for, as JSON; empty when nothing

    void Fail(const std::string& reason, const std::vector<std::string>& allowed = {});
};

// For people: the message or the error, then a line for every change.
std::string FormatCommandResult(const CommandResult& result);
// One line of JSON: ok, command, message, error, changes, data.
std::string CommandResultToJson(const CommandCall& call, const CommandResult& result);

// The text of a call and back; what ParseCommand reads is what FormatCommand writes.
bool ParseCommand(const std::string& line, CommandCall& call, std::string& error);
std::string FormatCommand(const CommandCall& call);
// Text in JSON's quotes.
std::string JsonText(const std::string& text);

// What differs between two levels' texts, entity by entity and member by member.
std::vector<CommandChange> DiffLevels(const std::string& before, const std::string& after);

struct Command {
    std::string name;         // "entity.add"
    std::string title;        // in menus and the command list: "Add entity"
    std::string description;
    CommandKind kind = CommandKind::Change;
    std::vector<CommandParameter> parameters;
    std::string shortcut;     // "Ctrl+S"; empty: none
    // Does it. What it found out for itself (the selected entity, the place in view) it writes into
    // the call's arguments, so that the recorded command gives the same level again.
    std::function<void(CommandCall&, CommandResult&)> run;
};

class EditorCommands {
public:
    // Adds the commands that need nothing but a document: entity.*, component.*, object.*,
    // selection.*, history.*, terrain.set and the other land settings, level.text, describe. The editor
    // program adds its own (level.open, view.*, project.*...).
    explicit EditorCommands(EditorDocument& document);
    ~EditorCommands();
    EditorCommands(const EditorCommands&) = delete;
    EditorCommands& operator=(const EditorCommands&) = delete;

    EditorDocument& GetDocument();
    // A second command of the same name is a fatal error.
    void Add(Command command);
    const Command* Find(const std::string& name) const;
    const std::vector<Command>& GetCommands() const;

    CommandResult Run(CommandCall call);
    CommandResult Run(const std::string& line, const std::string& author = "person");
    // Runs the lines of a script until one fails; `failed_line` is its number, from 1.
    CommandResult RunScript(const std::string& text, const std::string& author, int& failed_line);
    // Called after every command that was run, also from outside, with its result: the console.
    void SetListener(std::function<void(const CommandCall&, const CommandResult&)> listener);

    // --- A widget or a handle a person holds ---
    //
    // BeginLive when it is taken hold of; RunLive for every value on the way (shown at once, without a
    // step of its own); EndLive when it is let go: one step, recorded as the last command of every
    // target. Meanwhile other authors may not change the entity held.
    void BeginLive(const std::string& entity_path = "");
    CommandResult RunLive(CommandCall call);
    void EndLive();
    bool IsLive() const;

    // --- The record ---
    //
    // The commands of the history's steps (those taken back left out), one per line: run as a script on
    // the level as it was opened they give the level as it is. `complete`: whether every step was made
    // by commands.
    std::vector<std::string> GetRecord(bool& complete) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon
