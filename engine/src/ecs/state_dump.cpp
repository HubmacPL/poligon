#include "poligon/ecs/state_dump.h"

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

#include "poligon/core/binary_io.h"
#include "poligon/core/fatal_error.h"

namespace poligon {

namespace {

void AppendEscaped(std::string& out, const char* text) {
    out += '"';
    for (const char* c = text; *c != '\0'; ++c) {
        const unsigned char byte = static_cast<unsigned char>(*c);
        if (byte == '"' || byte == '\\') {
            out += '\\';
            out += *c;
        } else if (byte < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", byte);
            out += buffer;
        } else {
            out += *c;
        }
    }
    out += '"';
}

void AppendFloating(std::string& out, double value, int significant_digits) {
    // JSON has no representation for these, so they are written as strings.
    if (std::isnan(value)) {
        out += "\"nan\"";
        return;
    }
    if (std::isinf(value)) {
        out += value > 0 ? "\"inf\"" : "\"-inf\"";
        return;
    }
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.*g", significant_digits, value);
    out += buffer;
}

void AppendSigned(std::string& out, std::int64_t value) {
    out += std::to_string(value);
}

void AppendUnsigned(std::string& out, std::uint64_t value) {
    out += std::to_string(value);
}

template <typename T>
T ReadAs(const void* pointer) {
    T value;
    std::memcpy(&value, pointer, sizeof(T));
    return value;
}

// Text form of an id: "Position" for a component, "(ChildOf,parent)" for a pair.
std::string GetIdText(const ecs_world_t* world, ecs_id_t id) {
    char* text = ecs_id_str(world, id);
    std::string result = text != nullptr ? text : "";
    ecs_os_free(text);
    return result;
}

void AppendPrimitive(std::string& out, const ecs_world_t* world, ecs_primitive_kind_t kind, const void* pointer,
                     const std::string& component_name) {
    switch (kind) {
    case EcsBool:
        out += ReadAs<bool>(pointer) ? "true" : "false";
        return;
    case EcsChar:
    case EcsI8:
        AppendSigned(out, ReadAs<std::int8_t>(pointer));
        return;
    case EcsByte:
    case EcsU8:
        AppendUnsigned(out, ReadAs<std::uint8_t>(pointer));
        return;
    case EcsU16:
        AppendUnsigned(out, ReadAs<std::uint16_t>(pointer));
        return;
    case EcsU32:
        AppendUnsigned(out, ReadAs<std::uint32_t>(pointer));
        return;
    case EcsU64:
    case EcsUPtr:
        AppendUnsigned(out, ReadAs<std::uint64_t>(pointer));
        return;
    case EcsI16:
        AppendSigned(out, ReadAs<std::int16_t>(pointer));
        return;
    case EcsI32:
        AppendSigned(out, ReadAs<std::int32_t>(pointer));
        return;
    case EcsI64:
    case EcsIPtr:
        AppendSigned(out, ReadAs<std::int64_t>(pointer));
        return;
    case EcsF32:
        AppendFloating(out, ReadAs<float>(pointer), 9);
        return;
    case EcsF64:
        AppendFloating(out, ReadAs<double>(pointer), 17);
        return;
    case EcsEntity:
    case EcsId:
        // Entities are written as their full 64-bit id (index and generation).
        AppendUnsigned(out, ReadAs<std::uint64_t>(pointer));
        return;
    case EcsString:
        break;
    }
    (void)world;
    const std::string message =
        "DumpWorldStateToJson: component " + component_name + " has a member type the dump does not support yet";
    FatalError(message.c_str());
}

// Writes one value of `type` on a single line. Returns false when the type has no reflection data.
bool AppendValue(std::string& out, const ecs_world_t* world, ecs_entity_t type, const void* pointer,
                 const std::string& component_name) {
    if (const EcsPrimitive* primitive = ecs_get(world, type, EcsPrimitive)) {
        AppendPrimitive(out, world, primitive->kind, pointer, component_name);
        return true;
    }

    if (const EcsEnum* enumeration = ecs_get(world, type, EcsEnum)) {
        return AppendValue(out, world, enumeration->underlying_type, pointer, component_name);
    }

    if (const EcsStruct* structure = ecs_get(world, type, EcsStruct)) {
        const int member_count = ecs_vec_count(&structure->members);
        const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
        out += '{';
        for (int i = 0; i < member_count; ++i) {
            const ecs_member_t& member = members[i];
            if (i > 0) {
                out += ", ";
            }
            AppendEscaped(out, member.name);
            out += ": ";

            const char* member_pointer = static_cast<const char*>(pointer) + member.offset;
            bool supported = true;
            if (member.count > 1) {
                const ecs_type_info_t* element_info = ecs_get_type_info(world, member.type);
                out += '[';
                for (int element = 0; element < member.count && supported; ++element) {
                    if (element > 0) {
                        out += ", ";
                    }
                    supported = AppendValue(out, world, member.type, member_pointer + element * element_info->size,
                                            component_name);
                }
                out += ']';
            } else {
                supported = AppendValue(out, world, member.type, member_pointer, component_name);
            }
            if (!supported) {
                const std::string message = "DumpWorldStateToJson: member \"" + std::string(member.name) +
                                            "\" of component " + component_name +
                                            " has a type without registered members";
                FatalError(message.c_str());
            }
        }
        out += '}';
        return true;
    }

    if (ecs_has(world, type, EcsType)) {
        // Reflection exists, but of a kind the dump cannot write (array type, vector, opaque).
        const std::string message =
            "DumpWorldStateToJson: component " + component_name + " has a member type the dump does not support yet";
        FatalError(message.c_str());
    }
    return false;
}

// Definitions are part of the program, not of the game state: components (and their members),
// systems, observers, queries, modules and everything flecs creates for itself.
bool IsDefinition(const ecs_world_t* world, ecs_entity_t entity) {
    if (ecs_has_pair(world, entity, ecs_id(EcsPoly), EcsWildcard)) {
        return true;  // system, observer or query
    }
    for (ecs_entity_t current = entity; current != 0; current = ecs_get_parent(world, current)) {
        if (current == EcsFlecs || ecs_has_id(world, current, EcsModule) ||
            ecs_has(world, current, EcsComponent)) {
            return true;
        }
    }
    return false;
}

// True for entities flecs creates for itself (everything inside its own "flecs" scope).
bool IsFlecsInternal(const ecs_world_t* world, ecs_entity_t entity) {
    for (ecs_entity_t current = entity; current != 0; current = ecs_get_parent(world, current)) {
        if (current == EcsFlecs) {
            return true;
        }
    }
    return false;
}

void AddUnreflected(std::vector<std::string>& unreflected, const std::string& name) {
    for (const std::string& existing : unreflected) {
        if (existing == name) {
            return;
        }
    }
    unreflected.push_back(name);
}

// Writes `"name": value` for one component of an entity.
void AppendComponent(std::string& out, const ecs_world_t* world, ecs_entity_t entity, ecs_id_t id,
                     std::vector<std::string>& unreflected) {
    const std::string name = GetIdText(world, id);
    AppendEscaped(out, name.c_str());
    out += ": ";

    const ecs_entity_t type = ecs_get_typeid(world, id);
    const void* value = type != 0 ? ecs_get_id(world, entity, id) : nullptr;
    if (value == nullptr) {
        out += "true";  // a tag or a pair without data
        return;
    }
    if (!AppendValue(out, world, type, value, name)) {
        const ecs_type_info_t* info = ecs_get_type_info(world, type);
        out += "{\"unreflected_bytes\": " + std::to_string(info != nullptr ? info->size : 0) + "}";
        AddUnreflected(unreflected, name);
    }
}

} // namespace

std::string DumpWorldStateToJson(const flecs::world& cpp_world) {
    const ecs_world_t* world = cpp_world.c_ptr();
    std::vector<std::string> unreflected;
    std::string entities_text;
    std::string singletons_text;
    int entity_count = 0;
    int singleton_count = 0;

    const ecs_entities_t all = ecs_get_entities(world);
    for (int index = 0; index < all.alive_count; ++index) {
        const ecs_entity_t entity = all.ids[index];

        if (IsDefinition(world, entity)) {
            // A singleton is a component stored on its own component entity.
            if (ecs_has(world, entity, EcsComponent) && ecs_has_id(world, entity, entity) &&
                !IsFlecsInternal(world, entity)) {
                singletons_text += singleton_count > 0 ? ",\n    " : "\n    ";
                AppendComponent(singletons_text, world, entity, entity, unreflected);
                ++singleton_count;
            }
            continue;
        }

        entities_text += entity_count > 0 ? ",\n    {" : "\n    {";
        // The low 32 bits of an entity id are its index, the high 32 bits its generation:
        // how many times that index has been reused after a deletion.
        entities_text += "\n      \"id\": " + std::to_string(static_cast<std::uint32_t>(entity));
        entities_text += ",\n      \"generation\": " + std::to_string(static_cast<std::uint32_t>(entity >> 32));
        if (const char* name = ecs_get_name(world, entity)) {
            entities_text += ",\n      \"name\": ";
            AppendEscaped(entities_text, name);
        }
        entities_text += ",\n      \"components\": {";

        int component_count = 0;
        const ecs_type_t* type = ecs_get_type(world, entity);
        for (int i = 0; type != nullptr && i < type->count; ++i) {
            const ecs_id_t id = type->array[i];
            // The name is already written above.
            if (ecs_id_is_pair(id) && ECS_PAIR_FIRST(id) == static_cast<std::uint32_t>(ecs_id(EcsIdentifier))) {
                continue;
            }
            entities_text += component_count > 0 ? ",\n        " : "\n        ";
            AppendComponent(entities_text, world, entity, id, unreflected);
            ++component_count;
        }
        entities_text += component_count > 0 ? "\n      }" : "}";
        entities_text += "\n    }";
        ++entity_count;
    }

    std::string out = "{\n  \"entity_count\": " + std::to_string(entity_count) + ",\n  \"entities\": [";
    out += entities_text;
    out += entity_count > 0 ? "\n  ],\n" : "],\n";
    out += "  \"singletons\": {";
    out += singletons_text;
    out += singleton_count > 0 ? "\n  },\n" : "},\n";
    out += "  \"unreflected_components\": [";
    for (size_t i = 0; i < unreflected.size(); ++i) {
        out += i > 0 ? ", " : "";
        AppendEscaped(out, unreflected[i].c_str());
    }
    out += "]\n}\n";
    return out;
}

bool SaveWorldStateToJson(const flecs::world& world, const char* path) {
    const std::string json = DumpWorldStateToJson(world);
    std::FILE* file = nullptr;
    if (fopen_s(&file, path, "wb") != 0 || file == nullptr) {
        return false;
    }
    const size_t written = std::fwrite(json.data(), 1, json.size(), file);
    const bool closed = std::fclose(file) == 0;
    return written == json.size() && closed;
}

namespace {

// A JSON value as the dump writes it; numbers are kept as their text, read exactly by the member's type.
struct JsonValue {
    enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
    bool boolean = false;
    std::string text;  // number or string
    std::vector<JsonValue> items;
    std::vector<std::pair<std::string, JsonValue>> members;

    const JsonValue* Find(const char* key) const {
        for (const auto& member : members) {
            if (member.first == key) {
                return &member.second;
            }
        }
        return nullptr;
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : text_(text) {}

    bool Read(JsonValue& value, std::string& error) {
        if (!Value(value) || (SkipSpace(), at_ != text_.size())) {
            error = "the JSON does not read at byte " + std::to_string(at_);
            return false;
        }
        return true;
    }

private:
    void SkipSpace() {
        while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\n' || text_[at_] == '\r' || text_[at_] == '\t')) {
            ++at_;
        }
    }

    bool String(std::string& out) {
        if (at_ >= text_.size() || text_[at_] != '"') {
            return false;
        }
        ++at_;
        out.clear();
        while (at_ < text_.size() && text_[at_] != '"') {
            char c = text_[at_++];
            if (c == '\\') {
                if (at_ >= text_.size()) {
                    return false;
                }
                const char e = text_[at_++];
                c = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : e;
                if (e == 'u') {
                    if (at_ + 4 > text_.size()) {
                        return false;
                    }
                    const unsigned long code = std::strtoul(text_.substr(at_, 4).c_str(), nullptr, 16);
                    at_ += 4;
                    if (code >= 0x80) {
                        return false;  // the dump writes only control characters this way
                    }
                    c = static_cast<char>(code);
                }
            }
            out += c;
        }
        if (at_ >= text_.size()) {
            return false;
        }
        ++at_;
        return true;
    }

    bool Value(JsonValue& value) {
        SkipSpace();
        if (at_ >= text_.size()) {
            return false;
        }
        const char c = text_[at_];
        if (c == '{') {
            value.kind = JsonValue::Kind::Object;
            ++at_;
            SkipSpace();
            if (at_ < text_.size() && text_[at_] == '}') {
                ++at_;
                return true;
            }
            for (;;) {
                SkipSpace();
                std::pair<std::string, JsonValue> member;
                if (!String(member.first)) {
                    return false;
                }
                SkipSpace();
                if (at_ >= text_.size() || text_[at_] != ':') {
                    return false;
                }
                ++at_;
                if (!Value(member.second)) {
                    return false;
                }
                value.members.push_back(std::move(member));
                SkipSpace();
                if (at_ < text_.size() && text_[at_] == ',') {
                    ++at_;
                    continue;
                }
                if (at_ < text_.size() && text_[at_] == '}') {
                    ++at_;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            value.kind = JsonValue::Kind::Array;
            ++at_;
            SkipSpace();
            if (at_ < text_.size() && text_[at_] == ']') {
                ++at_;
                return true;
            }
            for (;;) {
                JsonValue item;
                if (!Value(item)) {
                    return false;
                }
                value.items.push_back(std::move(item));
                SkipSpace();
                if (at_ < text_.size() && text_[at_] == ',') {
                    ++at_;
                    continue;
                }
                if (at_ < text_.size() && text_[at_] == ']') {
                    ++at_;
                    return true;
                }
                return false;
            }
        }
        if (c == '"') {
            value.kind = JsonValue::Kind::String;
            return String(value.text);
        }
        if (text_.compare(at_, 4, "true") == 0 || text_.compare(at_, 5, "false") == 0) {
            value.kind = JsonValue::Kind::Bool;
            value.boolean = text_[at_] == 't';
            at_ += value.boolean ? 4 : 5;
            return true;
        }
        if (text_.compare(at_, 4, "null") == 0) {
            at_ += 4;
            return true;
        }
        const size_t start = at_;
        while (at_ < text_.size() && (std::isdigit(static_cast<unsigned char>(text_[at_])) != 0 || text_[at_] == '-' || text_[at_] == '+' ||
                                      text_[at_] == '.' || text_[at_] == 'e' || text_[at_] == 'E' || std::isalpha(static_cast<unsigned char>(text_[at_])) != 0)) {
            ++at_;  // letters for nan and inf, as %g writes them
        }
        if (at_ == start) {
            return false;
        }
        value.kind = JsonValue::Kind::Number;
        value.text = text_.substr(start, at_ - start);
        return true;
    }

    const std::string& text_;
    size_t at_ = 0;
};

template <typename T>
bool ReadNumberText(const std::string& text, T& value) {
    if constexpr (std::is_floating_point_v<T>) {
        if (text == "nan" || text == "-nan" || text == "inf" || text == "-inf") {
            value = text == "inf" ? std::numeric_limits<T>::infinity() : text == "-inf" ? -std::numeric_limits<T>::infinity()
                                                                                         : std::numeric_limits<T>::quiet_NaN();
            return true;
        }
    }
    const std::from_chars_result parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}

template <typename T>
bool WriteNumber(const JsonValue& value, void* pointer) {
    T number{};
    if (value.kind != JsonValue::Kind::Number || !ReadNumberText(value.text, number)) {
        return false;
    }
    std::memcpy(pointer, &number, sizeof(T));
    return true;
}

bool ReadPrimitive(ecs_primitive_kind_t kind, const JsonValue& value, void* pointer) {
    switch (kind) {
    case EcsBool:
        if (value.kind != JsonValue::Kind::Bool) {
            return false;
        }
        *static_cast<bool*>(pointer) = value.boolean;
        return true;
    case EcsChar:
    case EcsI8:
        return WriteNumber<std::int8_t>(value, pointer);
    case EcsByte:
    case EcsU8:
        return WriteNumber<std::uint8_t>(value, pointer);
    case EcsU16:
        return WriteNumber<std::uint16_t>(value, pointer);
    case EcsU32:
        return WriteNumber<std::uint32_t>(value, pointer);
    case EcsU64:
    case EcsUPtr:
    case EcsEntity:
    case EcsId:
        return WriteNumber<std::uint64_t>(value, pointer);
    case EcsI16:
        return WriteNumber<std::int16_t>(value, pointer);
    case EcsI32:
        return WriteNumber<std::int32_t>(value, pointer);
    case EcsI64:
    case EcsIPtr:
        return WriteNumber<std::int64_t>(value, pointer);
    case EcsF32:
        return WriteNumber<float>(value, pointer);
    case EcsF64:
        return WriteNumber<double>(value, pointer);
    case EcsString:
        break;
    }
    return false;
}

// The reverse of AppendValue.
bool ReadValue(const ecs_world_t* world, ecs_entity_t type, const JsonValue& value, void* pointer, std::string& where) {
    if (const EcsPrimitive* primitive = ecs_get(world, type, EcsPrimitive)) {
        return ReadPrimitive(primitive->kind, value, pointer);
    }
    if (const EcsEnum* enumeration = ecs_get(world, type, EcsEnum)) {
        return ReadValue(world, enumeration->underlying_type, value, pointer, where);
    }
    const EcsStruct* structure = ecs_get(world, type, EcsStruct);
    if (structure == nullptr || value.kind != JsonValue::Kind::Object) {
        return false;
    }
    const int member_count = ecs_vec_count(&structure->members);
    const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
    for (int i = 0; i < member_count; ++i) {
        const ecs_member_t& member = members[i];
        const JsonValue* found = value.Find(member.name);
        if (found == nullptr) {
            where += std::string(".") + member.name + " (missing)";
            return false;
        }
        char* member_pointer = static_cast<char*>(pointer) + member.offset;
        if (member.count > 1) {
            const ecs_type_info_t* element_info = ecs_get_type_info(world, member.type);
            if (found->kind != JsonValue::Kind::Array || found->items.size() != static_cast<size_t>(member.count)) {
                where += std::string(".") + member.name;
                return false;
            }
            for (int element = 0; element < member.count; ++element) {
                if (!ReadValue(world, member.type, found->items[static_cast<size_t>(element)], member_pointer + element * element_info->size, where)) {
                    where += std::string(".") + member.name;
                    return false;
                }
            }
        } else if (!ReadValue(world, member.type, *found, member_pointer, where)) {
            where += std::string(".") + member.name;
            return false;
        }
    }
    return true;
}

// The text of a pair "(First,Second)" split; false when it is no pair.
bool SplitPairText(const std::string& text, std::string& first, std::string& second) {
    if (text.size() < 5 || text.front() != '(' || text.back() != ')') {
        return false;
    }
    const size_t comma = text.find(',');
    if (comma == std::string::npos) {
        return false;
    }
    first = text.substr(1, comma - 1);
    second = text.substr(comma + 1, text.size() - comma - 2);
    return true;
}

ecs_entity_t LookupPath(const ecs_world_t* world, const std::string& path) {
    return ecs_lookup_path_w_sep(world, 0, path.c_str(), ".", nullptr, false);
}

} // namespace

bool LoadWorldStateFromJson(flecs::world& cpp_world, const std::string& json, std::string& error) {
    ecs_world_t* world = cpp_world.c_ptr();
    JsonValue root;
    JsonReader reader(json);
    if (!reader.Read(root, error)) {
        return false;
    }
    const JsonValue* entities = root.Find("entities");
    const JsonValue* singletons = root.Find("singletons");
    if (root.kind != JsonValue::Kind::Object || entities == nullptr || entities->kind != JsonValue::Kind::Array || singletons == nullptr) {
        error = "not a state dump (no \"entities\" and \"singletons\")";
        return false;
    }

    // What the dump holds of each entity.
    struct Saved {
        ecs_entity_t id = 0;
        std::string name;
        std::string parent_text;  // of its (ChildOf,...) pair
        const JsonValue* components = nullptr;
        std::string path;  // as flecs writes it, once known
    };
    std::vector<Saved> saved;
    for (const JsonValue& item : entities->items) {
        const JsonValue* id = item.Find("id");
        const JsonValue* generation = item.Find("generation");
        std::uint32_t index = 0;
        std::uint32_t gen = 0;
        if (id == nullptr || generation == nullptr || !ReadNumberText(id->text, index) || !ReadNumberText(generation->text, gen)) {
            error = "an entity without a number id and generation";
            return false;
        }
        Saved one;
        one.id = static_cast<ecs_entity_t>(index) | (static_cast<ecs_entity_t>(gen) << 32);
        if (const JsonValue* name = item.Find("name")) {
            one.name = name->text;
        }
        one.components = item.Find("components");
        if (one.components != nullptr) {
            for (const auto& component : one.components->members) {
                std::string first;
                std::string second;
                if (SplitPairText(component.first, first, second) && first == "ChildOf") {
                    one.parent_text = second;
                }
            }
        }
        saved.push_back(std::move(one));
    }

    // Away with the game state there is.
    std::vector<ecs_entity_t> doomed;
    const ecs_entities_t all = ecs_get_entities(world);
    for (int index = 0; index < all.alive_count; ++index) {
        if (!IsDefinition(world, all.ids[index])) {
            doomed.push_back(all.ids[index]);
        }
    }
    for (const ecs_entity_t entity : doomed) {
        if (ecs_is_alive(world, entity)) {
            ecs_delete(world, entity);
        }
    }

    for (const Saved& one : saved) {
        if (ecs_is_alive(world, one.id) || (ecs_exists(world, one.id) && ecs_get_alive(world, one.id) != 0)) {
            error = "entity " + std::to_string(static_cast<std::uint32_t>(one.id)) + " is a definition of this program (another version?)";
            return false;
        }
        ecs_make_alive(world, one.id);
    }

    // Paths as flecs writes them ("parent.child", "#index" without a name), to find each pair's target.
    std::map<std::string, ecs_entity_t> by_path;
    for (bool progress = true; progress;) {
        progress = false;
        for (Saved& one : saved) {
            if (!one.path.empty()) {
                continue;
            }
            const std::string own = one.name.empty() ? "#" + std::to_string(static_cast<std::uint32_t>(one.id)) : one.name;
            if (one.parent_text.empty()) {
                one.path = own;
            } else if (by_path.count(one.parent_text) != 0) {
                one.path = one.parent_text + "." + own;
            } else {
                continue;
            }
            by_path[one.path] = one.id;
            progress = true;
        }
    }
    const auto resolve = [&](const std::string& text) -> ecs_entity_t {
        const auto found = by_path.find(text);
        if (found != by_path.end()) {
            return found->second;
        }
        return LookupPath(world, text);
    };

    // Parents first (names are unique within a parent), then names, then the rest.
    for (const Saved& one : saved) {
        if (!one.parent_text.empty()) {
            const ecs_entity_t parent = resolve(one.parent_text);
            if (parent == 0) {
                error = "entity " + std::to_string(static_cast<std::uint32_t>(one.id)) + ": no parent \"" + one.parent_text + "\"";
                return false;
            }
            ecs_add_pair(world, one.id, EcsChildOf, parent);
        }
    }
    for (const Saved& one : saved) {
        if (!one.name.empty()) {
            ecs_set_name(world, one.id, one.name.c_str());
        }
    }
    for (const Saved& one : saved) {
        if (one.components == nullptr) {
            continue;
        }
        for (const auto& [text, value] : one.components->members) {
            std::string first;
            std::string second;
            ecs_id_t id = 0;
            if (SplitPairText(text, first, second)) {
                if (first == "ChildOf") {
                    continue;
                }
                const ecs_entity_t relation = resolve(first);
                const ecs_entity_t target = resolve(second);
                if (relation == 0 || target == 0) {
                    error = "entity " + std::to_string(static_cast<std::uint32_t>(one.id)) + ": no pair " + text + " in this program";
                    return false;
                }
                id = ecs_pair(relation, target);
            } else {
                id = resolve(text);
            }
            if (id == 0) {
                error = "entity " + std::to_string(static_cast<std::uint32_t>(one.id)) + ": no component \"" + text + "\" in this program";
                return false;
            }
            const ecs_entity_t type = ecs_get_typeid(world, id);
            if (type == 0) {
                ecs_add_id(world, one.id, id);
                continue;
            }
            const ecs_type_info_t* info = ecs_get_type_info(world, type);
            void* data = ecs_ensure_id(world, one.id, id, static_cast<size_t>(info->size));
            std::string where;
            if (!ReadValue(world, type, value, data, where)) {
                error = "entity " + std::to_string(static_cast<std::uint32_t>(one.id)) + ": " + text + where + " does not read";
                return false;
            }
            ecs_modified_id(world, one.id, id);
        }
    }
    for (const auto& [text, value] : singletons->members) {
        const ecs_entity_t component = resolve(text);
        const ecs_type_info_t* info = component != 0 ? ecs_get_type_info(world, component) : nullptr;
        if (info == nullptr || info->size == 0) {
            error = "no singleton component \"" + text + "\" in this program";
            return false;
        }
        void* data = ecs_ensure_id(world, component, component, static_cast<size_t>(info->size));
        std::string where;
        if (!ReadValue(world, component, value, data, where)) {
            error = "singleton " + text + where + " does not read";
            return false;
        }
        ecs_modified_id(world, component, component);
    }
    return true;
}

bool LoadWorldStateFromJsonFile(flecs::world& world, const char* path, std::string& error) {
    std::string text;
    if (!ReadFileText(path, text)) {
        error = std::string("cannot open ") + path;
        return false;
    }
    if (!LoadWorldStateFromJson(world, text, error)) {
        error = std::string(path) + ": " + error;
        return false;
    }
    return true;
}

std::uint64_t HashWorldState(const flecs::world& world) {
    const std::string json = DumpWorldStateToJson(world);
    std::uint64_t hash = 14695981039346656037ull;
    for (const char c : json) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    return hash;
}

StateHashLog::~StateHashLog() {
    if (file_ != nullptr) {
        std::fclose(file_);
    }
}

bool StateHashLog::Open(const char* path, std::int64_t interval) {
    if (interval < 1) {
        FatalError("StateHashLog::Open: interval must be at least 1");
    }
    if (file_ != nullptr) {
        FatalError("StateHashLog::Open: the log is already open");
    }
    if (fopen_s(&file_, path, "wb") != 0 || file_ == nullptr) {
        file_ = nullptr;
        return false;
    }
    interval_ = interval;
    last_written_ = -1;
    failed_ = false;
    return true;
}

void StateHashLog::WriteLine(const flecs::world& world, std::int64_t ticks_completed) {
    if (std::fprintf(file_, "%lld %016llx\n", static_cast<long long>(ticks_completed),
                     static_cast<unsigned long long>(HashWorldState(world))) < 0) {
        failed_ = true;
    }
    last_written_ = ticks_completed;
}

void StateHashLog::AfterTick(const flecs::world& world, std::int64_t ticks_completed) {
    if (file_ != nullptr && ticks_completed % interval_ == 0) {
        WriteLine(world, ticks_completed);
    }
}

bool StateHashLog::Close(const flecs::world& world, std::int64_t ticks_completed) {
    if (file_ == nullptr) {
        return true;
    }
    if (last_written_ != ticks_completed) {
        WriteLine(world, ticks_completed);
    }
    if (std::fclose(file_) != 0) {
        failed_ = true;
    }
    file_ = nullptr;
    return !failed_;
}

} // namespace poligon
