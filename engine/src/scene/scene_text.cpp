// Levels and prefabs: entities as text blocks, components as one line per member.
#include <algorithm>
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
        if (key == "entity") {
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

// Lines whose value needs the entity's models (clips, joints); applied after the models load.
struct DeferredLine {
    flecs::entity entity;
    int line = 0;
    std::string text;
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
        if (key == "entity") {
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
    // The base: the component's defaults, then its prefab's values.
    ComponentValue base(c_world, component);
    bool in_base = component == world_.component<Transform>().id();
    const PrefabInstance* instance = entity.try_get<PrefabInstance>();
    if (instance != nullptr) {
        const auto prefab = impl_->prefabs.find(GetAssetName(instance->prefab));
        if (prefab != impl_->prefabs.end()) {
            for (const auto& [number, line] : prefab->second.lines) {
                std::string key;
                std::string value;
                SplitKey(line, key, value);
                const size_t dot = key.find('.');
                if (key.substr(0, dot) != name) {
                    continue;
                }
                in_base = true;
                std::string error;
                if (dot != std::string::npos) {
                    ApplyMemberText(self, entity, component, base.Get(), key.substr(dot + 1), value, error);
                }
            }
        }
    }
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
        if (only_changed && now == before) {
            continue;
        }
        std::string line = name + "." + members[i].name;
        for (const std::string& word : now) {
            line += " " + word;
        }
        lines.push_back(line);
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

static void AppendBlock(const Scene& scene, flecs::entity entity, int depth, std::string& out) {
    const std::string indent(static_cast<size_t>(depth) * 4, ' ');
    const std::string name = entity.name().c_str();
    out += indent + (name.empty() ? "entity" : "entity " + name) + "\n";
    const std::string prefab = scene.GetPrefab(entity);
    if (!prefab.empty()) {
        out += indent + "    prefab " + prefab + "\n";
    }
    for (const flecs::entity_t component : scene.GetComponents()) {
        for (const std::string& line : scene.GetComponentLines(entity, component, true)) {
            out += indent + "    " + line + "\n";
        }
    }
    for (const flecs::entity child : scene.GetChildren(entity)) {
        AppendBlock(scene, child, depth + 1, out);
    }
    out += indent + "end\n";
}

std::string Scene::SaveEntity(flecs::entity entity) const {
    std::string out;
    AppendBlock(*this, entity, 0, out);
    return out;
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

std::vector<flecs::entity> Scene::GetChildren(flecs::entity entity) const {
    std::vector<flecs::entity> children;
    entity.children([&](flecs::entity child) {
        if (child.has<SceneEntity>() && !child.has<FromPrefab>()) {
            children.push_back(child);
        }
    });
    const Impl& impl = *impl_;
    std::sort(children.begin(), children.end(), [&impl](flecs::entity a, flecs::entity b) { return impl.GetOrder(a) < impl.GetOrder(b); });
    return children;
}

std::vector<flecs::entity> Scene::ListEntities() const {
    std::vector<flecs::entity> list;
    std::function<void(flecs::entity)> add = [&](flecs::entity entity) {
        list.push_back(entity);
        for (const flecs::entity child : GetChildren(entity)) {
            add(child);
        }
    };
    for (const flecs::entity root : GetRoots()) {
        add(root);
    }
    return list;
}

std::string Scene::SaveEntities() const {
    std::string out;
    for (const flecs::entity entity : GetRoots()) {
        AppendBlock(*this, entity, 0, out);
    }
    return out;
}

// --- Making entities from blocks ---

namespace {

struct BlockMaker {
    Scene& scene;
    Scene::Impl& impl;
    std::vector<DeferredLine> deferred;
    std::string error;
    std::vector<std::string>* left_out = nullptr;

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

    bool ApplyLines(flecs::entity entity, const EntityBlock& block, const std::string& where) {
        for (const auto& [number, line] : block.lines) {
            if (NeedsModels(line)) {
                deferred.push_back({entity, number, line});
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
        if (!block.prefab.empty()) {
            const EntityBlock* prefab = GetPrefab(block.prefab);
            if (prefab == nullptr) {
                error = where + LineError(block.line, error);
                return flecs::entity();
            }
            const std::string prefab_where = "prefab " + block.prefab + ": ";
            if (!prefab->prefab.empty()) {
                error = prefab_where + "a prefab's own entity cannot name a prefab (put it in a child)";
                return flecs::entity();
            }
            if (!ApplyLines(entity, *prefab, prefab_where)) {
                return flecs::entity();
            }
            for (const EntityBlock& child : prefab->children) {
                if (!Make(child, entity, true, depth + 1, prefab_where)) {
                    return flecs::entity();
                }
            }
            entity.set<PrefabInstance>(PrefabInstance{scene.GetAssetRef(block.prefab)});
        }
        if (!ApplyLines(entity, block, where)) {
            return flecs::entity();
        }
        for (const EntityBlock& child : block.children) {
            if (!Make(child, entity, from_prefab, depth + 1, where)) {
                return flecs::entity();
            }
        }
        return entity;
    }

    bool Finish() {
        std::string load_error;
        if (!scene.LoadModels(load_error)) {
            std::fprintf(stderr, "scene: %s\n", load_error.c_str());
        }
        for (const DeferredLine& line : deferred) {
            if (!ApplyLine(scene, line.entity, line.line, line.text, error) && !LeaveOut(line.entity, line.text, "")) {
                return false;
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
    BlockMaker maker{*this, *impl_, {}, {}, left_out};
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
    BlockMaker maker{*this, *impl_, {}, {}, nullptr};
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

} // namespace poligon
