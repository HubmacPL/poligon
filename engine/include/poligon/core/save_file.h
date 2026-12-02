#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace poligon {

// Tools for a game's save files. The engine gives the tools, the game decides what it saves: there
// are no slots, save menus or saving by itself. A save file is text made of named sections, which
// the game fills with what the engine's modules give it (Scene::SaveEntities, PhysicsWorld::SaveState,
// ParticleEmitter::SaveState, TrampleMap::SaveState, the tick) and with text of its own:
//
//     poligon-save 1
//     version 3                  the game's own number of its save format
//     section entities 12        then exactly 12 lines of that section
//     ...
//     section physics 4
//     ...
//
// Sections keep their order; their names are a game's choice (letters, digits, '_', '.', '-').
// Lines of a section may be anything but must not hold a line break of their own (base64 for bytes).

struct SaveFile {
    int version = 1;
    std::vector<std::pair<std::string, std::string>> sections;  // name, text (lines, each ending in '\n')

    // The section's text, nullptr when there is none.
    const std::string* Find(const std::string& name) const;
    // Sets a section, replacing one of that name where it stands, else adding it at the end.
    void Set(const std::string& name, const std::string& text);
    void Remove(const std::string& name);
};

std::string WriteSaveFileText(const SaveFile& file);
// False and `error` (with the line) when the text is not a save file.
bool ParseSaveFileText(const std::string& text, SaveFile& file, std::string& error);

// Brings an older save to the game's current version: called with a file of version V, it changes
// what changed in V + 1 and sets `file.version` to V + 1. Keyed by V.
using SaveMigration = std::function<bool(SaveFile& file, std::string& error)>;

// Writes the file so that a crash or a full disk at any moment leaves either the old file whole or
// the new one: the text goes to PATH.tmp, which is flushed to the disk and then put in the old
// one's place. The folder must exist.
bool WriteSaveFile(const std::filesystem::path& path, const SaveFile& file, std::string& error);
// Reads a save file and, when it is older than `current_version`, runs the migrations from its version
// up, one by one. A file newer than the game, or one without a migration it needs, is an error.
bool ReadSaveFile(const std::filesystem::path& path, int current_version, const std::map<int, SaveMigration>& migrations,
                  SaveFile& file, std::string& error);

// Writes any file the same safe way: a temporary file beside it, flushed, then put in its place.
bool WriteFileSafely(const std::filesystem::path& path, const std::string& bytes, std::string& error);

// The user's folder for a game's saves (and its settings): on Windows
// %APPDATA%\COMPANY\GAME\ (SDL_GetPrefPath), made when it is not there. Empty when it cannot be.
// Names may hold letters, digits, spaces, '_' and '-'.
std::filesystem::path GetUserSaveFolder(const std::string& company, const std::string& game);

// Bytes as base64 text (RFC 4648, with '=' padding) and back: for binary state in a save's lines.
std::string EncodeBase64(const void* data, std::size_t size);
bool DecodeBase64(const std::string& text, std::vector<std::uint8_t>& bytes);

} // namespace poligon
