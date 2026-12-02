// Save files (poligon/core/save_file.h).
#include "poligon/core/save_file.h"

#include <charconv>
#include <cstdio>
#include <fstream>
#include <sstream>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <SDL3/SDL.h>

#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

constexpr const char* kHeader = "poligon-save 1";

bool IsSectionName(const std::string& name) {
    if (name.empty()) {
        return false;
    }
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

template <typename T>
bool ParseNumber(const std::string& text, T& value) {
    const std::from_chars_result parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && !text.empty();
}

const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

} // namespace

const std::string* SaveFile::Find(const std::string& name) const {
    for (const auto& section : sections) {
        if (section.first == name) {
            return &section.second;
        }
    }
    return nullptr;
}

void SaveFile::Set(const std::string& name, const std::string& text) {
    for (auto& section : sections) {
        if (section.first == name) {
            section.second = text;
            return;
        }
    }
    sections.emplace_back(name, text);
}

void SaveFile::Remove(const std::string& name) {
    for (auto it = sections.begin(); it != sections.end(); ++it) {
        if (it->first == name) {
            sections.erase(it);
            return;
        }
    }
}

std::string WriteSaveFileText(const SaveFile& file) {
    std::string out = std::string(kHeader) + "\nversion " + std::to_string(file.version) + "\n";
    for (const auto& section : file.sections) {
        std::string text = section.second;
        if (!text.empty() && text.back() != '\n') {
            text += '\n';
        }
        int lines = 0;
        for (const char c : text) {
            lines += c == '\n' ? 1 : 0;
        }
        out += "section " + section.first + " " + std::to_string(lines) + "\n" + text;
    }
    return out;
}

bool ParseSaveFileText(const std::string& text, SaveFile& file, std::string& error) {
    file = SaveFile{};
    std::istringstream stream(text);
    std::string line;
    int number = 0;
    const auto fail = [&](const std::string& reason) {
        error = "line " + std::to_string(number) + ": " + reason;
        return false;
    };
    const auto next = [&]() {
        if (!std::getline(stream, line)) {
            return false;
        }
        ++number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return true;
    };
    if (!next() || line != kHeader) {
        number = 1;
        return fail("a save file starts with \"poligon-save 1\"");
    }
    if (!next() || line.compare(0, 8, "version ") != 0 || !ParseNumber(line.substr(8), file.version)) {
        return fail("expected \"version N\"");
    }
    while (next()) {
        if (line.empty()) {
            continue;
        }
        std::istringstream words(line);
        std::string word;
        std::string name;
        std::string count_text;
        int count = 0;
        if (!(words >> word >> name >> count_text) || word != "section" || !IsSectionName(name) || !ParseNumber(count_text, count) || count < 0) {
            return fail("expected \"section NAME LINES\"");
        }
        if (file.Find(name) != nullptr) {
            return fail("section \"" + name + "\" twice");
        }
        std::string body;
        for (int i = 0; i < count; ++i) {
            if (!next()) {
                return fail("section \"" + name + "\" ends before its " + std::to_string(count) + " lines");
            }
            body += line + "\n";
        }
        file.sections.emplace_back(name, body);
    }
    return true;
}

bool WriteFileSafely(const std::filesystem::path& path, const std::string& bytes, std::string& error) {
    const std::filesystem::path temporary = std::filesystem::path(path.native() + L".tmp");
    HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = "cannot write " + temporary.string();
        return false;
    }
    DWORD written = 0;
    const bool wrote = bytes.empty() || (WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size());
    // On the disk itself, not only in the system's cache, before it takes the old file's place.
    const bool flushed = wrote && FlushFileBuffers(handle);
    CloseHandle(handle);
    if (!flushed) {
        DeleteFileW(temporary.c_str());
        error = "cannot write all of " + temporary.string() + " (is the disk full?)";
        return false;
    }
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        error = "cannot put " + temporary.string() + " in the place of " + path.string();
        return false;
    }
    return true;
}

bool WriteSaveFile(const std::filesystem::path& path, const SaveFile& file, std::string& error) {
    for (const auto& section : file.sections) {
        if (!IsSectionName(section.first)) {
            error = "\"" + section.first + "\" is no section name (letters, digits, '_', '.', '-')";
            return false;
        }
    }
    return WriteFileSafely(path, WriteSaveFileText(file), error);
}

bool ReadSaveFile(const std::filesystem::path& path, int current_version, const std::map<int, SaveMigration>& migrations,
                  SaveFile& file, std::string& error) {
    std::string text;
    if (!ReadFileText(path, text)) {
        error = "cannot read " + path.string();
        return false;
    }
    if (!ParseSaveFileText(text, file, error)) {
        error = path.string() + ": " + error;
        return false;
    }
    if (file.version > current_version) {
        error = path.string() + ": saved by a newer game (version " + std::to_string(file.version) + ", this one reads up to " +
                std::to_string(current_version) + ")";
        return false;
    }
    while (file.version < current_version) {
        const auto migration = migrations.find(file.version);
        if (migration == migrations.end()) {
            error = path.string() + ": no way from version " + std::to_string(file.version) + " to " + std::to_string(file.version + 1);
            return false;
        }
        const int from = file.version;
        std::string reason;
        if (!migration->second(file, reason)) {
            error = path.string() + ": from version " + std::to_string(from) + ": " + reason;
            return false;
        }
        if (file.version != from + 1) {
            error = path.string() + ": the migration from version " + std::to_string(from) + " must leave version " + std::to_string(from + 1);
            return false;
        }
    }
    return true;
}

std::filesystem::path GetUserSaveFolder(const std::string& company, const std::string& game) {
    char* folder = SDL_GetPrefPath(company.c_str(), game.c_str());  // makes it when it is not there
    if (folder == nullptr) {
        return {};
    }
    const std::string utf8 = folder;
    const std::filesystem::path result(std::u8string(utf8.begin(), utf8.end()));
    SDL_free(folder);
    return result;
}

std::string EncodeBase64(const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (std::size_t i = 0; i < size; i += 3) {
        const std::uint32_t a = bytes[i];
        const std::uint32_t b = i + 1 < size ? bytes[i + 1] : 0u;
        const std::uint32_t c = i + 2 < size ? bytes[i + 2] : 0u;
        const std::uint32_t triple = (a << 16) | (b << 8) | c;
        out += kBase64[(triple >> 18) & 63];
        out += kBase64[(triple >> 12) & 63];
        out += i + 1 < size ? kBase64[(triple >> 6) & 63] : '=';
        out += i + 2 < size ? kBase64[triple & 63] : '=';
    }
    return out;
}

bool DecodeBase64(const std::string& text, std::vector<std::uint8_t>& bytes) {
    bytes.clear();
    if (text.size() % 4 != 0) {
        return false;
    }
    const auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    bytes.reserve(text.size() / 4 * 3);
    for (std::size_t i = 0; i < text.size(); i += 4) {
        const int padding = (text[i + 3] == '=' ? 1 : 0) + (text[i + 2] == '=' ? 1 : 0);
        if (padding > 0 && i + 4 != text.size()) {
            return false;
        }
        std::uint32_t triple = 0;
        for (int k = 0; k < 4; ++k) {
            const int v = k >= 4 - padding ? 0 : value(text[i + static_cast<std::size_t>(k)]);
            if (v < 0) {
                return false;
            }
            triple = (triple << 6) | static_cast<std::uint32_t>(v);
        }
        bytes.push_back(static_cast<std::uint8_t>(triple >> 16));
        if (padding < 2) {
            bytes.push_back(static_cast<std::uint8_t>(triple >> 8));
        }
        if (padding < 1) {
            bytes.push_back(static_cast<std::uint8_t>(triple));
        }
    }
    return true;
}

} // namespace poligon
