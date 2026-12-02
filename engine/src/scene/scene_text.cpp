// Levels and prefabs: entities as text blocks, components as one line per member.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <sstream>

#include "poligon/assets/assets.h"
#include "scene_internal.h"

namespace poligon {

namespace {

std::string Trim(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r");
    if (first == std::string::npos) {
        return std::string();
    }
    const size_t last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

std::vector<std::string> SplitWords(const std::string& text) {
    std::vector<std::string> words;
    std::istringstream stream(text);
    std::string word;
    while (stream >> word) {
        words.push_back(word);
    }
    return words;
}

std::string LineError(int line, const std::string& message) {
    return "line " + std::to_string(line) + ": " + message;
}

// The first word of a line and the rest.
void SplitKey(const std::string& line, std::string& key, std::string& rest) {
    const size_t space = line.find_first_of(" \t");
    key = line.substr(0, space);
    rest = space == std::string::npos ? std::string() : Trim(line.substr(space + 1));
}

std::string ComponentName(const flecs::world& world, flecs::entity_t component) {
    const char* name = ecs_get_name(world.c_ptr(), component);
    return name != nullptr ? name : std::string();
}

template <typename T>
T ReadAs(const void* pointer) {
    T value;
    std::memcpy(&value, pointer, sizeof(T));
    return value;
}

template <typename T>
void WriteAs(void* pointer, T value) {
    std::memcpy(pointer, &value, sizeof(T));
}

std::string FormatFloating(double value, int digits) {
    // As short as reads back exactly; numbers that are none as printf has them.
    if (std::isfinite(value)) {
        char text[64];
        const std::to_chars_result result = digits <= 9 ? std::to_chars(text, text + sizeof(text), static_cast<float>(value)) : std::to_chars(text, text + sizeof(text), value);
        return std::string(text, result.ptr);
    }
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.*g", digits, value);
    return buffer;
}

// What a value's text needs to know beyond its type: the entity (for clip and joint names) and
// which component and top-level member it is in.
struct ValueContext {
    Scene* scene = nullptr;
    flecs::entity entity;
    flecs::entity_t component = 0;
    std::string member;
};

enum class NameKind { None, Clip, Joint };

NameKind GetNameKind(const ValueContext& context) {
    const flecs::world& world = context.scene->GetWorld();
    if (context.component == world.component<Animator>().id() && (context.member == "clip" || context.member == "fading_clip")) {
        return NameKind::Clip;
    }
    if (context.component == world.component<AttachToJoint>().id() && context.member == "joint") {
        return NameKind::Joint;
    }
    return NameKind::None;
}

const Skeleton* GetSkeleton(Scene& scene, flecs::entity entity) {
    const LoadedModel* model = entity ? scene.GetModel(entity) : nullptr;
    return model != nullptr ? &model->model.skeleton : nullptr;
}

const AnimationSet* GetAnimations(Scene& scene, flecs::entity entity) {
    const LoadedModel* model = entity ? scene.GetModel(entity) : nullptr;
    return model != nullptr ? model->animations.get() : nullptr;
}

bool FormatValue(const ValueContext& context, ecs_entity_t type, const void* pointer, std::vector<std::string>& words) {
    flecs::world& world = context.scene->GetWorld();
    const ecs_world_t* c_world = world.c_ptr();
    if (type == world.component<AssetRef>().id()) {
        const std::string name = context.scene->GetAssetName(ReadAs<AssetRef>(pointer));
        words.push_back(name.empty() ? (ReadAs<AssetRef>(pointer).id == 0 ? "-" : std::to_string(ReadAs<AssetRef>(pointer).id)) : name);
        return true;
    }
    if (type == world.component<EntityRef>().id()) {
        words.push_back(context.scene->GetEntityRefText(context.entity, ReadAs<EntityRef>(pointer)));
        return true;
    }
    if (const EcsPrimitive* primitive = ecs_get(c_world, type, EcsPrimitive)) {
        switch (primitive->kind) {
        case EcsBool:
            words.push_back(ReadAs<bool>(pointer) ? "1" : "0");
            return true;
        case EcsChar:
        case EcsI8:
            words.push_back(std::to_string(ReadAs<std::int8_t>(pointer)));
            return true;
        case EcsByte:
        case EcsU8:
            words.push_back(std::to_string(ReadAs<std::uint8_t>(pointer)));
            return true;
        case EcsI16:
            words.push_back(std::to_string(ReadAs<std::int16_t>(pointer)));
            return true;
        case EcsU16:
            words.push_back(std::to_string(ReadAs<std::uint16_t>(pointer)));
            return true;
        case EcsI32: {
            const int value = ReadAs<std::int32_t>(pointer);
            const NameKind kind = GetNameKind(context);
            if (kind != NameKind::None && value < 0) {
                words.push_back("-");
                return true;
            }
            if (kind == NameKind::Clip) {
                const AnimationSet* animations = GetAnimations(*context.scene, context.entity);
                if (animations != nullptr && value < animations->GetClipCount()) {
                    words.push_back(animations->GetClipName(value));
                    return true;
                }
            } else if (kind == NameKind::Joint) {
                const Skeleton* skeleton = GetSkeleton(*context.scene, context.entity.parent());
                if (skeleton != nullptr && static_cast<size_t>(value) < skeleton->joints.size()) {
                    words.push_back(skeleton->joints[static_cast<size_t>(value)].name);
                    return true;
                }
            }
            words.push_back(std::to_string(value));
            return true;
        }
        case EcsU32:
            words.push_back(std::to_string(ReadAs<std::uint32_t>(pointer)));
            return true;
        case EcsI64:
        case EcsIPtr:
            words.push_back(std::to_string(ReadAs<std::int64_t>(pointer)));
            return true;
        case EcsU64:
        case EcsUPtr:
            words.push_back(std::to_string(ReadAs<std::uint64_t>(pointer)));
            return true;
        case EcsF32:
            words.push_back(FormatFloating(ReadAs<float>(pointer), 9));
            return true;
        case EcsF64:
            words.push_back(FormatFloating(ReadAs<double>(pointer), 17));
            return true;
        default:
            return false;
        }
    }
    if (ecs_has(c_world, type, EcsEnum)) {
        char* text = ecs_ptr_to_str(c_world, type, pointer);
        if (text == nullptr) {
            return false;
        }
        words.push_back(text);
        ecs_os_free(text);
        return true;
    }
    if (const EcsStruct* structure = ecs_get(c_world, type, EcsStruct)) {
        const int count = ecs_vec_count(&structure->members);
        const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
        for (int i = 0; i < count; ++i) {
            const char* member_pointer = static_cast<const char*>(pointer) + members[i].offset;
            const ecs_type_info_t* info = ecs_get_type_info(c_world, members[i].type);
            for (int element = 0; element < std::max(1, members[i].count); ++element) {
                if (!FormatValue(context, members[i].type, member_pointer + element * info->size, words)) {
                    return false;
                }
            }
        }
        return true;
    }
    return false;
}

bool ParseInteger(const std::string& word, long long& value) {
    char* end = nullptr;
    value = std::strtoll(word.c_str(), &end, 10);
    return !word.empty() && *end == '\0';
}

bool ParseValue(const ValueContext& context, ecs_entity_t type, void* pointer, const std::vector<std::string>& words, size_t& index,
                std::string& error) {
    flecs::world& world = context.scene->GetWorld();
    ecs_world_t* c_world = world.c_ptr();
    if (index >= words.size()) {
        error = "too few values";
        return false;
    }
    const std::string& word = words[index];
    if (type == world.component<AssetRef>().id()) {
        WriteAs(pointer, word == "-" ? AssetRef{} : context.scene->GetAssetRef(word));
        ++index;
        return true;
    }
    if (type == world.component<EntityRef>().id()) {
        EntityRef ref;
        if (!context.scene->ReadEntityRef(context.entity, word, ref, error)) {
            return false;
        }
        WriteAs(pointer, ref);
        ++index;
        return true;
    }
    if (const EcsPrimitive* primitive = ecs_get(c_world, type, EcsPrimitive)) {
        long long integer = 0;
        switch (primitive->kind) {
        case EcsBool:
            if (word != "0" && word != "1" && word != "true" && word != "false") {
                error = "\"" + word + "\" is not 0 or 1";
                return false;
            }
            WriteAs(pointer, word == "1" || word == "true");
            ++index;
            return true;
        case EcsF32:
        case EcsF64: {
            char* end = nullptr;
            const double value = std::strtod(word.c_str(), &end);
            if (word.empty() || *end != '\0' || !std::isfinite(value)) {
                error = "\"" + word + "\" is not a number";
                return false;
            }
            if (primitive->kind == EcsF32) {
                WriteAs(pointer, std::strtof(word.c_str(), nullptr));
            } else {
                WriteAs(pointer, value);
            }
            ++index;
            return true;
        }
        case EcsI32: {
            const NameKind kind = GetNameKind(context);
            if (kind != NameKind::None && word == "-") {
                WriteAs(pointer, static_cast<std::int32_t>(-1));
                ++index;
                return true;
            }
            if (kind != NameKind::None && !ParseInteger(word, integer)) {
                int found = -1;
                if (kind == NameKind::Clip) {
                    const AnimationSet* animations = GetAnimations(*context.scene, context.entity);
                    if (animations == nullptr) {
                        error = "clip \"" + word + "\": the entity's model has no clips (or is not loaded)";
                        return false;
                    }
                    found = animations->FindClip(word.c_str());
                } else {
                    const Skeleton* skeleton = GetSkeleton(*context.scene, context.entity.parent());
                    if (skeleton == nullptr) {
                        error = "joint \"" + word + "\": the parent has no model (or it is not loaded)";
                        return false;
                    }
                    found = skeleton->FindJoint(word.c_str());
                }
                if (found < 0) {
                    error = std::string(kind == NameKind::Clip ? "no clip" : "no joint") + " named \"" + word + "\"";
                    return false;
                }
                WriteAs(pointer, static_cast<std::int32_t>(found));
                ++index;
                return true;
            }
            [[fallthrough]];
        }
        default:
            if (!ParseInteger(word, integer)) {
                error = "\"" + word + "\" is not a whole number";
                return false;
            }
            switch (primitive->kind) {
            case EcsChar:
            case EcsI8:
                WriteAs(pointer, static_cast<std::int8_t>(integer));
                break;
            case EcsByte:
            case EcsU8:
                WriteAs(pointer, static_cast<std::uint8_t>(integer));
                break;
            case EcsI16:
                WriteAs(pointer, static_cast<std::int16_t>(integer));
                break;
            case EcsU16:
                WriteAs(pointer, static_cast<std::uint16_t>(integer));
                break;
            case EcsI32:
                WriteAs(pointer, static_cast<std::int32_t>(integer));
                break;
            case EcsU32:
                WriteAs(pointer, static_cast<std::uint32_t>(integer));
                break;
            case EcsI64:
            case EcsIPtr:
                WriteAs(pointer, static_cast<std::int64_t>(integer));
                break;
            case EcsU64:
            case EcsUPtr:
                WriteAs(pointer, std::strtoull(word.c_str(), nullptr, 10));
                break;
            default:
                error = "a member type levels cannot hold";
                return false;
            }
            ++index;
            return true;
        }
    }
    if (ecs_has(c_world, type, EcsEnum)) {
        ecs_meta_cursor_t cursor = ecs_meta_cursor(c_world, type, pointer);
        if (ecs_lookup_child(c_world, type, word.c_str()) == 0 || ecs_meta_set_string(&cursor, word.c_str()) != 0) {
            error = "\"" + word + "\" is not a value of " + ComponentName(world, type);
            return false;
        }
        ++index;
        return true;
    }
    if (const EcsStruct* structure = ecs_get(c_world, type, EcsStruct)) {
        const int count = ecs_vec_count(&structure->members);
        const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
        for (int i = 0; i < count; ++i) {
            char* member_pointer = static_cast<char*>(pointer) + members[i].offset;
            const ecs_type_info_t* info = ecs_get_type_info(c_world, members[i].type);
            for (int element = 0; element < std::max(1, members[i].count); ++element) {
                if (!ParseValue(context, members[i].type, member_pointer + element * info->size, words, index, error)) {
                    return false;
                }
            }
        }
        return true;
    }
    error = "a member type levels cannot hold";
    return false;
}

// The member at `path` ("position" or "position.x") inside a struct type.
bool FindMember(const ecs_world_t* world, ecs_entity_t type, const std::string& path, size_t& offset, ecs_entity_t& member_type,
                std::string& top) {
    offset = 0;
    member_type = type;
    std::string rest = path;
    top.clear();
    while (!rest.empty()) {
        const size_t dot = rest.find('.');
        const std::string name = rest.substr(0, dot);
        rest = dot == std::string::npos ? std::string() : rest.substr(dot + 1);
        const EcsStruct* structure = ecs_get(world, member_type, EcsStruct);
        if (structure == nullptr) {
            return false;
        }
        const int count = ecs_vec_count(&structure->members);
        const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
        bool found = false;
        for (int i = 0; i < count && !found; ++i) {
            if (name == members[i].name && members[i].count <= 1) {
                offset += static_cast<size_t>(members[i].offset);
                member_type = members[i].type;
                found = true;
            }
        }
        if (!found) {
            return false;
        }
        if (top.empty()) {
            top = name;
        }
    }
    return !top.empty();
}

// A component's value made by its constructor, kept while needed.
class ComponentValue {
public:
    ComponentValue(const ecs_world_t* world, ecs_entity_t component) : info_(ecs_get_type_info(world, component)) {
        if (info_ != nullptr && info_->size > 0) {
            bytes_.resize(static_cast<size_t>(info_->size) + 16);
            data_ = bytes_.data() + (16 - reinterpret_cast<std::uintptr_t>(bytes_.data()) % 16) % 16;
            if (info_->hooks.ctor != nullptr) {
                info_->hooks.ctor(data_, 1, info_);
            }
        }
    }
    ~ComponentValue() {
        if (data_ != nullptr && info_->hooks.dtor != nullptr) {
            info_->hooks.dtor(data_, 1, info_);
        }
    }
    ComponentValue(const ComponentValue&) = delete;
    ComponentValue& operator=(const ComponentValue&) = delete;
    void* Get() const { return data_; }

private:
    const ecs_type_info_t* info_;
    std::vector<unsigned char> bytes_;
    void* data_ = nullptr;
};

flecs::entity_t FindComponent(const Scene& scene, const std::string& name) {
    for (const flecs::entity_t component : scene.GetComponents()) {
        if (ComponentName(scene.GetWorld(), component) == name) {
            return component;
        }
    }
    return 0;
}

// "Component.member VALUE" or "Component" applied to a value of the component.
bool ApplyMemberText(Scene& scene, flecs::entity entity, flecs::entity_t component, void* data, const std::string& member_path,
                     const std::string& value, std::string& error) {
    size_t offset = 0;
    ecs_entity_t member_type = 0;
    ValueContext context{&scene, entity, component, ""};
    if (!FindMember(scene.GetWorld().c_ptr(), component, member_path, offset, member_type, context.member)) {
        error = ComponentName(scene.GetWorld(), component) + " has no member \"" + member_path + "\"";
        return false;
    }
    const std::vector<std::string> words = SplitWords(value);
    size_t index = 0;
    if (!ParseValue(context, member_type, static_cast<char*>(data) + offset, words, index, error)) {
        return false;
    }
    if (index != words.size()) {
        error = "too many values";
        return false;
    }
    return true;
}

// Reads the blocks of `lines`; other lines go to `rest`, or are errors without it.
bool ParseBlocks(const std::vector<std::pair<int, std::string>>& lines, std::vector<EntityBlock>& blocks,
                 std::vector<std::pair<int, std::string>>* rest, std::string& error) {
    std::vector<EntityBlock*> open;
    for (const auto& [number, raw] : lines) {
        const std::string line = Trim(raw);
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::string key;
        std::string value;
        SplitKey(line, key, value);
        if (key == "child" && !open.empty()) {
            if (value.empty()) {
                error = LineError(number, "child needs a name");
                return false;
            }
            EntityBlock block;
            block.line = number;
            block.name = value;
            open.back()->changed_children.push_back(std::move(block));
            open.push_back(&open.back()->changed_children.back());
        } else if (key == "entity") {
            EntityBlock block;
            block.line = number;
            block.name = value;
            if (open.empty()) {
                blocks.push_back(std::move(block));
                open.push_back(&blocks.back());
            } else {
                open.back()->children.push_back(std::move(block));
                open.push_back(&open.back()->children.back());
            }
        } else if (open.empty()) {
            if (rest == nullptr) {
                error = LineError(number, "expected \"entity\", found \"" + key + "\"");
                return false;
            }
            rest->push_back({number, raw});
        } else if (key == "end") {
            open.pop_back();
        } else if (key == "prefab") {
            if (value.empty()) {
                error = LineError(number, "prefab needs a name");
                return false;
            }
            open.back()->prefab = value;
        } else if (key == "without_child" || key == "without_component") {
            if (value.empty()) {
                error = LineError(number, key + " needs a name");
                return false;
            }
            (key == "without_child" ? open.back()->without_children : open.back()->without_components).push_back(value);
        } else {
            open.back()->lines.push_back({number, line});
        }
    }
    if (!open.empty()) {
        error = LineError(open.back()->line, "the entity block has no \"end\"");
        return false;
    }
    return true;
}

std::vector<std::pair<int, std::string>> NumberLines(const std::string& text) {
    std::vector<std::pair<int, std::string>> lines;
    std::istringstream stream(text);
    std::string line;
    int number = 0;
    while (std::getline(stream, line)) {
        lines.push_back({++number, line});
    }
    return lines;
}

// Lines whose value needs the entity's models (clips, joints), or all entities (references); applied after
// the models load.
struct DeferredLine {
    flecs::entity entity;
    int line = 0;
    std::string text;
    bool of_prefab = false;  // what it gives belongs to what the prefab gave
};

bool NeedsModels(const std::string& line) {
    return line.rfind("Animator.clip", 0) == 0 || line.rfind("Animator.fading_clip", 0) == 0 || line.rfind("AttachToJoint.joint", 0) == 0;
}

} // namespace

void SplitEntityBlocks(const std::string& text, std::string& rest, std::vector<std::pair<int, std::string>>& blocks) {
    rest.clear();
    int depth = 0;
    for (const auto& [number, raw] : NumberLines(text)) {
        std::string key;
        std::string value;
        SplitKey(Trim(raw), key, value);
        if (key == "entity" || (key == "child" && depth > 0)) {
            ++depth;
        }
        if (depth > 0) {
            blocks.push_back({number, raw});
            rest += '\n';
        } else {
            rest += raw + '\n';
        }
        if (key == "end" && depth > 0) {
            --depth;
        }
    }
}

// One line of a block on an entity: "Component" or "Component.member VALUE".
static bool ApplyLine(Scene& scene, flecs::entity entity, int number, const std::string& line, std::string& error) {
    std::string key;
    std::string value;
    SplitKey(line, key, value);
    const size_t dot = key.find('.');
    const std::string component_name = key.substr(0, dot);
    const flecs::entity_t component = FindComponent(scene, component_name);
    if (component == 0) {
        error = LineError(number, "no component named \"" + component_name + "\"");
        return false;
    }
    if (dot == std::string::npos) {
        if (!value.empty()) {
            error = LineError(number, "a component alone takes no value");
            return false;
        }
        entity.add(component);
        return true;
    }
    if (!scene.SetMemberFromText(entity, key, value, error)) {
        error = LineError(number, error);
        return false;
    }
    return true;
}

bool Scene::SetMemberFromText(flecs::entity entity, const std::string& member_path, const std::string& value, std::string& error) {
    const size_t dot = member_path.find('.');
    const flecs::entity_t component = FindComponent(*this, member_path.substr(0, dot));
    if (component == 0 || dot == std::string::npos) {
        error = "no component member \"" + member_path + "\"";
        return false;
    }
    const ecs_type_info_t* info = ecs_get_type_info(world_.c_ptr(), component);
    if (info == nullptr || info->size == 0) {
        error = member_path.substr(0, dot) + " has no members";
        return false;
    }
    // Into a copy first, so that a wrong value changes nothing.
    ComponentValue copy(world_.c_ptr(), component);
    if (entity.has(component)) {
        std::memcpy(copy.Get(), entity.get(component), static_cast<size_t>(info->size));
    }
    if (!ApplyMemberText(*this, entity, component, copy.Get(), member_path.substr(dot + 1), value, error)) {
        return false;
    }
    void* data = ecs_ensure_id(world_.c_ptr(), entity.id(), component, static_cast<size_t>(info->size));
    std::memcpy(data, copy.Get(), static_cast<size_t>(info->size));
    ecs_modified_id(world_.c_ptr(), entity.id(), component);
    return true;
}

std::vector<std::string> Scene::GetComponentLines(flecs::entity entity, flecs::entity_t component, bool only_changed) const {
    std::vector<std::string> lines;
    if (!entity.has(component)) {
        return lines;
    }
    Scene& self = const_cast<Scene&>(*this);
    const std::string name = ComponentName(world_, component);
    const ecs_world_t* c_world = world_.c_ptr();
    const ecs_type_info_t* info = ecs_get_type_info(c_world, component);
    const EcsStruct* structure = ecs_get(c_world, component, EcsStruct);
    if (info == nullptr || info->size == 0 || structure == nullptr) {
        lines.push_back(name);
        return lines;
    }
    // The base: the component's defaults, or what its prefab gave it.
    ComponentValue base(c_world, component);
    const auto recorded = impl_->bases.find(entity.id());
    const PrefabBase* prefab_base = recorded != impl_->bases.end() ? recorded->second.get() : nullptr;
    const bool in_base = component == world_.component<Transform>().id() || (prefab_base != nullptr && prefab_base->components.count(name) != 0);
    const void* data = entity.get(component);
    const int count = ecs_vec_count(&structure->members);
    const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
    for (int i = 0; i < count; ++i) {
        ValueContext context{&self, entity, component, members[i].name};
        const ecs_type_info_t* member_info = ecs_get_type_info(c_world, members[i].type);
        std::vector<std::string> now;
        std::vector<std::string> before;
        for (int element = 0; element < std::max(1, members[i].count); ++element) {
            const size_t offset = static_cast<size_t>(members[i].offset + element * member_info->size);
            FormatValue(context, members[i].type, static_cast<const char*>(data) + offset, now);
            FormatValue(context, members[i].type, static_cast<const char*>(base.Get()) + offset, before);
        }
        std::string line = name + "." + members[i].name;
        std::string text;
        for (const std::string& word : now) {
            text += (text.empty() ? "" : " ") + word;
        }
        const auto given = prefab_base != nullptr ? prefab_base->values.find(line) : std::map<std::string, std::string>::const_iterator();
        const bool is_given = prefab_base != nullptr && given != prefab_base->values.end();
        if (only_changed && (is_given ? given->second == text : now == before)) {
            continue;
        }
        lines.push_back(text.empty() ? line : line + " " + text);
    }
    if (lines.empty() && !in_base) {
        lines.push_back(name);
    }
    return lines;
}

std::vector<std::string> Scene::GetDefaultLines(flecs::entity_t component) const {
    std::vector<std::string> lines;
    Scene& self = const_cast<Scene&>(*this);
    const std::string name = ComponentName(world_, component);
    const ecs_world_t* c_world = world_.c_ptr();
    const EcsStruct* structure = ecs_get(c_world, component, EcsStruct);
    if (structure == nullptr) {
        return lines;
    }
    ComponentValue value(c_world, component);
    const int count = ecs_vec_count(&structure->members);
    const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
    for (int i = 0; i < count; ++i) {
        ValueContext context{&self, flecs::entity(), component, members[i].name};
        const ecs_type_info_t* member_info = ecs_get_type_info(c_world, members[i].type);
        std::vector<std::string> words;
        for (int element = 0; element < std::max(1, members[i].count); ++element) {
            FormatValue(context, members[i].type,
                        static_cast<const char*>(value.Get()) + members[i].offset + element * member_info->size, words);
        }
        std::string line = name + "." + members[i].name;
        for (const std::string& word : words) {
            line += " " + word;
        }
        lines.push_back(line);
    }
    return lines;
}

// Where an entity stands and how it is turned is the level's, not the prefab's.
static bool IsPlace(const std::string& line) {
    const std::string key = line.substr(0, line.find(' '));
    return key == "Transform.position" || key == "Transform.rotation";
}

// A child's key when its prefab has just been applied (PrefabBase::key).
static std::string ChildName(const Scene& scene, flecs::entity parent, flecs::entity child) {
    const std::string name = child.name().c_str();
    if (!name.empty()) {
        return name;
    }
    int unnamed = 0;
    for (const flecs::entity sibling : scene.GetChildren(parent, true)) {
        if (sibling == child) {
            break;
        }
        unnamed += sibling.has<FromPrefab>() && sibling.name().length() == 0 ? 1 : 0;
    }
    return "#" + std::to_string(unnamed);
}

// What an entity's block holds between its first line and its end: what differs from the prefab's values
// (or the defaults), with `bases`; everything otherwise.
static void AppendInside(const Scene& scene, const PrefabBases* bases, flecs::entity entity, int depth, std::string& out);

static void AppendBlock(const Scene& scene, const PrefabBases* bases, flecs::entity entity, int depth, std::string& out) {
    const std::string indent(static_cast<size_t>(depth) * 4, ' ');
    const std::string name = entity.name().c_str();
    out += indent + (name.empty() ? "entity" : "entity " + name) + "\n";
    const std::string prefab = bases != nullptr && bases->count(entity.id()) != 0 ? scene.GetPrefab(entity) : std::string();
    if (!prefab.empty()) {
        out += indent + "    prefab " + prefab + "\n";
    }
    AppendInside(scene, bases, entity, depth, out);
    out += indent + "end\n";
}

static void AppendInside(const Scene& scene, const PrefabBases* bases, flecs::entity entity, int depth, std::string& out) {
    const std::string indent(static_cast<size_t>(depth) * 4, ' ');
    const PrefabBase* base = nullptr;
    if (bases != nullptr) {
        const auto found = bases->find(entity.id());
        base = found != bases->end() ? found->second.get() : nullptr;
    }
    std::set<std::string> has;
    for (const flecs::entity_t component : scene.GetComponents()) {
        if (entity.has(component)) {
            has.insert(ComponentName(scene.GetWorld(), component));
        }
        if (bases != nullptr) {
            for (const std::string& line : scene.GetComponentLines(entity, component, true)) {
                out += indent + "    " + line + "\n";
            }
            continue;
        }
        // Whole: all that is not the component's default.
        const std::vector<std::string> defaults = scene.GetDefaultLines(component);
        bool any = false;
        for (const std::string& line : scene.GetComponentLines(entity, component, false)) {
            if (std::find(defaults.begin(), defaults.end(), line) == defaults.end() && line.find('.') != std::string::npos) {
                out += indent + "    " + line + "\n";
                any = true;
            }
        }
        if (!any && entity.has(component) && component != scene.GetWorld().component<Transform>().id()) {
            out += indent + "    " + ComponentName(scene.GetWorld(), component) + "\n";
        }
    }
    if (base != nullptr) {
        for (const std::string& component : base->components) {
            if (has.count(component) == 0) {
                out += indent + "    without_component " + component + "\n";
            }
        }
    }
    const std::vector<flecs::entity> children = scene.GetChildren(entity, true);
    if (base != nullptr) {
        for (const std::string& name : base->children) {
            const auto child = std::find_if(children.begin(), children.end(), [&](flecs::entity one) {
                const auto given = bases->find(one.id());
                return given != bases->end() && given->second->key == name;
            });
            if (child == children.end()) {
                out += indent + "    without_child " + name + "\n";
                continue;
            }
            std::string inside;
            AppendInside(scene, bases, *child, depth + 1, inside);
            if (!inside.empty()) {
                out += indent + "    child " + name + "\n" + inside + indent + "    end\n";
            }
        }
    }
    for (const flecs::entity child : children) {
        const auto given = bases != nullptr ? bases->find(child.id()) : PrefabBases::const_iterator();
        if (bases == nullptr || given == bases->end() || given->second->key.empty()) {
            AppendBlock(scene, bases, child, depth + 1, out);
        }
    }
}

std::string Scene::SaveEntity(flecs::entity entity) const {
    if (entity.has<FromPrefab>()) {
        return SaveWholeEntity(entity);  // apart from its prefab it is nothing that could be made again
    }
    std::string out;
    AppendBlock(*this, &impl_->bases, entity, 0, out);
    return out;
}

std::string Scene::SaveWholeEntity(flecs::entity entity) const {
    std::string out;
    AppendBlock(*this, nullptr, entity, 0, out);
    return out;
}

flecs::entity Scene::GetPrefabRoot(flecs::entity entity) const {
    flecs::entity root = entity;
    while (root && root.has<FromPrefab>()) {
        root = root.parent();
    }
    return root && (root != entity || root.has<PrefabInstance>()) ? root : flecs::entity();
}

bool Scene::GetPrefabValue(flecs::entity entity, const std::string& member_path, std::string& value) const {
    const auto base = impl_->bases.find(entity.id());
    if (base == impl_->bases.end()) {
        return false;
    }
    const auto found = base->second->values.find(member_path);
    if (found == base->second->values.end()) {
        return false;
    }
    value = found->second;
    return true;
}

bool Scene::IsChangedFromPrefab(flecs::entity entity, const std::string& member_path) const {
    const size_t dot = member_path.find('.');
    const flecs::entity_t component = FindComponent(*this, member_path.substr(0, dot));
    if (component == 0 || impl_->bases.count(entity.id()) == 0) {
        return false;
    }
    for (const std::string& line : GetComponentLines(entity, component, true)) {
        if (line.substr(0, line.find(' ')) == member_path) {
            return true;
        }
    }
    return false;
}

std::vector<PrefabChange> Scene::GetPrefabChanges(flecs::entity entity) const {
    std::vector<PrefabChange> changes;
    const std::function<void(flecs::entity, bool)> add = [&](flecs::entity one, bool is_root) {
        const auto found = impl_->bases.find(one.id());
        if (found == impl_->bases.end()) {
            return;
        }
        const PrefabBase& base = *found->second;
        std::set<std::string> has;
        for (const flecs::entity_t component : GetComponents()) {
            if (one.has(component)) {
                has.insert(ComponentName(world_, component));
            }
            for (const std::string& line : GetComponentLines(one, component, true)) {
                if (!is_root || !IsPlace(line)) {
                    changes.push_back({one, line});
                }
            }
        }
        for (const std::string& component : base.components) {
            if (has.count(component) == 0) {
                changes.push_back({one, "without_component " + component});
            }
        }
        std::set<std::string> there;
        for (const flecs::entity child : GetChildren(one, true)) {
            const auto given = impl_->bases.find(child.id());
            if (given != impl_->bases.end() && !given->second->key.empty()) {
                there.insert(given->second->key);
                add(child, false);
            } else {
                changes.push_back({one, "entity " + std::string(child.name().c_str())});
            }
        }
        for (const std::string& child : base.children) {
            if (there.count(child) == 0) {
                changes.push_back({one, "without_child " + child});
            }
        }
    };
    add(entity, !entity.has<FromPrefab>());
    return changes;
}

void Scene::UnpackPrefab(flecs::entity entity) {
    const std::function<void(flecs::entity)> unpack = [&](flecs::entity one) {
        for (const flecs::entity child : GetChildren(one, true)) {
            if (child.has<FromPrefab>()) {
                unpack(child);
            }
        }
        one.remove<PrefabInstance>();
        one.remove<FromPrefab>();
        impl_->bases.erase(one.id());
    };
    unpack(entity);
}

std::vector<flecs::entity> Scene::GetRoots() const {
    std::vector<flecs::entity> roots;
    impl_->scene_entities.each([&](flecs::entity entity, const SceneEntity&) {
        const flecs::entity parent = entity.parent();
        if (!entity.has<FromPrefab>() && (!parent || !parent.has<SceneEntity>())) {
            roots.push_back(entity);
        }
    });
    const Impl& impl = *impl_;
    std::sort(roots.begin(), roots.end(), [&impl](flecs::entity a, flecs::entity b) { return impl.GetOrder(a) < impl.GetOrder(b); });
    return roots;
}

std::vector<flecs::entity> Scene::GetChildren(flecs::entity entity, bool with_prefab_children) const {
    std::vector<flecs::entity> children;
    entity.children([&](flecs::entity child) {
        if (child.has<SceneEntity>() && (with_prefab_children || !child.has<FromPrefab>())) {
            children.push_back(child);
        }
    });
    const Impl& impl = *impl_;
    std::sort(children.begin(), children.end(), [&impl](flecs::entity a, flecs::entity b) { return impl.GetOrder(a) < impl.GetOrder(b); });
    return children;
}

std::vector<flecs::entity> Scene::ListEntities(bool with_prefab_children) const {
    std::vector<flecs::entity> list;
    std::function<void(flecs::entity)> add = [&](flecs::entity entity) {
        list.push_back(entity);
        for (const flecs::entity child : GetChildren(entity, with_prefab_children)) {
            add(child);
        }
    };
    for (const flecs::entity root : GetRoots()) {
        add(root);
    }
    return list;
}

flecs::entity Scene::FindEntityByPath(const std::string& path) const {
    std::vector<flecs::entity> siblings = GetRoots();
    flecs::entity found;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t slash = std::min(path.find('/', start), path.size());
        const std::string part = path.substr(start, slash - start);
        found = flecs::entity();
        int unnamed = 0;
        for (const flecs::entity entity : siblings) {
            const std::string name = entity.name().c_str();
            if (name.empty() ? part == "#" + std::to_string(unnamed++) : part == name) {
                found = entity;
                break;
            }
        }
        if (!found || slash == path.size()) {
            return found;
        }
        siblings = GetChildren(found, true);
        start = slash + 1;
    }
    return flecs::entity();
}

std::string Scene::GetEntityPath(flecs::entity entity) const {
    if (!entity || !entity.is_alive()) {
        return std::string();
    }
    const flecs::entity parent = entity.parent();
    const bool has_parent = parent && parent.has<SceneEntity>();
    std::string name = entity.name().c_str();
    if (name.empty()) {
        int unnamed = 0;
        for (const flecs::entity sibling : has_parent ? GetChildren(parent, true) : GetRoots()) {
            if (sibling == entity) {
                break;
            }
            unnamed += sibling.name().length() == 0 ? 1 : 0;
        }
        name = "#" + std::to_string(unnamed);
    }
    return has_parent ? GetEntityPath(parent) + "/" + name : name;
}

std::string Scene::SaveEntities() const {
    std::string out;
    for (const flecs::entity entity : GetRoots()) {
        AppendBlock(*this, &impl_->bases, entity, 0, out);
    }
    return out;
}

std::string Scene::SaveEntities(const std::vector<flecs::entity>& entities, const std::vector<std::string>& components) const {
    std::string out;
    for (const flecs::entity entity : entities) {
        if (!entity.is_alive()) {
            continue;
        }
        const flecs::entity parent = entity.parent();
        if (parent && parent.has<SceneEntity>()) {
            out += "parent " + GetEntityPath(parent) + "\n";
        }
        if (components.empty()) {
            AppendBlock(*this, &impl_->bases, entity, 0, out);
            continue;
        }
        out += "components";
        for (const std::string& name : components) {
            out += " " + name;
        }
        out += "\n";
        const std::string name = entity.name().c_str();
        out += name.empty() ? "entity\n" : "entity " + name + "\n";
        for (const std::string& component_name : components) {
            const flecs::entity_t component = FindComponent(*this, component_name);
            if (component == 0) {
                continue;
            }
            for (const std::string& line : GetComponentLines(entity, component, true)) {
                out += "    " + line + "\n";
            }
        }
        out += "end\n";
    }
    return out;
}

namespace {

// Puts a save's block onto an entity in place (Scene::ApplyEntities).
struct BlockApplier {
    Scene& scene;
    Scene::Impl& impl;
    std::vector<std::string> only;  // components of a "components" line; empty: all, and children
    // Lines that point at entities: put on once every block's entities are there.
    std::vector<DeferredLine>* references = nullptr;

    bool IsReference(flecs::entity_t component, const std::string& key) const {
        size_t offset = 0;
        ecs_entity_t member_type = 0;
        std::string top;
        const size_t dot = key.find('.');
        return dot != std::string::npos && FindMember(scene.GetWorld().c_ptr(), component, key.substr(dot + 1), offset, member_type, top) &&
               member_type == scene.GetWorld().component<EntityRef>().id();
    }

    bool Touches(const std::string& component) const {
        return only.empty() || std::find(only.begin(), only.end(), component) != only.end();
    }

    bool Apply(flecs::entity entity, const EntityBlock& block, std::string& error) {
        if (!block.prefab.empty() && scene.GetPrefab(entity) != block.prefab) {
            error = LineError(block.line, "the entity " + scene.GetEntityPath(entity) + " is made from \"" + scene.GetPrefab(entity) +
                                              "\", the save's from \"" + block.prefab + "\": a save cannot change an entity's prefab");
            return false;
        }
        const auto recorded = impl.bases.find(entity.id());
        const PrefabBase* base = recorded != impl.bases.end() ? recorded->second.get() : nullptr;
        const flecs::world& world = scene.GetWorld();
        const flecs::entity_t transform = world.component<Transform>().id();
        for (const flecs::entity_t component : scene.GetComponents()) {
            const std::string name = ComponentName(world, component);
            if (!Touches(name)) {
                continue;
            }
            std::vector<const std::pair<int, std::string>*> lines;
            bool named = false;
            for (const auto& line : block.lines) {
                const std::string key = line.second.substr(0, line.second.find(' '));
                if (key == name || key.compare(0, name.size() + 1, name + ".") == 0) {
                    named = true;
                    if (key != name) {
                        lines.push_back(&line);
                    }
                }
            }
            const bool taken_away = std::find(block.without_components.begin(), block.without_components.end(), name) != block.without_components.end();
            const bool from_prefab = base != nullptr && base->components.count(name) != 0 && !taken_away;
            if (!named && !from_prefab && component != transform) {
                if (entity.has(component)) {
                    entity.remove(component);
                }
                continue;
            }
            // The default, then what the prefab gives, then the save's lines.
            const ecs_type_info_t* info = ecs_get_type_info(world.c_ptr(), component);
            if (info != nullptr && info->size > 0) {
                ComponentValue defaults(world.c_ptr(), component);
                void* data = ecs_ensure_id(world.c_ptr(), entity.id(), component, static_cast<size_t>(info->size));
                std::memcpy(data, defaults.Get(), static_cast<size_t>(info->size));
                ecs_modified_id(world.c_ptr(), entity.id(), component);
            } else {
                entity.add(component);
            }
            if (base != nullptr) {
                for (const auto& [member, value] : base->values) {
                    if (member.compare(0, name.size() + 1, name + ".") == 0) {
                        std::string ignored;
                        scene.SetMemberFromText(entity, member, value, ignored);
                    }
                }
            }
            for (const auto* line : lines) {
                if (references != nullptr && IsReference(component, line->second.substr(0, line->second.find(' ')))) {
                    references->push_back(DeferredLine{entity, line->first, line->second, false});
                    continue;
                }
                if (!ApplyLine(scene, entity, line->first, line->second, error)) {
                    return false;
                }
            }
        }
        if (!only.empty()) {
            return true;
        }
        // Its own children by name: matched, made, or taken away.
        std::vector<flecs::entity> own;
        for (const flecs::entity child : scene.GetChildren(entity, false)) {
            if (!child.has<FromPrefab>()) {
                own.push_back(child);
            }
        }
        std::vector<char> kept(own.size(), 0);
        for (const EntityBlock& child_block : block.children) {
            flecs::entity child;
            for (size_t i = 0; i < own.size(); ++i) {
                if (!kept[i] && own[i].name() == child_block.name.c_str()) {
                    child = own[i];
                    kept[i] = 1;
                    break;
                }
            }
            if (!child) {
                child = Make(child_block, entity, error);
                if (!child) {
                    return false;
                }
            }
            if (!Apply(child, child_block, error)) {
                return false;
            }
        }
        for (size_t i = 0; i < own.size(); ++i) {
            if (!kept[i]) {
                scene.DestroyEntity(own[i]);
            }
        }
        // What its prefab made: back to the prefab's values, then the save's changes.
        for (const flecs::entity child : scene.GetChildren(entity, true)) {
            if (!child.has<FromPrefab>()) {
                continue;
            }
            const auto given = impl.bases.find(child.id());
            const std::string key = given != impl.bases.end() ? given->second->key : std::string();
            if (std::find(block.without_children.begin(), block.without_children.end(), key) != block.without_children.end()) {
                scene.DestroyEntity(child);
                continue;
            }
            EntityBlock none;
            none.line = block.line;
            const EntityBlock* changes = &none;
            for (const EntityBlock& changed : block.changed_children) {
                if (changed.name == key) {
                    changes = &changed;
                }
            }
            if (!Apply(child, *changes, error)) {
                return false;
            }
        }
        return true;
    }

    // An entity of the block that the scene does not have, under `parent` (0: at the top).
    flecs::entity Make(const EntityBlock& block, flecs::entity parent, std::string& error) {
        flecs::entity entity;
        if (!block.prefab.empty()) {
            entity = scene.Spawn(block.prefab, Transform(), error, block.name);
            if (!entity) {
                error = LineError(block.line, error);
                return entity;
            }
            if (parent) {
                entity.child_of(parent);
            }
        } else {
            entity = impl.MakeEntity(block.name, parent);
        }
        return entity;
    }
};

} // namespace

bool Scene::ApplyEntities(const std::string& text, std::string& error) {
    std::vector<EntityBlock> blocks;
    std::vector<std::pair<int, std::string>> rest;
    if (!ParseBlocks(NumberLines(text), blocks, &rest, error)) {
        return false;
    }
    size_t next_rest = 0;
    std::vector<DeferredLine> references;
    for (const EntityBlock& block : blocks) {
        // The lines before the block that say where it goes and what of it is saved.
        std::string parent_path;
        std::vector<std::string> only;
        for (; next_rest < rest.size() && rest[next_rest].first < block.line; ++next_rest) {
            std::string key;
            std::string value;
            SplitKey(Trim(rest[next_rest].second), key, value);
            if (key == "parent") {
                parent_path = value;
            } else if (key == "components") {
                only = SplitWords(value);
            } else {
                error = LineError(rest[next_rest].first, "expected \"entity\", \"parent PATH\" or \"components A B\", found \"" + key + "\"");
                return false;
            }
        }
        flecs::entity parent;
        if (!parent_path.empty()) {
            parent = FindEntityByPath(parent_path);
            if (!parent) {
                error = LineError(block.line, "no entity \"" + parent_path + "\" to put it under");
                return false;
            }
        }
        for (const std::string& name : only) {
            if (FindComponent(*this, name) == 0) {
                error = LineError(block.line, "no component named \"" + name + "\"");
                return false;
            }
        }
        const std::string path = parent_path.empty() ? block.name : parent_path + "/" + block.name;
        flecs::entity entity = block.name.empty() ? flecs::entity() : FindEntityByPath(path);
        BlockApplier applier{*this, *impl_, only, &references};
        if (!entity) {
            if (!only.empty()) {
                error = LineError(block.line, "no entity \"" + path + "\" to give its components");
                return false;
            }
            entity = applier.Make(block, parent, error);
            if (!entity) {
                return false;
            }
        }
        if (!applier.Apply(entity, block, error)) {
            return false;
        }
    }
    if (next_rest < rest.size()) {
        error = LineError(rest[next_rest].first, "a \"" + Trim(rest[next_rest].second) + "\" line with no entity after it");
        return false;
    }
    for (const DeferredLine& line : references) {
        if (line.entity.is_alive() && !ApplyLine(*this, line.entity, line.line, line.text, error)) {
            return false;
        }
    }
    ResolveEntityRefs();
    return true;
}

// --- Making entities from blocks ---

namespace {

struct BlockMaker {
    Scene& scene;
    Scene::Impl& impl;
    std::vector<DeferredLine> deferred;
    std::string error;
    std::vector<std::string>* left_out = nullptr;
    int in_prefab = 0;  // how deep in prefabs what is being made is
    bool ref_components_known = false;
    std::map<std::string, flecs::entity_t> ref_components{};

    // A line that cannot be read: an error, or left out and named.
    bool LeaveOut(flecs::entity entity, const std::string& line, const std::string& where) {
        error = where + error;
        if (left_out == nullptr) {
            return false;
        }
        // The entity still has the component, with the member's default.
        const std::string trimmed = Trim(line);
        const flecs::entity_t component = FindComponent(scene, trimmed.substr(0, trimmed.find_first_of(". 	")));
        if (component != 0) {
            entity.add(component);
        }
        left_out->push_back(Trim(line) + "  (" + error + ")");
        error.clear();
        return true;
    }

    const EntityBlock* GetPrefab(const std::string& name) {
        const auto found = impl.prefabs.find(name);
        if (found != impl.prefabs.end()) {
            return &found->second;
        }
        std::string text;
        if (!impl.prefab_source || !impl.prefab_source(name, text)) {
            error = "no prefab named \"" + name + "\"";
            return nullptr;
        }
        std::vector<std::pair<int, std::string>> lines = NumberLines(text);
        size_t first = 0;
        while (first < lines.size() && (Trim(lines[first].second).empty() || Trim(lines[first].second)[0] == '#')) {
            ++first;
        }
        if (first == lines.size() || Trim(lines[first].second) != "poligon-prefab 1") {
            error = "prefab " + name + ": the file must start with \"poligon-prefab 1\"";
            return nullptr;
        }
        lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(first) + 1);
        std::vector<EntityBlock> blocks;
        if (!ParseBlocks(lines, blocks, nullptr, error)) {
            error = "prefab " + name + ": " + error;
            return nullptr;
        }
        if (blocks.size() != 1) {
            error = "prefab " + name + ": it must hold exactly one entity block";
            return nullptr;
        }
        return &(impl.prefabs[name] = std::move(blocks[0]));
    }

    // "Component.member VALUE" of a member that holds an EntityRef.
    bool IsRef(const std::string& line, flecs::entity_t& component) {
        if (!ref_components_known) {
            ref_components_known = true;
            for (const flecs::entity_t one : scene.GetComponents()) {
                if (impl.HoldsRefs(one)) {
                    ref_components[ComponentName(scene.GetWorld(), one)] = one;
                }
            }
        }
        const std::string key = line.substr(0, line.find_first_of(" \t"));
        const size_t dot = key.find('.');
        const auto found = dot == std::string::npos ? ref_components.end() : ref_components.find(key.substr(0, dot));
        if (found == ref_components.end()) {
            return false;
        }
        component = found->second;
        size_t offset = 0;
        ecs_entity_t type = 0;
        std::string top;
        return FindMember(scene.GetWorld().c_ptr(), component, key.substr(dot + 1), offset, type, top) && impl.HoldsRefs(type);
    }

    bool ApplyLines(flecs::entity entity, const EntityBlock& block, const std::string& where) {
        for (const auto& [number, line] : block.lines) {
            flecs::entity_t component = 0;
            if (NeedsModels(line)) {
                deferred.push_back({entity, number, line, in_prefab > 0});
                continue;
            }
            if (IsRef(line, component)) {
                entity.add(component);
                deferred.push_back({entity, number, line, in_prefab > 0});
                continue;
            }
            if (!ApplyLine(scene, entity, number, line, error) && !LeaveOut(entity, line, where)) {
                return false;
            }
        }
        return true;
    }

    flecs::entity Make(const EntityBlock& block, flecs::entity parent, bool from_prefab, int depth, const std::string& where) {
        if (depth > 16) {
            error = where + LineError(block.line, "prefabs inside prefabs too deep (a prefab that holds itself?)");
            return flecs::entity();
        }
        flecs::entity entity = impl.MakeEntity(block.name, parent);
        if (from_prefab) {
            entity.add<FromPrefab>();
        }
        if (!Fill(entity, block, from_prefab, depth, where)) {
            entity.destruct();
            return flecs::entity();
        }
        return entity;
    }

    // Everything of an entity that is already there.
    bool Fill(flecs::entity entity, const EntityBlock& block, bool from_prefab, int depth, const std::string& where) {
        if (!block.prefab.empty()) {
            ++in_prefab;
            const bool applied = ApplyPrefab(entity, block.prefab, depth, where + LineError(block.line, ""));
            --in_prefab;
            if (!applied) {
                return false;
            }
            entity.set<PrefabInstance>(PrefabInstance{scene.GetAssetRef(block.prefab)});
        }
        if (!from_prefab && !block.prefab.empty()) {
            std::shared_ptr<PrefabBase>& known = impl.prefab_bases[block.prefab];
            if (known == nullptr || !RecordAs(entity, known)) {
                Record(entity);
                known = impl.bases[entity.id()];
            }
        }
        return ApplyInside(entity, block, from_prefab, depth, where);
    }

    // What a block says besides its prefab: components, what is taken away, what is changed of the
    // prefab's children, children of its own.
    bool ApplyInside(flecs::entity entity, const EntityBlock& block, bool from_prefab, int depth, const std::string& where) {
        for (const std::string& name : block.without_components) {
            const flecs::entity_t component = FindComponent(scene, name);
            if (component != 0 && component != scene.GetWorld().component<Transform>().id()) {
                entity.remove(component);
                deferred.erase(std::remove_if(deferred.begin(), deferred.end(),
                                              [&](const DeferredLine& line) { return line.entity == entity && line.text.rfind(name + ".", 0) == 0; }),
                               deferred.end());
            }
        }
        if (!ApplyLines(entity, block, where)) {
            return false;
        }
        // Found before any is taken away: #N counts those the prefab made.
        std::vector<std::pair<flecs::entity, const EntityBlock*>> changed;
        std::vector<flecs::entity> removed;
        for (const EntityBlock& child : block.changed_children) {
            const flecs::entity found = FindPrefabChild(entity, child.name);
            if (found) {
                changed.emplace_back(found, &child);
            } else {
                PassOver("child " + child.name, child.line, where);
            }
        }
        for (const std::string& name : block.without_children) {
            const flecs::entity found = FindPrefabChild(entity, name);
            if (found) {
                removed.push_back(found);
            } else {
                PassOver("without_child " + name, block.line, where);
            }
        }
        for (const auto& [child, child_block] : changed) {
            if (!ApplyInside(child, *child_block, from_prefab, depth + 1, where)) {
                return false;
            }
        }
        for (const flecs::entity child : removed) {
            Forget(child);
            child.destruct();
        }
        for (const EntityBlock& child : block.children) {
            if (!Make(child, entity, from_prefab, depth + 1, where)) {
                return false;
            }
        }
        return true;
    }

    // A prefab on an entity: the prefab it is a variant of first, then what it says itself.
    bool ApplyPrefab(flecs::entity entity, const std::string& name, int depth, const std::string& where) {
        if (depth > 16) {
            error = where + "prefabs inside prefabs too deep (a prefab that holds itself?)";
            return false;
        }
        const EntityBlock* found = GetPrefab(name);
        if (found == nullptr) {
            error = where + error;
            return false;
        }
        const EntityBlock prefab = *found;  // making what is in it may read more prefabs
        if (!prefab.prefab.empty() && !ApplyPrefab(entity, prefab.prefab, depth + 1, "prefab " + name + ": ")) {
            return false;
        }
        return ApplyInside(entity, prefab, true, depth, "prefab " + name + ": ");
    }

    flecs::entity FindPrefabChild(flecs::entity parent, const std::string& name) {
        int unnamed = 0;
        for (const flecs::entity child : scene.GetChildren(parent, true)) {
            if (!child.has<FromPrefab>()) {
                continue;
            }
            const std::string own = child.name().c_str();
            if (own.empty() ? name == "#" + std::to_string(unnamed++) : own == name) {
                return child;
            }
        }
        return flecs::entity();
    }

    // Something said of a child the prefab does not have (any more): no error, or a changed prefab would
    // keep levels from opening.
    void PassOver(const std::string& what, int line, const std::string& where) {
        const std::string text = what + "  (" + where + LineError(line, "the prefab has no such child") + ")";
        if (left_out != nullptr) {
            left_out->push_back(text);
        } else {
            std::fprintf(stderr, "scene: passed over %s\n", text.c_str());
        }
    }

    void Forget(flecs::entity entity) {
        deferred.erase(std::remove_if(deferred.begin(), deferred.end(),
                                      [entity](const DeferredLine& line) {
                                          for (flecs::entity up = line.entity; up; up = up.parent()) {
                                              if (up == entity) {
                                                  return true;
                                              }
                                          }
                                          return false;
                                      }),
                       deferred.end());
    }

    // Remembers what the prefab gave an entity and the children it made, before a level changes any of it.
    void Record(flecs::entity entity) {
        auto base = std::make_shared<PrefabBase>();
        for (const flecs::entity_t component : scene.GetComponents()) {
            if (!entity.has(component)) {
                continue;
            }
            base->components.insert(ComponentName(scene.GetWorld(), component));
            for (const std::string& line : scene.GetComponentLines(entity, component, false)) {
                std::string key;
                std::string value;
                SplitKey(line, key, value);
                base->values[key] = value;
            }
        }
        for (const flecs::entity child : scene.GetChildren(entity, true)) {
            if (child.has<FromPrefab>()) {
                base->children.push_back(ChildName(scene, entity, child));
                Record(child);
                base->of_children.push_back(impl.bases[child.id()]);
                base->of_children.back()->key = base->children.back();
            }
        }
        impl.bases[entity.id()] = base;
    }

    // The same when the prefab was made before: every one made from it is given the same.
    bool RecordAs(flecs::entity entity, const std::shared_ptr<PrefabBase>& base) {
        impl.bases[entity.id()] = base;
        size_t index = 0;
        for (const flecs::entity child : scene.GetChildren(entity, true)) {
            if (child.has<FromPrefab>()) {
                if (index == base->of_children.size() || !RecordAs(child, base->of_children[index])) {
                    return false;
                }
                ++index;
            }
        }
        return index == base->of_children.size();
    }

    bool Finish() {
        std::string load_error;
        if (!scene.LoadModels(load_error)) {
            std::fprintf(stderr, "scene: %s\n", load_error.c_str());
        }
        for (const DeferredLine& line : deferred) {
            impl.keeps_lost_refs = true;
            const bool applied = ApplyLine(scene, line.entity, line.line, line.text, error);
            impl.keeps_lost_refs = false;
            if (!applied && !LeaveOut(line.entity, line.text, "")) {
                return false;
            }
            const auto base = impl.bases.find(line.entity.id());
            if (line.of_prefab && base != impl.bases.end()) {
                const std::string key = line.text.substr(0, line.text.find(' '));
                const flecs::entity_t component = FindComponent(scene, key.substr(0, key.find('.')));
                for (const std::string& now : scene.GetComponentLines(line.entity, component, false)) {
                    std::string name;
                    std::string value;
                    SplitKey(now, name, value);
                    if (name == key) {
                        base->second->values[key] = value;
                    }
                }
            }
        }
        deferred.clear();
        return true;
    }
};

} // namespace

bool Scene::LoadEntities(const std::vector<std::pair<int, std::string>>& lines, std::string& error,
                         std::vector<std::pair<int, std::string>>* rest, std::vector<std::string>* left_out) {
    std::vector<EntityBlock> blocks;
    if (!ParseBlocks(lines, blocks, rest, error)) {
        return false;
    }
    BlockMaker maker{*this, *impl_, {}, {}, left_out, 0};
    for (const EntityBlock& block : blocks) {
        if (!maker.Make(block, flecs::entity(), false, 0, "")) {
            error = maker.error;
            return false;
        }
    }
    if (!maker.Finish()) {
        error = maker.error;
        return false;
    }
    return true;
}

bool Scene::LoadEntitiesFromText(const std::string& text, std::string& error) {
    return LoadEntities(NumberLines(text), error, nullptr);
}

flecs::entity Scene::Spawn(const std::string& prefab, const Transform& transform, std::string& error, const std::string& name) {
    EntityBlock block;
    block.name = name;
    block.prefab = prefab;
    BlockMaker maker{*this, *impl_, {}, {}, nullptr, 0};
    flecs::entity entity = maker.Make(block, flecs::entity(), false, 0, "");
    if (!entity || !maker.Finish()) {
        error = maker.error;
        if (entity) {
            entity.destruct();
        }
        return flecs::entity();
    }
    entity.set<Transform>(transform);
    return entity;
}

namespace {

// What entities would be like as their prefabs alone make them, by plain copies made for a moment:
// nested ones against their own prefabs, not against what the one around them makes of them.
struct PlainBases {
    Scene& scene;
    Scene::Impl& impl;
    PrefabBases bases;
    std::string error;

    bool Prepare(flecs::entity entity, const std::string& prefab) {
        EntityBlock block;
        block.prefab = prefab;
        BlockMaker maker{scene, impl, {}, {}, nullptr, 0};
        flecs::entity plain = maker.Make(block, flecs::entity(), false, 0, "");
        if (!plain || !maker.Finish()) {
            error = maker.error;
            return false;
        }
        const bool good = Match(entity, plain);
        plain.destruct();
        return good;
    }

    bool Match(flecs::entity mine, flecs::entity plain) {
        bases[mine.id()] = impl.bases[plain.id()];
        std::map<std::string, flecs::entity> given;
        for (const flecs::entity child : scene.GetChildren(plain, true)) {
            given[impl.bases[child.id()]->key] = child;
        }
        for (const flecs::entity child : scene.GetChildren(mine, true)) {
            const auto mine_base = impl.bases.find(child.id());
            const std::string key = mine_base != impl.bases.end() && !mine_base->second->key.empty() ? mine_base->second->key : child.name().c_str();
            const auto same = given.find(key);
            if (same != given.end() && scene.GetPrefab(child) == scene.GetPrefab(same->second)) {
                if (!Match(child, same->second)) {
                    return false;
                }
                given.erase(same);
            } else if (!Own(child)) {
                return false;
            }
        }
        return true;
    }

    // An entity that is nothing of the prefab's: made from one of its own, or of none.
    bool Own(flecs::entity entity) {
        const std::string prefab = scene.GetPrefab(entity);
        if (!prefab.empty()) {
            return Prepare(entity, prefab);
        }
        for (const flecs::entity child : scene.GetChildren(entity, true)) {
            if (!Own(child)) {
                return false;
            }
        }
        return true;
    }
};

// Splits what is changed of an entity made from a prefab in the part asked for and the rest. `path`: the
// keys down to the entity asked about; where the top one stands stays in the rest.
bool SplitChanges(const EntityBlock& all, const std::vector<std::string>& path, const std::string& change, EntityBlock& part, EntityBlock& rest) {
    rest = all;
    part = EntityBlock();
    part.name = all.name;
    part.prefab = all.prefab;
    EntityBlock* from = &rest;
    EntityBlock* to = &part;
    for (const std::string& key : path) {
        const auto found = std::find_if(from->changed_children.begin(), from->changed_children.end(), [&key](const EntityBlock& child) { return child.name == key; });
        if (found == from->changed_children.end()) {
            return false;
        }
        from = &*found;
        to->changed_children.push_back(EntityBlock());
        to = &to->changed_children.back();
        to->name = key;
    }
    bool any = false;
    const auto move = [&any](auto& source, auto& target, const auto& wanted) {
        for (size_t i = 0; i < source.size();) {
            if (wanted(source[i])) {
                target.push_back(source[i]);
                source.erase(source.begin() + static_cast<std::ptrdiff_t>(i));
                any = true;
            } else {
                ++i;
            }
        }
    };
    std::string word;
    std::string name;
    SplitKey(change, word, name);
    const bool everything = change.empty();
    move(from->lines, to->lines, [&](const std::pair<int, std::string>& line) {
        const std::string key = line.second.substr(0, line.second.find(' '));
        return (everything && !(path.empty() && IsPlace(line.second))) || key == change || key.substr(0, key.find('.')) == change;
    });
    move(from->without_components, to->without_components, [&](const std::string& one) { return everything || (word == "without_component" && one == name); });
    move(from->without_children, to->without_children, [&](const std::string& one) { return everything || (word == "without_child" && one == name); });
    move(from->children, to->children, [&](const EntityBlock& one) { return everything || (word == "entity" && one.name == name); });
    move(from->changed_children, to->changed_children, [&](const EntityBlock&) { return everything; });
    return any;
}

// The entity made from the prefab, its changes, and the keys from it down to `entity`.
bool GetChanges(const Scene& scene, const Scene::Impl& impl, flecs::entity entity, flecs::entity& root, EntityBlock& changes,
                std::vector<std::string>& path, std::string& error) {
    root = scene.GetPrefabRoot(entity);
    if (!root) {
        error = "it is not made from a prefab";
        return false;
    }
    for (flecs::entity up = entity; up != root; up = up.parent()) {
        const auto base = impl.bases.find(up.id());
        if (base == impl.bases.end()) {
            error = "it is not made from a prefab";
            return false;
        }
        path.insert(path.begin(), base->second->key);
    }
    std::vector<EntityBlock> blocks;
    if (!ParseBlocks(NumberLines(scene.SaveEntity(root)), blocks, nullptr, error)) {
        return false;
    }
    changes = blocks[0];
    return true;
}

// Makes everything of an entity anew from a block; its name, its parent and its place among its siblings
// stay.
bool Remake(Scene& scene, Scene::Impl& impl, flecs::entity entity, const EntityBlock& block, std::string& error) {
    impl.LoseRefsInto(scene, entity);
    for (const flecs::entity child : scene.GetChildren(entity, true)) {
        child.destruct();
    }
    for (const flecs::entity_t component : scene.GetComponents()) {
        if (component != scene.GetWorld().component<Transform>().id()) {
            entity.remove(component);
        }
    }
    entity.set<Transform>(Transform());
    impl.bases.erase(entity.id());
    BlockMaker maker{scene, impl, {}, {}, nullptr, 0};
    if (!maker.Fill(entity, block, false, 0, "") || !maker.Finish()) {
        error = maker.error;
        return false;
    }
    scene.ResolveEntityRefs();
    return true;
}

// What of an entity and those under it points outside it: which prefabs cannot hold. Where the holder is
// from the entity on, and the line of it, from the top.
struct OutsideRef {
    std::string holder;
    std::string member;
    std::string target;
};

std::vector<OutsideRef> FindOutsideRefs(const Scene& scene, const Scene::Impl& impl, flecs::entity entity) {
    std::vector<OutsideRef> outside;
    const std::string top = scene.GetEntityPath(entity);
    impl.ForEachRef([&](flecs::entity holder, const std::string& member, EntityRef& ref) {
        const std::string path = scene.GetEntityPath(holder);
        const flecs::entity target = ref.Get(scene.GetWorld());
        if ((path != top && path.rfind(top + "/", 0) != 0) || !target) {
            return;
        }
        const std::string target_path = scene.GetEntityPath(target);
        if (target_path != top && target_path.rfind(top + "/", 0) != 0) {
            outside.push_back({path.substr(top.size()), member, target_path});
        }
    });
    return outside;
}

} // namespace

std::string Scene::MakePrefabText(flecs::entity entity, const std::string& name, const std::string& base, std::string& error) {
    PlainBases plain{*this, *impl_, {}, {}};
    if (base.empty()) {
        for (const flecs::entity child : GetChildren(entity, true)) {
            if (!plain.Own(child)) {
                error = plain.error;
                return std::string();
            }
        }
    } else if (!plain.Prepare(entity, base)) {
        error = plain.error;
        return std::string();
    }
    plain.bases.swap(impl_->bases);
    impl_->refs_within = entity;
    std::string inside;
    AppendInside(*this, &impl_->bases, entity, 0, inside);
    impl_->refs_within = flecs::entity();
    plain.bases.swap(impl_->bases);
    std::string text = "poligon-prefab 1\nentity" + (name.empty() ? name : " " + name) + "\n" + (base.empty() ? base : "    prefab " + base + "\n");
    int depth = 0;
    std::istringstream stream(inside);
    for (std::string line; std::getline(stream, line);) {
        const std::string trimmed = Trim(line);
        if (depth == 0 && IsPlace(trimmed)) {
            continue;
        }
        const std::string word = trimmed.substr(0, trimmed.find(' '));
        depth += word == "entity" || word == "child" ? 1 : word == "end" ? -1 : 0;
        text += line + "\n";
    }
    return text + "end\n";
}

bool Scene::TurnIntoPrefab(flecs::entity entity, const std::string& prefab, std::string& error) {
    const Transform place = entity.get<Transform>();
    EntityBlock block;
    block.prefab = prefab;
    const std::vector<OutsideRef> outside = FindOutsideRefs(*this, *impl_, entity);
    if (!Remake(*this, *impl_, entity, block, error)) {
        return false;
    }
    // The prefab has them not: they stay this one's own.
    for (const OutsideRef& ref : outside) {
        const flecs::entity holder = FindEntityByPath(GetEntityPath(entity) + ref.holder);
        std::string passed_over;
        if (holder) {
            SetMemberFromText(holder, ref.member, ref.target, passed_over);
        }
    }
    Transform now = entity.get<Transform>();
    now.position = place.position;
    now.rotation = place.rotation;
    entity.set<Transform>(now);
    return true;
}

bool Scene::RevertToPrefab(flecs::entity entity, const std::string& change, std::string& error) {
    flecs::entity root;
    EntityBlock changes;
    EntityBlock part;
    EntityBlock rest;
    std::vector<std::string> path;
    if (!GetChanges(*this, *impl_, entity, root, changes, path, error)) {
        return false;
    }
    if (!SplitChanges(changes, path, change, part, rest)) {
        error = change.empty() ? "nothing of it is changed" : "\"" + change + "\" is not changed";
        return false;
    }
    return Remake(*this, *impl_, root, rest, error);
}

std::string Scene::MakeAppliedPrefab(flecs::entity entity, const std::string& change, std::string& prefab, std::string& error) {
    flecs::entity root;
    EntityBlock changes;
    EntityBlock part;
    EntityBlock rest;
    std::vector<std::string> path;
    if (!GetChanges(*this, *impl_, entity, root, changes, path, error)) {
        return std::string();
    }
    if (!SplitChanges(changes, path, change, part, rest)) {
        error = change.empty() ? "nothing of it is changed" : "\"" + change + "\" is not changed";
        return std::string();
    }
    prefab = GetPrefab(root);
    BlockMaker reader{*this, *impl_, {}, {}, nullptr, 0};
    const EntityBlock* known = reader.GetPrefab(prefab);
    if (known == nullptr) {
        error = reader.error;
        return std::string();
    }
    const EntityBlock file = *known;
    std::string text;
    error.clear();
    if (Remake(*this, *impl_, root, part, error)) {
        for (const OutsideRef& ref : FindOutsideRefs(*this, *impl_, root)) {
            error = ref.member + " points at " + ref.target + ", which is not of the prefab";
        }
    }
    if (error.empty()) {
        text = MakePrefabText(root, file.name, file.prefab, error);
        // The prefab's own place, if it has one, is not the level's.
        for (const auto& [number, line] : file.lines) {
            if (IsPlace(line)) {
                const size_t at = text.find('\n', text.find('\n') + 1) + 1;
                text.insert(file.prefab.empty() ? at : text.find('\n', at) + 1, "    " + line + "\n");
            }
        }
    }
    std::string back;
    if (!Remake(*this, *impl_, root, changes, back)) {
        error = back;
    }
    return error.empty() ? text : std::string();
}

} // namespace poligon
