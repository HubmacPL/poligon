// The commands that need nothing but a document: entities, components, things put by hand, the
// selection, the history, the level's land settings, and "describe".
#include "document_commands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "json_writer.h"
#include "poligon/world/level_land.h"
#include "poligon/world/water.h"

namespace poligon {

namespace {

std::string FormatPosition(const glm::dvec3& value) {
    char buffer[100];
    std::snprintf(buffer, sizeof(buffer), "%.17g %.17g %.17g", value.x, value.y, value.z);
    return buffer;
}

std::string FormatNumber(double value) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

std::vector<double> ReadNumbers(const std::string& text) {
    std::vector<double> values;
    std::istringstream stream(text);
    for (std::string word; stream >> word;) {
        values.push_back(std::strtod(word.c_str(), nullptr));
    }
    return values;
}

std::string ComponentName(EditorDocument& document, flecs::entity_t component) {
    const char* name = ecs_get_name(document.GetWorld().c_ptr(), component);
    return name != nullptr ? name : "";
}

std::vector<std::string> ComponentNames(EditorDocument& document) {
    std::vector<std::string> names;
    for (const flecs::entity_t component : document.GetScene().GetComponents()) {
        names.push_back(ComponentName(document, component));
    }
    return names;
}

flecs::entity_t FindComponent(EditorDocument& document, const std::string& name) {
    for (const flecs::entity_t component : document.GetScene().GetComponents()) {
        if (ComponentName(document, component) == name) {
            return component;
        }
    }
    return 0;
}

std::vector<std::string> EntityPaths(EditorDocument& document) {
    std::vector<std::string> paths;
    for (const flecs::entity entity : document.GetScene().ListEntities(true)) {
        paths.push_back(document.GetEntityPath(entity));
    }
    return paths;
}

// The entity an argument names, or the selected one, whose path is then written into the call.
bool GetEntity(EditorDocument& document, CommandCall& call, CommandResult& result, flecs::entity& entity) {
    if (call.Has("entity")) {
        entity = document.FindEntity(call.Get("entity"));
        if (!entity) {
            result.Fail("no entity \"" + call.Get("entity") + "\"", EntityPaths(document));
            result.error.argument = "entity";
            return false;
        }
        return true;
    }
    entity = document.GetSelection().entity;
    if (!entity || !entity.is_alive()) {
        result.Fail("no entity is named and none is selected", EntityPaths(document));
        result.error.argument = "entity";
        return false;
    }
    call.arguments["entity"] = document.GetEntityPath(entity);
    return true;
}

} // namespace

bool GetEntities(EditorDocument& document, CommandCall& call, CommandResult& result, std::vector<flecs::entity>& entities) {
    entities.clear();
    if (!call.Has("entity")) {
        std::string paths;
        for (const flecs::entity selected : document.GetSelectedEntities()) {
            entities.push_back(selected);
            paths += (paths.empty() ? "" : " ") + document.GetEntityPath(selected);
        }
        if (entities.empty()) {
            result.Fail("no entity is named and none is selected", EntityPaths(document));
            result.error.argument = "entity";
            return false;
        }
        call.arguments["entity"] = paths;
        return true;
    }
    std::istringstream stream(call.Get("entity"));
    for (std::string path; stream >> path;) {
        const flecs::entity entity = document.FindEntity(path);
        if (!entity) {
            result.Fail("no entity \"" + path + "\"", EntityPaths(document));
            result.error.argument = "entity";
            return false;
        }
        if (std::find(entities.begin(), entities.end(), entity) == entities.end()) {
            entities.push_back(entity);
        }
    }
    if (entities.empty()) {
        result.Fail("no entity is named", EntityPaths(document));
        result.error.argument = "entity";
    }
    return !entities.empty();
}

namespace {

// Moves an entity to a place in the world, under whatever parent it has.
void SetWorldPlace(EditorDocument& document, flecs::entity entity, const WorldTransform& place) {
    Transform local(place.position, place.rotation, place.scale);
    const flecs::entity parent = entity.parent();
    if (parent && parent.has<Transform>()) {
        const WorldTransform base = document.GetWorldTransform(parent);
        const glm::quat inverse = glm::inverse(base.rotation);
        local.position = glm::dvec3(inverse * glm::vec3(place.position - base.position)) / glm::dvec3(base.scale);
        local.rotation = glm::normalize(inverse * place.rotation);
        local.scale = place.scale / base.scale;
    }
    document.SetTransform(entity, local);
}

bool GetObject(EditorDocument& document, CommandCall& call, CommandResult& result, int& index) {
    const int count = static_cast<int>(document.GetLevel().objects.size());
    index = call.Has("object") ? static_cast<int>(call.GetNumber("object")) : document.GetSelection().object;
    if (index < 0 || index >= count) {
        result.Fail(call.Has("object") ? "there is no thing put by hand number " + call.Get("object") : "no thing put by hand is named or selected",
                    {count > 0 ? "0 to " + std::to_string(count - 1) : std::string("none")});
        result.error.argument = "object";
        return false;
    }
    call.arguments["object"] = std::to_string(index);
    return true;
}

// The values of an enum type, or nothing.
std::vector<std::string> EnumValues(EditorDocument& document, flecs::entity_t type) {
    std::vector<std::string> values;
    flecs::world& world = document.GetWorld();
    if (ecs_has(world.c_ptr(), type, EcsEnum)) {
        world.entity(type).children([&](flecs::entity constant) { values.push_back(constant.name().c_str()); });
    }
    return values;
}

const ecs_member_t* FindMember(EditorDocument& document, flecs::entity_t component, const std::string& name) {
    const EcsStruct* structure = ecs_get(document.GetWorld().c_ptr(), component, EcsStruct);
    if (structure == nullptr) {
        return nullptr;
    }
    const int count = ecs_vec_count(&structure->members);
    const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
    for (int i = 0; i < count; ++i) {
        if (name == members[i].name) {
            return &members[i];
        }
    }
    return nullptr;
}

std::vector<std::string> MemberNames(EditorDocument& document, flecs::entity_t component) {
    std::vector<std::string> names;
    const EcsStruct* structure = ecs_get(document.GetWorld().c_ptr(), component, EcsStruct);
    if (structure != nullptr) {
        const int count = ecs_vec_count(&structure->members);
        const ecs_member_t* members = ecs_vec_first_t(&structure->members, ecs_member_t);
        for (int i = 0; i < count; ++i) {
            names.push_back(ComponentName(document, component) + "." + members[i].name);
        }
    }
    return names;
}

// What is dropped on the ground stands on it, though its own place may be in its middle.
void StandOnItsPlace(EditorDocument& document, flecs::entity entity) {
    glm::dvec3 low;
    glm::dvec3 high;
    if (entity.has<CharacterController>() || !document.GetWorldBounds(entity, low, high)) {
        return;
    }
    Transform transform = entity.get<Transform>();
    transform.position.y += transform.position.y - low.y;
    document.SetTransform(entity, transform);
}

// Sets one member, with what would have been right when it does not.
bool SetMember(EditorDocument& document, flecs::entity entity, const std::string& path, const std::string& value, CommandResult& result) {
    const size_t dot = path.find('.');
    const flecs::entity_t component = FindComponent(document, path.substr(0, dot));
    if (component == 0) {
        result.Fail("no component \"" + path.substr(0, dot) + "\"", ComponentNames(document));
        result.error.argument = "member";
        return false;
    }
    const size_t second = dot == std::string::npos ? dot : path.find('.', dot + 1);
    const std::string member_name = dot == std::string::npos ? std::string() : path.substr(dot + 1, second == std::string::npos ? second : second - dot - 1);
    const ecs_member_t* member = FindMember(document, component, member_name);
    if (member == nullptr) {
        result.Fail("no member \"" + path + "\"", MemberNames(document, component));
        result.error.argument = "member";
        return false;
    }
    const MemberDescription* description = document.GetScene().FindDescription(path);
    if (description != nullptr && description->minimum < description->maximum) {
        for (const double number : ReadNumbers(value)) {
            if (number < description->minimum || number > description->maximum) {
                std::ostringstream range;
                range << description->minimum << " to " << description->maximum;
                result.Fail(value + " is out of the range of " + path + " (" + description->text + ")", {range.str()});
                result.error.argument = "value";
                return false;
            }
        }
    }
    std::string error;
    if (!document.SetMember(entity, path, value, error)) {
        std::vector<std::string> allowed = EnumValues(document, member->type);
        if (member->type == document.GetWorld().component<EntityRef>().id()) {
            allowed.push_back("-");
            for (const flecs::entity one : document.GetScene().ListEntities(true)) {
                if (allowed.size() < 40) {
                    allowed.push_back(document.GetEntityPath(one));
                }
            }
        }
        if (allowed.empty()) {
            for (const std::string& line : document.GetScene().GetDefaultLines(component)) {
                if (line.rfind(path + " ", 0) == 0) {
                    allowed.push_back("a value like \"" + line.substr(path.size() + 1) + "\"");
                }
            }
        }
        result.Fail(path + ": " + error, allowed);
        result.error.argument = "value";
        return false;
    }
    return true;
}

void WriteMember(JsonWriter& json, EditorDocument& document, flecs::entity_t component, const ecs_member_t& member, const std::string& initial) {
    const std::string path = ComponentName(document, component) + "." + member.name;
    json.BeginObject().Key("name").Text(path).Key("type").Text(ComponentName(document, member.type)).Key("default").Text(initial);
    const std::vector<std::string> values = EnumValues(document, member.type);
    if (!values.empty()) {
        json.Key("values").Texts(values);
    }
    if (const MemberDescription* description = document.GetScene().FindDescription(path)) {
        json.Key("description").Text(description->text);
        if (description->minimum < description->maximum) {
            json.Key("minimum").Number(description->minimum).Key("maximum").Number(description->maximum);
        }
    }
    json.EndObject();
}

void WriteComponent(JsonWriter& json, EditorDocument& document, flecs::entity_t component) {
    const std::string name = ComponentName(document, component);
    json.BeginObject().Key("name").Text(name);
    if (const MemberDescription* description = document.GetScene().FindDescription(name)) {
        json.Key("description").Text(description->text);
    }
    const std::vector<std::string> needed = document.GetScene().GetRequiredComponents(name);
    if (!needed.empty()) {
        json.Key("requires").Texts(needed);
    }
    json.Key("members").BeginArray();
    const std::vector<std::string> defaults = document.GetScene().GetDefaultLines(component);
    const EcsStruct* structure = ecs_get(document.GetWorld().c_ptr(), component, EcsStruct);
    const int count = structure != nullptr ? ecs_vec_count(&structure->members) : 0;
    const ecs_member_t* members = structure != nullptr ? ecs_vec_first_t(&structure->members, ecs_member_t) : nullptr;
    for (int i = 0; i < count; ++i) {
        const std::string& line = defaults[static_cast<size_t>(i)];
        const size_t space = line.find(' ');
        WriteMember(json, document, component, members[i], space == std::string::npos ? "" : line.substr(space + 1));
    }
    json.EndArray().EndObject();
}

void WriteCommand(JsonWriter& json, const Command& command) {
    const char* const kinds[] = {"query", "change", "view", "file"};
    json.BeginObject().Key("name").Text(command.name).Key("title").Text(command.title).Key("kind").Text(kinds[static_cast<int>(command.kind)]);
    json.Key("description").Text(command.description);
    if (!command.shortcut.empty()) {
        json.Key("shortcut").Text(command.shortcut);
    }
    json.Key("arguments").BeginArray();
    for (const CommandParameter& parameter : command.parameters) {
        json.BeginObject().Key("name").Text(parameter.name).Key("type").Text(parameter.type).Key("required").Bool(parameter.required);
        json.Key("description").Text(parameter.description);
        if (!parameter.initial.empty()) {
            json.Key("default").Text(parameter.initial);
        }
        if (!parameter.choices.empty()) {
            json.Key("values").Texts(parameter.choices);
        }
        if (parameter.minimum < parameter.maximum) {
            json.Key("minimum").Number(parameter.minimum).Key("maximum").Number(parameter.maximum);
        }
        json.EndObject();
    }
    json.EndArray().EndObject();
}

void WriteEntity(JsonWriter& json, EditorDocument& document, flecs::entity entity, bool with_values) {
    json.BeginObject().Key("path").Text(document.GetEntityPath(entity));
    const std::string prefab = document.GetScene().GetPrefab(entity);
    if (!prefab.empty()) {
        json.Key("prefab").Text(prefab);
    }
    if (entity.has<FromPrefab>()) {
        json.Key("made_by_prefab_of").Text(document.GetEntityPath(document.GetScene().GetPrefabRoot(entity)));
    }
    const glm::dvec3 place = document.GetWorldTransform(entity).position;
    json.Key("world_position").BeginArray().Number(place.x).Number(place.y).Number(place.z).EndArray();
    json.Key("components");
    if (with_values) {
        json.BeginObject();
    } else {
        json.BeginArray();
    }
    for (const flecs::entity_t component : document.GetScene().GetComponents()) {
        if (!entity.has(component)) {
            continue;
        }
        const std::string name = ComponentName(document, component);
        if (!with_values) {
            json.Text(name);
            continue;
        }
        json.Key(name).BeginObject();
        for (const std::string& line : document.GetScene().GetComponentLines(entity, component, false)) {
            const size_t space = line.find(' ');
            if (line.size() > name.size() + 1 && line[name.size()] == '.') {
                json.Key(line.substr(name.size() + 1, space - name.size() - 1)).Text(space == std::string::npos ? "" : line.substr(space + 1));
            }
        }
        json.EndObject();
    }
    if (with_values) {
        json.EndObject();
    } else {
        json.EndArray();
    }
    json.EndObject();
}

// A text of lines joined by line breaks, numbered from 1. A text with no line break but the two characters \n
// (typed on a command line, where `poligon editor-command` passes a value as it is) is split there.
std::vector<std::pair<int, std::string>> NumberLines(const std::string& text) {
    std::vector<std::pair<int, std::string>> lines;
    std::string split = text;
    if (split.find('\n') == std::string::npos) {
        for (size_t at = split.find("\\n"); at != std::string::npos; at = split.find("\\n", at + 1)) {
            split.replace(at, 2, "\n");
        }
    }
    std::istringstream stream(split);
    int number = 0;
    for (std::string line; std::getline(stream, line);) {
        lines.emplace_back(++number, line);
    }
    return lines;
}

std::vector<std::string> Names(const std::vector<std::pair<std::string, std::string>>& settings) {
    std::vector<std::string> names;
    for (const auto& [name, value] : settings) {
        names.push_back(name);
    }
    return names;
}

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

const CommandParameter kEntity = Argument("entity", "entity", "the entity's path", false, "the selected one");
const CommandParameter kEntities = Argument("entity", "entities", "paths separated by spaces", false, "the selected ones");
const CommandParameter kObject = Argument("object", "integer", "the number of the thing put by hand, from 0", false, "the selected one");

// Every file with the ending .prefab in the prefabs' folder, as the name commands take.
std::vector<std::string> ListPrefabs(EditorDocument& document) {
    std::vector<std::string> names;
    std::error_code ec;
    if (std::filesystem::is_directory(document.GetPrefabFolder(), ec)) {
        for (const auto& file : std::filesystem::recursive_directory_iterator(document.GetPrefabFolder(), ec)) {
            const std::string name = document.GetPrefabName(file.path().string());
            if (!name.empty()) {
                names.push_back(name);
            }
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool IsPrefabName(const std::string& name) {
    return !name.empty() && name.front() != '/' && name.back() != '/' && name.find("..") == std::string::npos && name.find_first_of(" \\:*?\"<>|#") == std::string::npos;
}

void AddPrefabCommands(EditorCommands& commands) {
    EditorDocument& document = commands.GetDocument();
    using R = CommandResult;
    const CommandParameter change = Argument("change", "text",
                                             "one of prefab.changes without its value: Component.member, Component, without_component NAME, without_child NAME, entity NAME", false, "all");

    commands.Add({"prefab.list", "List prefabs", "Every prefab, what it is a variant of, and how many of it the level has.", CommandKind::Query, {}, "",
                  [&document](CommandCall&, R& result) {
                      JsonWriter json;
                      json.BeginArray();
                      for (const std::string& name : ListPrefabs(document)) {
                          std::ifstream file(std::filesystem::path(document.GetPrefabFolder()) / (name + ".prefab"));
                          std::string base;
                          int depth = 0;
                          for (std::string line; std::getline(file, line);) {
                              std::istringstream words(line);
                              std::string word;
                              std::string value;
                              words >> word >> value;
                              depth += word == "entity" || word == "child" ? 1 : word == "end" ? -1 : 0;
                              if (depth == 1 && word == "prefab") {
                                  base = value;
                              }
                          }
                          int used = 0;
                          for (const flecs::entity entity : document.GetScene().ListEntities(true)) {
                              used += document.GetScene().GetPrefab(entity) == name ? 1 : 0;
                          }
                          json.BeginObject().Key("name").Text(name);
                          if (!base.empty()) {
                              json.Key("variant_of").Text(base);
                          }
                          json.Key("used").Integer(used).EndObject();
                          result.message += (result.message.empty() ? "" : "\n") + name + (base.empty() ? "" : " (variant of " + base + ")") + ", " + std::to_string(used) + " here";
                      }
                      result.data = json.EndArray().GetText();
                  }});
    commands.Add({"prefab.get", "Prefab's text", "A prefab's file.", CommandKind::Query, {Argument("prefab", "text", "the prefab's name", true)}, "", [&document](CommandCall& call, R& result) {
                      const std::string path = (std::filesystem::path(document.GetPrefabFolder()) / (call.Get("prefab") + ".prefab")).string();
                      std::ifstream file(path, std::ios::binary);
                      if (!IsPrefabName(call.Get("prefab")) || !file) {
                          result.Fail("no prefab named \"" + call.Get("prefab") + "\"", ListPrefabs(document));
                          result.error.argument = "prefab";
                          return;
                      }
                      std::ostringstream stream;
                      stream << file.rdbuf();
                      result.message = stream.str();
                      result.data = JsonWriter().BeginObject().Key("path").Text(path).Key("text").Text(stream.str()).EndObject().GetText();
                  }});
    commands.Add({"prefab.changes", "Changes from the prefab", "What is changed of an entity made from a prefab and of what its prefab made: values, components and children taken away, children added. Where it stands is no change.",
                  CommandKind::Query, {kEntity}, "", [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (!GetEntity(document, call, result, entity)) {
                          return;
                      }
                      Scene& scene = document.GetScene();
                      if (!scene.GetPrefabRoot(entity)) {
                          result.Fail(call.Get("entity") + " is not made from a prefab");
                          result.error.argument = "entity";
                          return;
                      }
                      JsonWriter json;
                      json.BeginArray();
                      for (const PrefabChange& one : scene.GetPrefabChanges(entity)) {
                          const std::string path = document.GetEntityPath(one.entity);
                          result.message += (result.message.empty() ? "" : "\n") + path + ": " + one.text;
                          const size_t space = one.text.find(' ');
                          const std::string word = one.text.substr(0, space);
                          json.BeginObject().Key("entity").Text(path);
                          std::string before;
                          if (word.find('.') == std::string::npos) {
                              json.Key("change").Text(one.text);
                          } else {
                              json.Key("change").Text(word).Key("value").Text(space == std::string::npos ? "" : one.text.substr(space + 1));
                              if (scene.GetPrefabValue(one.entity, word, before)) {
                                  json.Key("prefab_value").Text(before);
                              }
                          }
                          json.EndObject();
                      }
                      result.data = json.EndArray().GetText();
                      if (result.message.empty()) {
                          result.message = "nothing of it is changed";
                      }
                  }});
    commands.Add({"prefab.save", "Save as prefab", "Writes an entity with what is under it as a prefab (one made from a prefab: as a variant of it), and makes the entity one made from it. Undo does not take the file back.",
                  CommandKind::Change,
                  {kEntity, Argument("name", "text", "the prefab's name, with folders: props/crate", false, "the entity's"),
                   Argument("overwrite", "bool", "1: also when there is one of that name", false, "0"), Argument("replace", "bool", "0: the entity stays as it is", false, "1")},
                  "", [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (!GetEntity(document, call, result, entity)) {
                          return;
                      }
                      const std::string name = call.Get("name", entity.name().c_str());
                      call.arguments["name"] = name;
                      if (!IsPrefabName(name)) {
                          result.Fail("\"" + name + "\" is no name for a file: letters, digits, _ and - with / between folders");
                          result.error.argument = "name";
                          return;
                      }
                      std::error_code ec;
                      const std::filesystem::path file = std::filesystem::path(document.GetPrefabFolder()) / (name + ".prefab");
                      if (std::filesystem::exists(file, ec) && !call.GetBool("overwrite")) {
                          result.Fail("there is a prefab " + name, {"overwrite=1", "another name"});
                          result.error.argument = "name";
                          return;
                      }
                      std::string error;
                      if (!document.SavePrefab(entity, name, call.GetBool("replace", true), error)) {
                          result.Fail(error);
                          return;
                      }
                      result.message = "wrote " + file.string();
                      result.data = JsonWriter().BeginObject().Key("prefab").Text(name).Key("path").Text(file.string()).EndObject().GetText();
                  }});
    commands.Add({"prefab.apply", "Apply to prefab", "Puts changes of an entity into the file of the prefab it is made from: all made from it have them then. Undo does not take the file back.",
                  CommandKind::Change, {kEntity, change}, "", [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (!GetEntity(document, call, result, entity)) {
                          return;
                      }
                      const flecs::entity root = document.GetScene().GetPrefabRoot(entity);
                      const std::string prefab = root ? document.GetScene().GetPrefab(root) : std::string();
                      std::string error;
                      if (!document.ApplyPrefab(entity, call.Get("change"), error)) {
                          result.Fail(error, {"prefab.changes lists them"});
                          return;
                      }
                      result.message = "wrote " + (std::filesystem::path(document.GetPrefabFolder()) / (prefab + ".prefab")).string();
                  }});
    commands.Add({"prefab.revert", "Revert to prefab", "Takes changes of an entity made from a prefab back; where it stands stays.", CommandKind::Change, {kEntity, change}, "",
                  [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      std::string error;
                      if (GetEntity(document, call, result, entity) && !document.RevertPrefab(entity, call.Get("change"), error)) {
                          result.Fail(error, {"prefab.changes lists them"});
                      }
                  }});
    commands.Add({"prefab.unpack", "Unpack prefab", "Makes entities made from prefabs ordinary ones, saved whole.", CommandKind::Change, {kEntities}, "", [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      for (const flecs::entity entity : entities) {
                          if (document.GetScene().GetPrefabRoot(entity) != entity) {
                              result.Fail(document.GetEntityPath(entity) + " is not made from a prefab itself");
                              result.error.argument = "entity";
                              return;
                          }
                          document.UnpackPrefab(entity);
                      }
                  }});
    commands.Add({"prefab.refresh", "Read prefabs again", "Makes everything made from prefabs anew with the files as they are now (also done by itself when one is changed).", CommandKind::File, {}, "",
                  [&document](CommandCall&, R& result) {
                      std::string error;
                      if (!document.RefreshPrefabs(error)) {
                          result.Fail(error);
                          return;
                      }
                      result.message = "prefabs read again";
                  }});
}

void AddEntityCommands(EditorCommands& commands) {
    EditorDocument& document = commands.GetDocument();
    using R = CommandResult;

    const CommandParameter kStand = Argument("stand", "bool", "1: its lowest point comes to the position, not its middle", false, "0");
    commands.Add({"entity.add", "Add entity", "Adds an empty entity, or one with a model, and selects it.", CommandKind::Change,
                  {Argument("name", "text", "its name; a taken one gets _2, _3", false, "entity"),
                   Argument("parent", "entity", "the entity it is put under", false, "none"),
                   Argument("position", "position", "where, in meters (relative to the parent)", false, "0 0 0"),
                   Argument("model", "text", "a model of the asset list it draws", false, "none"),
                   Argument("sound", "text", "a sound of the asset list it plays", false, "none"), kStand},
                  "", [&document](CommandCall& call, R& result) {
                      flecs::entity parent;
                      if (call.Has("parent") && !call.Get("parent").empty()) {
                          parent = document.FindEntity(call.Get("parent"));
                          if (!parent) {
                              result.Fail("no entity \"" + call.Get("parent") + "\"", EntityPaths(document));
                              result.error.argument = "parent";
                              return;
                          }
                      }
                      const std::string name = call.Get("name", "entity");
                      if (name.empty() || name.find_first_of(" .:/#\"") != std::string::npos) {
                          result.Fail("a name has no space and none of . : / # \"");
                          result.error.argument = "name";
                          return;
                      }
                      const flecs::entity entity = document.AddEntity(name, parent);
                      if (call.Has("position")) {
                          const std::vector<double> at = ReadNumbers(call.Get("position"));
                          document.SetTransform(entity, Transform(glm::dvec3(at[0], at[1], at[2])));
                      }
                      if (call.Has("model") && !SetMember(document, entity, "ModelRenderer.model", call.Get("model"), result)) {
                          result.error.argument = "model";
                          return;
                      }
                      if (call.Has("sound") && !SetMember(document, entity, "SoundSource.sound", call.Get("sound"), result)) {
                          result.error.argument = "sound";
                          return;
                      }
                      if (call.GetBool("stand", false)) {
                          StandOnItsPlace(document, entity);
                      }
                      result.message = "added " + document.GetEntityPath(entity);
                      result.data = JsonWriter().BeginObject().Key("path").Text(document.GetEntityPath(entity)).EndObject().GetText();
                  }});
    commands.Add({"entity.add_prefab", "Add prefab", "Adds an entity made from a prefab and selects it.", CommandKind::Change,
                  {Argument("prefab", "text", "the prefab's name", true), Argument("position", "position", "where, in meters", false, "0 0 0"), kStand}, "",
                  [&document](CommandCall& call, R& result) {
                      Transform place;
                      if (call.Has("position")) {
                          const std::vector<double> at = ReadNumbers(call.Get("position"));
                          place.position = glm::dvec3(at[0], at[1], at[2]);
                      }
                      std::string error;
                      const flecs::entity entity = document.AddPrefab(call.Get("prefab"), place, error);
                      if (!entity) {
                          result.Fail(error);
                          result.error.argument = "prefab";
                          return;
                      }
                      if (call.GetBool("stand", false)) {
                          StandOnItsPlace(document, entity);
                      }
                      result.message = "added " + document.GetEntityPath(entity);
                      result.data = JsonWriter().BeginObject().Key("path").Text(document.GetEntityPath(entity)).EndObject().GetText();
                  }});
    // The selected entities' paths, as a command that made or chose them gives them.
    const auto give_selected = [&document](R& result, const char* what) {
        JsonWriter json;
        json.BeginObject().Key("paths").BeginArray();
        std::string text;
        for (const flecs::entity entity : document.GetSelectedEntities()) {
            json.Text(document.GetEntityPath(entity));
            text += " " + document.GetEntityPath(entity);
        }
        json.EndArray();
        if (document.GetSelection().entity) {
            json.Key("path").Text(document.GetEntityPath(document.GetSelection().entity));
        }
        result.data = json.EndObject().GetText();
        result.message = what + text;
    };
    commands.Add({"entity.delete", "Delete entities", "Deletes entities and what is under them.", CommandKind::Change, {kEntities}, "",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (GetEntities(document, call, result, entities)) {
                          document.SelectEntities(entities);
                          document.DeleteSelection();
                      }
                  }});
    commands.Add({"entity.duplicate", "Duplicate entities", "Copies entities with what is under them, in the same place, and selects the copies.", CommandKind::Change, {kEntities}, "",
                  [&document, give_selected](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (GetEntities(document, call, result, entities)) {
                          document.SelectEntities(entities);
                          document.DuplicateSelection();
                          give_selected(result, "copied to");
                      }
                  }});
    commands.Add({"entity.copy_text", "Entities as text", "Entities with what is under them as text, where they are in the world.", CommandKind::Query, {kEntities}, "",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (GetEntities(document, call, result, entities)) {
                          result.message = document.CopyText(entities);
                          result.data = JsonText(result.message);
                      }
                  }});
    commands.Add({"entity.paste_text", "Paste entities", "Makes entities from text (entity.copy_text) at the top of the level and selects them.", CommandKind::Change,
                  {Argument("text", "text", "entity blocks as in a level file", true), Argument("position", "position", "where the first of them goes, the others with it", false, "where they were")}, "",
                  [&document, give_selected](CommandCall& call, R& result) {
                      std::string error;
                      const std::vector<flecs::entity> made = document.Paste(call.Get("text"), error);
                      if (made.empty()) {
                          result.Fail(error.empty() ? "there are no entities in the text" : error);
                          result.error.argument = "text";
                          return;
                      }
                      if (call.Has("position")) {
                          const std::vector<double> at = ReadNumbers(call.Get("position"));
                          const glm::dvec3 shift = glm::dvec3(at[0], at[1], at[2]) - made[0].get<Transform>().position;
                          for (const flecs::entity entity : made) {
                              Transform transform = entity.get<Transform>();
                              transform.position += shift;
                              document.SetTransform(entity, transform);
                          }
                      }
                      give_selected(result, "pasted");
                  }});
    commands.Add({"entity.move", "Move", "Moves entities by a distance in the world.", CommandKind::Change,
                  {kEntities, Argument("by", "position", "meters along x, y, z", true)}, "", [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      const std::vector<double> by = ReadNumbers(call.Get("by"));
                      std::vector<WorldTransform> places;
                      for (const flecs::entity entity : entities) {
                          places.push_back(document.GetWorldTransform(entity));
                      }
                      for (size_t i = 0; i < entities.size(); ++i) {  // one under another is moved once
                          places[i].position += glm::dvec3(by[0], by[1], by[2]);
                          SetWorldPlace(document, entities[i], places[i]);
                      }
                  }});
    CommandParameter axis = Argument("axis", "text", "about which axis of the world", false, "y");
    axis.choices = {"x", "y", "z"};
    commands.Add({"entity.turn", "Turn", "Turns entities about an axis through the middle of them all.", CommandKind::Change,
                  {kEntities, Argument("degrees", "number", "how far", true), axis}, "", [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      const std::string about = call.Get("axis", "y");
                      const glm::quat turn = glm::angleAxis(glm::radians(static_cast<float>(call.GetNumber("degrees"))),
                                                            glm::vec3(about == "x" ? 1.0f : 0.0f, about == "y" ? 1.0f : 0.0f, about == "z" ? 1.0f : 0.0f));
                      std::vector<WorldTransform> places;
                      glm::dvec3 middle(0.0);
                      for (const flecs::entity entity : entities) {
                          places.push_back(document.GetWorldTransform(entity));
                          middle += places.back().position / static_cast<double>(entities.size());
                      }
                      for (size_t i = 0; i < entities.size(); ++i) {
                          if (entities.size() > 1) {
                              places[i].position = middle + glm::dvec3(turn * glm::vec3(places[i].position - middle));
                          }
                          places[i].rotation = glm::normalize(turn * places[i].rotation);
                          SetWorldPlace(document, entities[i], places[i]);
                      }
                  }});
    commands.Add({"entity.drop", "Put on the ground", "Puts entities, as high as they are, on the highest thing under their middle: the land, or another entity.", CommandKind::Change, {kEntities}, "End",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      // From the lowest up, so that a pile stays one.
                      std::vector<std::pair<double, flecs::entity>> order;
                      for (const flecs::entity entity : entities) {
                          glm::dvec3 low;
                          glm::dvec3 high;
                          document.GetWorldBounds(entity, low, high);
                          order.emplace_back(low.y, entity);
                      }
                      std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                      for (size_t i = 0; i < order.size(); ++i) {
                          std::vector<flecs::entity> above;  // and itself: not what it may stand on
                          for (size_t j = i; j < order.size(); ++j) {
                              above.push_back(order[j].second);
                          }
                          glm::dvec3 low;
                          glm::dvec3 high;
                          document.GetWorldBounds(order[i].second, low, high);
                          WorldTransform place = document.GetWorldTransform(order[i].second);
                          // A character stands by its feet, whatever is drawn of it.
                          const double bottom = order[i].second.has<CharacterController>() ? place.position.y : low.y;
                          const glm::dvec3 from(0.5 * (low.x + high.x), std::max(high.y, place.position.y), 0.5 * (low.z + high.z));
                          const double ground = document.GetGroundHeight(from.x, from.z);
                          const double surface = document.FindSurface(glm::dvec3(from.x, std::max(from.y, ground), from.z), above);
                          place.position.y += surface - bottom;
                          SetWorldPlace(document, order[i].second, place);
                      }
                  }});
    commands.Add({"entity.snap", "Snap to the grid", "Rounds entities' places in the world to a grid, and their turn about the vertical to steps.", CommandKind::Change,
                  {kEntities, Argument("step", "number", "meters", false, "0.5"), Argument("degrees", "number", "steps of the turn; 0: leaves it", false, "0")}, "",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      const double step = call.GetNumber("step", 0.5);
                      const double degrees = call.GetNumber("degrees", 0.0);
                      if (!(step > 0.0) || degrees < 0.0) {
                          result.Fail("a step is above zero");
                          result.error.argument = "step";
                          return;
                      }
                      for (const flecs::entity entity : entities) {
                          WorldTransform place = document.GetWorldTransform(entity);
                          place.position = glm::round(place.position / step) * step;
                          if (degrees > 0.0) {
                              const glm::vec3 ahead = place.GetForward();
                              const double turn = glm::degrees(std::atan2(-static_cast<double>(ahead.x), -static_cast<double>(ahead.z)));
                              const double rounded = std::round(turn / degrees) * degrees;
                              place.rotation = glm::normalize(glm::angleAxis(glm::radians(static_cast<float>(rounded - turn)), glm::vec3(0.0f, 1.0f, 0.0f)) * place.rotation);
                          }
                          SetWorldPlace(document, entity, place);
                      }
                  }});
    commands.Add({"entity.rename", "Rename entity", "Gives an entity another name.", CommandKind::Change,
                  {kEntity, Argument("name", "text", "its new name, free among its siblings, without spaces and . : / #", true)}, "",
                  [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (!GetEntity(document, call, result, entity)) {
                          return;
                      }
                      if (call.Get("name").find_first_of("/#\"") != std::string::npos || !document.Rename(entity, call.Get("name"))) {
                          if (entity.has<FromPrefab>()) {
                              result.Fail("its prefab names it (prefab.open, or prefab.unpack)");
                              return;
                          }
                          result.Fail("\"" + call.Get("name") + "\" is taken by a sibling, is empty, or has a space or one of . : / #");
                          result.error.argument = "name";
                      }
                  }});
    commands.Add({"entity.reparent", "Move under another", "Puts an entity under another (or at the top), where it stays in the world.", CommandKind::Change,
                  {kEntities, Argument("parent", "entity", "the new parent; empty: the top", false, "the top")}, "",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      flecs::entity parent;
                      if (!call.Get("parent").empty()) {
                          parent = document.FindEntity(call.Get("parent"));
                          if (!parent) {
                              result.Fail("no entity \"" + call.Get("parent") + "\"", EntityPaths(document));
                              result.error.argument = "parent";
                              return;
                          }
                      }
                      for (const flecs::entity entity : entities) {
                          if (entity.has<FromPrefab>()) {
                              result.Fail(document.GetEntityPath(entity) + " is part of a prefab (prefab.open, or prefab.unpack)");
                              return;
                          }
                          if (!document.Reparent(entity, parent)) {
                              result.Fail("an entity cannot be put under itself");
                              result.error.argument = "parent";
                              return;
                          }
                      }
                  }});
    commands.Add({"entity.set", "Set member", "Sets one member of a component; the component is added when the entity lacks it.", CommandKind::Change,
                  {kEntities, Argument("member", "text", "Component.member", true), Argument("value", "text", "as in a level file", true)}, "",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (GetEntities(document, call, result, entities)) {
                          for (const flecs::entity entity : entities) {
                              if (!SetMember(document, entity, call.Get("member"), call.Get("value"), result)) {
                                  return;
                              }
                          }
                      }
                  }});
    commands.Add({"entity.place", "Place entity", "Puts an entity somewhere, turned and scaled; what is left out stays.", CommandKind::Change,
                  {kEntity, Argument("position", "position", "meters, relative to its parent"), Argument("rotation", "text", "a quaternion x y z w"),
                   Argument("scale", "position", "in its own axes")},
                  "", [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (!GetEntity(document, call, result, entity)) {
                          return;
                      }
                      for (const char* name : {"position", "rotation", "scale"}) {
                          if (call.Has(name) && !SetMember(document, entity, std::string("Transform.") + name, call.Get(name), result)) {
                              result.error.argument = name;
                              return;
                          }
                      }
                  }});
    commands.Add({"entity.get", "Describe entity", "An entity's place, prefab and every value of its components.", CommandKind::Query, {kEntity}, "",
                  [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (GetEntity(document, call, result, entity)) {
                          JsonWriter json;
                          WriteEntity(json, document, entity, true);
                          result.data = json.GetText();
                          result.message = call.Get("entity") + "\n" + document.GetScene().SaveEntity(entity);
                      }
                  }});
    commands.Add({"entity.list", "List entities", "Every entity with its path, place and components.", CommandKind::Query,
                  {Argument("component", "component", "only those with it", false, "all"), Argument("under", "entity", "only those under it", false, "all")}, "",
                  [&document](CommandCall& call, R& result) {
                      flecs::entity_t component = 0;
                      if (call.Has("component")) {
                          component = FindComponent(document, call.Get("component"));
                          if (component == 0) {
                              result.Fail("no component \"" + call.Get("component") + "\"", ComponentNames(document));
                              result.error.argument = "component";
                              return;
                          }
                      }
                      const std::string under = call.Get("under");
                      JsonWriter json;
                      json.BeginArray();
                      int count = 0;
                      for (const flecs::entity entity : document.GetScene().ListEntities(true)) {
                          const std::string path = document.GetEntityPath(entity);
                          if ((component != 0 && !entity.has(component)) || (!under.empty() && path.rfind(under + "/", 0) != 0)) {
                              continue;
                          }
                          WriteEntity(json, document, entity, false);
                          result.message += (count++ > 0 ? "\n" : "") + path;
                      }
                      json.EndArray();
                      result.data = json.GetText();
                      if (count == 0) {
                          result.message = "no entities";
                      }
                  }});

    const CommandParameter component = Argument("component", "component", "the component's name", true);
    commands.Add({"component.add", "Add component", "Gives entities a component with its default values, and the components it needs; those that have it keep theirs.", CommandKind::Change, {kEntities, component}, "",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      const flecs::entity_t id = FindComponent(document, call.Get("component"));
                      if (id == 0) {
                          result.Fail("no component \"" + call.Get("component") + "\"", ComponentNames(document));
                          result.error.argument = "component";
                      } else if (std::all_of(entities.begin(), entities.end(), [id](flecs::entity entity) { return entity.has(id); })) {
                          result.Fail(call.Get("entity") + " has a " + call.Get("component") + " already");
                      } else {
                          for (const flecs::entity entity : entities) {
                              if (!entity.has(id)) {
                                  document.AddComponent(entity, id);
                              }
                          }
                      }
                  }});
    commands.Add({"component.remove", "Remove component", "Takes a component from entities (not the Transform, nor one another component of the entity needs).", CommandKind::Change, {kEntities, component}, "",
                  [&document](CommandCall& call, R& result) {
                      std::vector<flecs::entity> entities;
                      if (!GetEntities(document, call, result, entities)) {
                          return;
                      }
                      const flecs::entity entity = entities[0];
                      const flecs::entity_t id = FindComponent(document, call.Get("component"));
                      const bool none = std::none_of(entities.begin(), entities.end(), [id](flecs::entity one) { return id != 0 && one.has(id); });
                      if (none || call.Get("component") == "Transform") {
                          std::vector<std::string> has;
                          for (const flecs::entity_t other : document.GetScene().GetComponents()) {
                              if (entity.has(other) && ComponentName(document, other) != "Transform") {
                                  has.push_back(ComponentName(document, other));
                              }
                          }
                          result.Fail(call.Get("component") == "Transform" ? "every entity has a Transform" : call.Get("entity") + " has no " + call.Get("component"), has);
                          result.error.argument = "component";
                      } else {
                          for (const flecs::entity one : entities) {
                              const std::vector<std::string> needing = document.GetScene().FindComponentsNeeding(one, call.Get("component"));
                              if (one.has(id) && !needing.empty()) {
                                  result.Fail(needing[0] + " of " + document.GetEntityPath(one) + " needs it: remove that first");
                                  result.error.argument = "component";
                                  return;
                              }
                          }
                          for (const flecs::entity one : entities) {
                              if (one.has(id)) {
                                  document.RemoveComponent(one, id);
                              }
                          }
                      }
                  }});
}

// --- Questions about the scene, in numbers ---

void WritePosition(JsonWriter& json, const char* key, const glm::dvec3& value) {
    json.Key(key).BeginArray().Number(value.x).Number(value.y).Number(value.z).EndArray();
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

void AddQuestionCommands(EditorCommands& commands) {
    EditorDocument& document = commands.GetDocument();
    using R = CommandResult;
    commands.Add({"entity.find", "Find entities", "Entities whose name, prefab, components or values hold a text.", CommandKind::Query,
                  {Argument("text", "text", "what to look for, letters large or small", true)}, "", [&document](CommandCall& call, R& result) {
                      JsonWriter json;
                      json.BeginArray();
                      int count = 0;
                      for (const flecs::entity entity : FindEntities(document, call.Get("text"))) {
                          json.Text(document.GetEntityPath(entity));
                          result.message += (count++ > 0 ? "\n" : "") + document.GetEntityPath(entity);
                      }
                      result.data = json.EndArray().GetText();
                      if (count == 0) {
                          result.message = "none";
                      }
                  }});
    commands.Add({"entity.bounds", "Size", "The box around an entity with what is under it, in the world, and how high it is above the ground.", CommandKind::Query, {kEntity}, "",
                  [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (!GetEntity(document, call, result, entity)) {
                          return;
                      }
                      glm::dvec3 low;
                      glm::dvec3 high;
                      const bool drawn = document.GetWorldBounds(entity, low, high);
                      const glm::dvec3 place = document.GetWorldTransform(entity).position;
                      JsonWriter json;
                      json.BeginObject().Key("drawn").Bool(drawn);
                      WritePosition(json, "low", low);
                      WritePosition(json, "high", high);
                      WritePosition(json, "size", high - low);
                      json.Key("above_ground").Number(low.y - document.GetGroundHeight(place.x, place.z)).EndObject();
                      result.data = json.GetText();
                      result.message = "from " + FormatPosition(low) + " to " + FormatPosition(high);
                  }});
    commands.Add({"entity.distance", "Distance", "How far two entities are from each other: their places, and the boxes around them.", CommandKind::Query,
                  {kEntity, Argument("other", "entity", "the other's path", true)}, "", [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (!GetEntity(document, call, result, entity)) {
                          return;
                      }
                      const flecs::entity other = document.FindEntity(call.Get("other"));
                      if (!other) {
                          result.Fail("no entity \"" + call.Get("other") + "\"", EntityPaths(document));
                          result.error.argument = "other";
                          return;
                      }
                      glm::dvec3 low[2];
                      glm::dvec3 high[2];
                      document.GetWorldBounds(entity, low[0], high[0]);
                      document.GetWorldBounds(other, low[1], high[1]);
                      const glm::dvec3 gap = glm::max(glm::dvec3(0.0), glm::max(low[0] - high[1], low[1] - high[0]));
                      const double places = glm::length(document.GetWorldTransform(entity).position - document.GetWorldTransform(other).position);
                      result.data = JsonWriter().BeginObject().Key("places").Number(places).Key("boxes").Number(glm::length(gap)).EndObject().GetText();
                      result.message = FormatNumber(places) + " m between their places, " + FormatNumber(glm::length(gap)) + " m between their boxes";
                  }});
    commands.Add({"scene.near", "What is near", "Entities within a distance of a place, the nearest first.", CommandKind::Query,
                  {Argument("position", "position", "where", true), Argument("radius", "number", "meters", false, "10"),
                   Argument("component", "component", "only those with it", false, "all")},
                  "", [&document](CommandCall& call, R& result) {
                      flecs::entity_t component = 0;
                      if (call.Has("component")) {
                          component = FindComponent(document, call.Get("component"));
                          if (component == 0) {
                              result.Fail("no component \"" + call.Get("component") + "\"", ComponentNames(document));
                              result.error.argument = "component";
                              return;
                          }
                      }
                      const std::vector<double> at = ReadNumbers(call.Get("position"));
                      const double radius = call.GetNumber("radius", 10.0);
                      std::vector<std::pair<double, std::string>> found;
                      for (const flecs::entity entity : document.GetScene().ListEntities(true)) {
                          const double distance = glm::length(document.GetWorldTransform(entity).position - glm::dvec3(at[0], at[1], at[2]));
                          if (distance <= radius && (component == 0 || entity.has(component))) {
                              found.emplace_back(distance, document.GetEntityPath(entity));
                          }
                      }
                      std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                      JsonWriter json;
                      json.BeginArray();
                      for (const auto& [distance, path] : found) {
                          json.BeginObject().Key("entity").Text(path).Key("distance").Number(distance).EndObject();
                          result.message += (result.message.empty() ? "" : "\n") + path + "  " + FormatNumber(distance) + " m";
                      }
                      result.data = json.EndArray().GetText();
                      if (found.empty()) {
                          result.message = "nothing";
                      }
                  }});
    commands.Add({"scene.ray", "What a ray hits", "The first entity or thing put by hand a ray meets (by the boxes around them).", CommandKind::Query,
                  {Argument("from", "position", "where it begins", true), Argument("direction", "position", "where it goes", true)}, "", [&document](CommandCall& call, R& result) {
                      const std::vector<double> from = ReadNumbers(call.Get("from"));
                      const std::vector<double> direction = ReadNumbers(call.Get("direction"));
                      const glm::dvec3 along(direction[0], direction[1], direction[2]);
                      if (!(glm::length(along) > 0.0)) {
                          result.Fail("a direction is not zero");
                          result.error.argument = "direction";
                          return;
                      }
                      EditorRay ray;
                      ray.origin = glm::dvec3(from[0], from[1], from[2]);
                      ray.direction = glm::vec3(glm::normalize(along));
                      const EditorSelection hit = document.Pick(ray);
                      JsonWriter json;
                      json.BeginObject();
                      result.message = "nothing";
                      if (hit.entity) {
                          json.Key("entity").Text(document.GetEntityPath(hit.entity));
                          result.message = document.GetEntityPath(hit.entity);
                      } else if (hit.object >= 0) {
                          json.Key("object").Integer(hit.object);
                          result.message = "thing " + std::to_string(hit.object);
                      }
                      result.data = json.EndObject().GetText();
                  }});
    commands.Add({"scene.ground", "Ground height", "How high the land is at a place (0 without one), and the highest thing there.", CommandKind::Query,
                  {Argument("x", "number", "meters", true), Argument("z", "number", "meters", true)}, "", [&document](CommandCall& call, R& result) {
                      const double x = call.GetNumber("x");
                      const double z = call.GetNumber("z");
                      const double ground = document.GetGroundHeight(x, z);
                      // From just above everything: a ray from far up would lose its millimeters.
                      double above = ground;
                      for (const flecs::entity root : document.GetScene().GetRoots()) {
                          glm::dvec3 low;
                          glm::dvec3 high;
                          document.GetWorldBounds(root, low, high);
                          above = std::max(above, high.y);
                      }
                      const double top = document.FindSurface(glm::dvec3(x, above + 1.0, z), {});
                      result.data = JsonWriter().BeginObject().Key("ground").Number(ground).Key("highest").Number(top).EndObject().GetText();
                      result.message = "the ground is at " + FormatNumber(ground) + ", the highest thing at " + FormatNumber(top);
                  }});
    commands.Add({"scene.statistics", "Scene in numbers", "How many entities have each component, and the box around them all.", CommandKind::Query, {}, "", [&document](CommandCall&, R& result) {
                      const std::vector<flecs::entity> entities = document.GetScene().ListEntities(true);
                      JsonWriter json;
                      json.BeginObject().Key("entities").Integer(static_cast<long long>(entities.size())).Key("objects").Integer(static_cast<long long>(document.GetLevel().objects.size()));
                      json.Key("components").BeginObject();
                      result.message = std::to_string(entities.size()) + " entities";
                      for (const flecs::entity_t component : document.GetScene().GetComponents()) {
                          const long long count = std::count_if(entities.begin(), entities.end(), [component](flecs::entity entity) { return entity.has(component); });
                          if (count > 0) {
                              json.Key(ComponentName(document, component)).Integer(count);
                              result.message += "\n" + std::to_string(count) + " " + ComponentName(document, component);
                          }
                      }
                      json.EndObject();
                      glm::dvec3 low(0.0);
                      glm::dvec3 high(0.0);
                      bool first = true;
                      for (const flecs::entity root : document.GetScene().GetRoots()) {
                          glm::dvec3 a;
                          glm::dvec3 b;
                          document.GetWorldBounds(root, a, b);
                          low = first ? a : glm::min(low, a);
                          high = first ? b : glm::max(high, b);
                          first = false;
                      }
                      WritePosition(json, "low", low);
                      WritePosition(json, "high", high);
                      result.data = json.EndObject().GetText();
                  }});
}

void AddObjectCommands(EditorCommands& commands) {
    EditorDocument& document = commands.GetDocument();
    using R = CommandResult;
    const std::vector<CommandParameter> place = {Argument("x", "number", "meters on the map"), Argument("z", "number", "meters on the map"),
                                                 Argument("turn", "number", "degrees about the vertical"), Argument("scale", "number", "size")};
    const auto set = [](const CommandCall& call, LevelObject& object, R& result) {
        object.position.x = call.GetNumber("x", object.position.x);
        object.position.y = call.GetNumber("z", object.position.y);
        object.turn_degrees = static_cast<float>(call.GetNumber("turn", static_cast<double>(object.turn_degrees)));
        object.scale = static_cast<float>(call.GetNumber("scale", static_cast<double>(object.scale)));
        if (!(object.scale > 0.0f)) {
            result.Fail("a scale is above zero");
            result.error.argument = "scale";
        }
    };
    std::vector<CommandParameter> add = place;
    add.insert(add.begin(), Argument("asset", "text", "a model of the asset list", true));
    commands.Add({"object.add", "Add thing by hand", "Adds a thing put by hand (a model that never moves and is no entity) and selects it.", CommandKind::Change, add, "",
                  [&document, set](CommandCall& call, R& result) {
                      LevelObject object;
                      object.asset = call.Get("asset");
                      if (object.asset.empty() || object.asset.find_first_of(" \t#") != std::string::npos) {
                          result.Fail("\"" + object.asset + "\" is not a model's name");
                          result.error.argument = "asset";
                          return;
                      }
                      set(call, object, result);
                      if (result.ok) {
                          const int index = document.AddObject(object);
                          result.message = "added thing " + std::to_string(index);
                          result.data = JsonWriter().BeginObject().Key("object").Integer(index).EndObject().GetText();
                      }
                  }});
    std::vector<CommandParameter> change = place;
    change.insert(change.begin(), kObject);
    commands.Add({"object.set", "Place thing by hand", "Moves, turns or scales a thing put by hand; what is left out stays.", CommandKind::Change, change, "",
                  [&document, set](CommandCall& call, R& result) {
                      int index = 0;
                      if (!GetObject(document, call, result, index)) {
                          return;
                      }
                      LevelObject object = document.GetLevel().objects[static_cast<size_t>(index)];
                      set(call, object, result);
                      if (result.ok) {
                          document.SetObject(index, object);
                      }
                  }});
    commands.Add({"object.delete", "Delete thing by hand", "Deletes a thing put by hand.", CommandKind::Change, {kObject}, "", [&document](CommandCall& call, R& result) {
                      int index = 0;
                      if (GetObject(document, call, result, index)) {
                          document.SelectObject(index);
                          document.DeleteSelection();
                      }
                  }});
    commands.Add({"object.duplicate", "Duplicate thing by hand", "Copies a thing put by hand, 1 m beside, and selects the copy.", CommandKind::Change, {kObject}, "",
                  [&document](CommandCall& call, R& result) {
                      int index = 0;
                      if (GetObject(document, call, result, index)) {
                          document.SelectObject(index);
                          document.DuplicateSelection();
                      }
                  }});
    commands.Add({"object.list", "List things by hand", "Every thing put by hand with its place.", CommandKind::Query, {}, "", [&document](CommandCall&, R& result) {
                      JsonWriter json;
                      json.BeginArray();
                      int index = 0;
                      for (const LevelObject& object : document.GetLevel().objects) {
                          const glm::dvec3 at = document.GetObjectTransform(index).position;
                          json.BeginObject().Key("object").Integer(index).Key("asset").Text(object.asset);
                          json.Key("world_position").BeginArray().Number(at.x).Number(at.y).Number(at.z).EndArray();
                          json.Key("turn").Number(static_cast<double>(object.turn_degrees)).Key("scale").Number(static_cast<double>(object.scale)).EndObject();
                          result.message += (index > 0 ? "\n" : "") + std::to_string(index) + "  " + object.asset + "  " + FormatPosition(at);
                          ++index;
                      }
                      json.EndArray();
                      result.data = json.GetText();
                      if (index == 0) {
                          result.message = "nothing put by hand";
                      }
                  }});
}

void AddSelectionCommands(EditorCommands& commands) {
    EditorDocument& document = commands.GetDocument();
    using R = CommandResult;
    commands.Add({"selection.set", "Select", "Selects entities, or a thing put by hand.", CommandKind::View,
                  {Argument("entity", "entities", "paths separated by spaces"), Argument("object", "integer", "the number of a thing put by hand")}, "",
                  [&document](CommandCall& call, R& result) {
                      if (call.Has("entity") == call.Has("object")) {
                          result.Fail("give entity or object", {"entity", "object"});
                          return;
                      }
                      if (call.Has("entity")) {
                          std::vector<flecs::entity> entities;
                          if (GetEntities(document, call, result, entities)) {
                              document.SelectEntities(entities);
                          }
                      } else {
                          int index = 0;
                          if (GetObject(document, call, result, index)) {
                              document.SelectObject(index);
                          }
                      }
                  }});
    commands.Add({"selection.toggle", "Select too", "Selects an entity besides those that are, or not any more.", CommandKind::View,
                  {Argument("entity", "entity", "the entity's path", true)}, "", [&document](CommandCall& call, R& result) {
                      flecs::entity entity;
                      if (GetEntity(document, call, result, entity)) {
                          document.ToggleSelection(entity);
                      }
                  }});
    commands.Add({"selection.all", "Select all", "Selects every entity at the top of the level.", CommandKind::View, {}, "Ctrl+A",
                  [&document](CommandCall&, R&) { document.SelectEntities(document.GetScene().GetRoots()); }});
    commands.Add({"selection.clear", "Select nothing", "Selects nothing.", CommandKind::View, {}, "Escape", [&document](CommandCall&, R&) { document.ClearSelection(); }});
    commands.Add({"selection.get", "What is selected", "The selected entity's path, or the thing's number.", CommandKind::Query, {}, "", [&document](CommandCall&, R& result) {
                      const EditorSelection& selection = document.GetSelection();
                      JsonWriter json;
                      json.BeginObject();
                      if (selection.entity && selection.entity.is_alive()) {
                          json.Key("entity").Text(document.GetEntityPath(selection.entity)).Key("entities").BeginArray();
                          for (const flecs::entity entity : document.GetSelectedEntities()) {
                              json.Text(document.GetEntityPath(entity));
                              result.message += (result.message.empty() ? "" : " ") + document.GetEntityPath(entity);
                          }
                          json.EndArray();
                      } else if (selection.object >= 0) {
                          json.Key("object").Integer(selection.object);
                          result.message = "thing " + std::to_string(selection.object);
                      } else {
                          result.message = "nothing";
                      }
                      result.data = json.EndObject().GetText();
                  }});
    commands.Add({"selection.delete", "Delete", "Deletes what is selected.", CommandKind::Change, {}, "Delete", [&document, &commands](CommandCall& call, R& result) {
                      const bool entity = static_cast<bool>(document.GetSelection().entity);
                      if (document.GetSelection().IsEmpty()) {
                          result.Fail("nothing is selected");
                          return;
                      }
                      call.name = entity ? "entity.delete" : "object.delete";  // recorded as what it does
                      commands.Find(call.name)->run(call, result);
                  }});
    commands.Add({"selection.duplicate", "Duplicate", "Copies what is selected and selects the copy.", CommandKind::Change, {}, "Ctrl+D",
                  [&document, &commands](CommandCall& call, R& result) {
                      if (document.GetSelection().IsEmpty()) {
                          result.Fail("nothing is selected");
                          return;
                      }
                      call.name = document.GetSelection().entity ? "entity.duplicate" : "object.duplicate";
                      commands.Find(call.name)->run(call, result);
                  }});
}

void AddHistoryCommands(EditorCommands& commands, std::map<std::string, int>& series_number) {
    EditorDocument& document = commands.GetDocument();
    using R = CommandResult;
    const auto steps = Argument("steps", "integer", "how many steps", false, "the newest series");
    const auto move = [&document, &commands](CommandCall& call, R& result, bool undo) {
        if (document.IsChanging()) {
            result.Fail("a person is changing something just now");
            return;
        }
        const size_t there = undo ? document.GetHistory().size() : document.GetRedoHistory().size();
        const int count = call.Has("steps") ? static_cast<int>(call.GetNumber("steps")) : undo ? document.CountUndoSeries() : document.CountRedoSeries();
        if (count <= 0 || static_cast<size_t>(count) > there) {
            result.Fail(there == 0 ? (undo ? "nothing to undo" : "nothing to do again") : "there are fewer steps", {"1 to " + std::to_string(there)});
            return;
        }
        const std::string before = document.GetLevelText();
        const bool moved = undo ? document.UndoSteps(count) : document.RedoSteps(count);
        if (!moved) {
            result.Fail("could not");
            return;
        }
        result.changes = DiffLevels(before, document.GetLevelText());
        call.arguments["steps"] = std::to_string(count);
        result.message = std::to_string(count) + (count == 1 ? " step" : " steps") + (undo ? " taken back" : " done again");
    };
    commands.Add({"history.undo", "Undo", "Takes back the newest step, or all of its series (what one author did in a row).", CommandKind::View, {steps}, "Ctrl+Z",
                  [move](CommandCall& call, R& result) { move(call, result, true); }});
    commands.Add({"history.redo", "Redo", "Does the taken back steps again.", CommandKind::View, {steps}, "Ctrl+Y",
                  [move](CommandCall& call, R& result) { move(call, result, false); }});
    commands.Add({"history.list", "History", "The steps that can be undone, oldest first, and done again, with who made them.", CommandKind::Query, {}, "",
                  [&document](CommandCall&, R& result) {
                      JsonWriter json;
                      json.BeginObject();
                      const auto write = [&](const char* key, const std::vector<EditorStep>& list) {
                          json.Key(key).BeginArray();
                          for (const EditorStep& step : list) {
                              json.BeginObject().Key("author").Text(step.author).Key("series").Text(step.series).Key("command").Text(step.label).EndObject();
                              result.message += (result.message.empty() ? "" : "\n") + step.author + (std::string(key) == "redo" ? " (taken back)" : "") + ": " + step.label;
                          }
                          json.EndArray();
                      };
                      write("undo", document.GetHistory());
                      write("redo", document.GetRedoHistory());
                      result.data = json.EndObject().GetText();
                  }});
    commands.Add({"history.new_series", "New series", "What this author does next is undone apart from what they did before.", CommandKind::View, {}, "",
                  [&series_number](CommandCall& call, R&) {
                      int& number = series_number[call.author];
                      number = std::max(number, 1) + 1;
                  }});
    commands.Add({"history.save_commands", "Save commands", "Writes the commands that changed the level since it was opened; run as a script they give the same level.", CommandKind::File,
                  {Argument("path", "path", "the script's file", true)}, "", [&commands](CommandCall& call, R& result) {
                      std::ofstream file(call.Get("path"), std::ios::binary);
                      file << "poligon-commands 1\n";
                      bool complete = true;
                      const std::vector<std::string> record = commands.GetRecord(complete);
                      for (const std::string& line : record) {
                          file << line << "\n";
                      }
                      file.flush();
                      if (!file) {
                          result.Fail("cannot write " + call.Get("path"));
                          result.error.argument = "path";
                          return;
                      }
                      result.message = std::to_string(record.size()) + " commands written to " + call.Get("path");
                      if (!complete) {
                          result.message += " (some steps were not made by commands and are missing)";
                      }
                  }});
}

void AddLandCommands(EditorCommands& commands) {
    EditorDocument& document = commands.GetDocument();
    using R = CommandResult;
    commands.Add({"terrain.set", "Terrain setting", "Sets one setting of the terrain generator (shown after land.build).", CommandKind::Change,
                  {Argument("name", "text", "the setting", true), Argument("value", "text", "its value", true)}, "", [&document](CommandCall& call, R& result) {
                      const std::vector<std::string> names = Names(GetTerrainGeneratorSettings(document.GetLevel().terrain));
                      if (std::find(names.begin(), names.end(), call.Get("name")) == names.end()) {
                          result.Fail("no terrain setting \"" + call.Get("name") + "\"", names);
                          result.error.argument = "name";
                          return;
                      }
                      std::string error;
                      if (!document.SetTerrainSetting(call.Get("name"), call.Get("value"), error)) {
                          result.Fail(error);
                          result.error.argument = "value";
                      }
                  }});
    commands.Add({"land.source", "Land's source", "Where the land comes from: a height map (flat, from a file, with masks and water) or the terrain generator.",
                  CommandKind::Change, {Argument("kind", "text", "heights or generator", true)}, "", [&document](CommandCall& call, R& result) {
                      const std::string kind = call.Get("kind");
                      if (kind != "heights" && kind != "generator") {
                          result.Fail("a land comes from \"heights\" or \"generator\"", {"heights", "generator"});
                          result.error.argument = "kind";
                          return;
                      }
                      document.SetLandSource(kind == "heights" ? LevelLandSource::Heights : LevelLandSource::Generator);
                  }});
    commands.Add({"land.set", "Land setting", "Sets one setting of a land from heights (land.NAME of the level file: size, height, spacing, map_spacing, heights, scale, "
                  "offset, raw, map, water_mask, water, water_depth, water_shore; and of any land its color: color, color_tile FILE X0 Z0 X1 Z1, color_spacing, "
                  "color_background); built by land.build.",
                  CommandKind::Change, {Argument("name", "text", "the setting", true), Argument("value", "text", "its values, as in the file; empty takes a file away")}, "",
                  [&document](CommandCall& call, R& result) {
                      std::string error;
                      if (!document.SetLandSetting(call.Get("name"), call.Get("value"), error)) {
                          result.Fail(error);
                          result.error.argument = "value";
                      }
                  }});
    // A file given to an import: relative to the level's folder when it lies under it, so that the level moves with its files.
    const auto level_file = [&document](const std::string& given) {
        const std::filesystem::path level_folder = std::filesystem::path(document.GetPath()).parent_path();
        std::error_code ec;
        const std::filesystem::path absolute = std::filesystem::absolute(given, ec).lexically_normal();
        const std::filesystem::path relative = level_folder.empty() ? std::filesystem::path() : absolute.lexically_relative(level_folder);
        return relative.empty() || relative.native().rfind(L"..", 0) == 0 ? absolute.generic_string() : relative.generic_string();
    };
    const auto exists = [](const std::string& path, R& result, const char* argument) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) {
            result.Fail("there is no file " + path);
            result.error.argument = argument;
            return false;
        }
        return true;
    };
    commands.Add({"land.import_heights", "Import heights", "The land's heights from a file: 16- or 8-bit PNG, TIFF (one channel, uncompressed) or raw; the land then comes from heights. "
                  "Built by land.build.",
                  CommandKind::Change,
                  {Argument("file", "path", "the file", true), Argument("spacing", "number", "meters between its points", false, "1"),
                   Argument("scale", "number", "meters per unit of the file", false, "1"), Argument("offset", "number", "meters added", false, "0"),
                   Argument("raw", "text", "a raw file's points along x and z and its format (u16 or f32)", false, "a square of u16")},
                  "", [&document, level_file, exists](CommandCall& call, R& result) {
                      if (!exists(call.Get("file"), result, "file")) {
                          return;
                      }
                      std::string error;
                      const bool good = document.SetLandSetting("heights", level_file(call.Get("file")), error) &&
                                        document.SetLandSetting("spacing", call.Get("spacing", "1"), error) &&
                                        document.SetLandSetting("scale", call.Get("scale", "1"), error) &&
                                        document.SetLandSetting("offset", call.Get("offset", "0"), error) &&
                                        (!call.Has("raw") || document.SetLandSetting("raw", call.Get("raw"), error));
                      if (!good) {
                          result.Fail(error);
                          return;
                      }
                      document.SetLandSource(LevelLandSource::Heights);
                  }});
    commands.Add({"land.import_map", "Import a map", "A named map of the land from a picture's brightness (0 to 1 over the whole land): rules ask for it by \"map NAME low high fade\". "
                  "Built by land.build.",
                  CommandKind::Change, {Argument("name", "text", "the map's name, as rules ask for it", true), Argument("file", "path", "the picture", true)}, "",
                  [&document, level_file, exists](CommandCall& call, R& result) {
                      if (!exists(call.Get("file"), result, "file")) {
                          return;
                      }
                      std::string error;
                      if (!document.SetLandSetting("map", call.Get("name") + " " + level_file(call.Get("file")), error)) {
                          result.Fail(error);
                          result.error.argument = "name";
                      }
                  }});
    commands.Add({"land.import_water", "Import water", "Water from a mask (brighter than half) or from shapes (\"poligon-water 1\", docs: land_import.h): its level from its shore, "
                  "the ground under it dug down. Built by land.build.",
                  CommandKind::Change,
                  {Argument("mask", "path", "a picture"), Argument("shapes", "path", "a file of shapes"), Argument("depth", "number", "meters dug in the middle", false, "2"),
                   Argument("shore", "number", "meters over which it deepens", false, "6")},
                  "", [&document, level_file, exists](CommandCall& call, R& result) {
                      if (!call.Has("mask") && !call.Has("shapes")) {
                          result.Fail("give a mask or shapes");
                          return;
                      }
                      for (const char* argument : {"mask", "shapes"}) {
                          if (call.Has(argument) && !exists(call.Get(argument), result, argument)) {
                              return;
                          }
                      }
                      std::string error;
                      const bool good = (!call.Has("mask") || document.SetLandSetting("water_mask", level_file(call.Get("mask")), error)) &&
                                        (!call.Has("shapes") || document.SetLandSetting("water", level_file(call.Get("shapes")), error)) &&
                                        document.SetLandSetting("water_depth", call.Get("depth", "2"), error) &&
                                        document.SetLandSetting("water_shore", call.Get("shore", "6"), error);
                      if (!good) {
                          result.Fail(error);
                      }
                  }});
    commands.Add({"water.set", "Water setting", "Sets one setting of the lakes' look.", CommandKind::Change,
                  {Argument("name", "text", "the setting", true), Argument("value", "text", "its value or values", true)}, "", [&document](CommandCall& call, R& result) {
                      const std::vector<std::string> names = Names(GetWaterMaterialSettings(document.GetLevel().water));
                      if (std::find(names.begin(), names.end(), call.Get("name")) == names.end()) {
                          result.Fail("no water setting \"" + call.Get("name") + "\"", names);
                          result.error.argument = "name";
                          return;
                      }
                      std::string error;
                      if (!document.SetWaterSetting(call.Get("name"), call.Get("value"), error)) {
                          result.Fail(error);
                          result.error.argument = "value";
                      }
                  }});
    commands.Add({"world.set", "Land's name and patches", "Names the level's cooked land (empty: no land) and sets its patches.", CommandKind::Change,
                  {Argument("name", "text", "the land's name"), Argument("patch_size", "number", "meters"), Argument("background_spacing", "number", "meters")}, "",
                  [&document](CommandCall& call, R& result) {
                      const Level& level = document.GetLevel();
                      std::string error;
                      if (!document.SetWorldSettings(call.Get("name", level.world), call.GetNumber("patch_size", level.world_patch_size),
                                                     static_cast<float>(call.GetNumber("background_spacing", static_cast<double>(level.world_background_spacing))), error)) {
                          result.Fail(error);
                      }
                  }});
    commands.Add({"level.set_start", "Player's start", "Where the player starts.", CommandKind::Change,
                  {Argument("at_lake", "bool", "1: above the largest lake", false, "0"), Argument("x", "number", "meters, in the world"), Argument("z", "number", "meters, in the world"),
                   Argument("turn", "number", "degrees")},
                  "", [&document](CommandCall& call, R&) {
                      const Level& level = document.GetLevel();
                      document.SetPlayerStart(call.GetBool("at_lake"), glm::dvec2(call.GetNumber("x", level.start_position.x), call.GetNumber("z", level.start_position.y)),
                                              static_cast<float>(call.GetNumber("turn", static_cast<double>(level.start_turn_degrees))));
                  }});
    const auto refused = [](R& result, const std::string& error) {
        result.Fail(error);
        result.error.argument = "lines";
        const size_t at = error.find("line ");
        result.error.line = at == std::string::npos ? 0 : std::atoi(error.c_str() + at + 5);
    };
    const auto lines = Argument("lines", "text", "the blocks as in a level file, lines joined by \\n", true);
    commands.Add({"ground.set_layers", "Ground layers", "Replaces all ground layers (shown after land.build).", CommandKind::Change, {lines}, "",
                  [&document, refused](CommandCall& call, R& result) {
                      std::vector<GroundLayer> layers;
                      std::string error;
                      if (!ParseGroundLayers(NumberLines(call.Get("lines")), layers, error) || !document.SetGroundLayers(layers, error)) {
                          refused(result, error);
                      }
                  }});
    commands.Add({"plants.set_rules", "Plant rules", "Replaces all plant and cover rules.", CommandKind::Change, {lines}, "",
                  [&document, refused](CommandCall& call, R& result) {
                      std::vector<PlantRule> rules;
                      std::string error;
                      if (!ParsePlantRules(NumberLines(call.Get("lines")), rules, error) || !document.SetPlantRules(rules, error)) {
                          refused(result, error);
                      }
                  }});
    commands.Add({"land.get", "Land settings", "Every setting of the terrain, the water, the ground layers and the plant rules.", CommandKind::Query, {}, "",
                  [&document](CommandCall&, R& result) {
                      const Level& level = document.GetLevel();
                      JsonWriter json;
                      json.BeginObject().Key("world").Text(level.world).Key("patch_size").Number(level.world_patch_size);
                      json.Key("source").Text(level.land_source == LevelLandSource::Heights ? "heights" : "generator");
                      json.Key("land").BeginObject();
                      for (const auto& [name, value] : GetLevelLandSettings(level.land)) {
                          json.Key(name).Text(value);
                      }
                      json.EndObject();
                      json.Key("background_spacing").Number(static_cast<double>(level.world_background_spacing));
                      json.Key("origin").BeginArray().Number(level.world_origin.x).Number(level.world_origin.y).Number(level.world_origin.z).EndArray();
                      json.Key("start").BeginObject().Key("at_lake").Bool(level.start_at_lake).Key("x").Number(level.start_position.x);
                      json.Key("z").Number(level.start_position.y).Key("turn").Number(static_cast<double>(level.start_turn_degrees)).EndObject();
                      for (const auto& [key, settings] : {std::make_pair("terrain", GetTerrainGeneratorSettings(level.terrain)),
                                                          std::make_pair("water", GetWaterMaterialSettings(level.water))}) {
                          json.Key(key).BeginObject();
                          for (const auto& [name, value] : settings) {
                              json.Key(name).Text(value);
                          }
                          json.EndObject();
                      }
                      json.Key("ground_layers").Texts(WriteGroundLayers(document.GetGroundLayers()));
                      json.Key("plant_rules").Texts(WritePlantRules(document.GetPlantRules())).EndObject();
                      result.data = json.GetText();
                  }});
}

} // namespace

std::vector<flecs::entity> FindEntities(EditorDocument& document, const std::string& text) {
    std::vector<flecs::entity> found;
    const std::string wanted = Lower(text);
    for (const flecs::entity entity : document.GetScene().ListEntities(true)) {
        bool holds = Lower(entity.name().c_str()).find(wanted) != std::string::npos || Lower(document.GetScene().GetPrefab(entity)).find(wanted) != std::string::npos;
        for (const flecs::entity_t component : document.GetScene().GetComponents()) {
            if (holds || !entity.has(component)) {
                continue;
            }
            if (Lower(ComponentName(document, component)).find(wanted) != std::string::npos) {
                holds = true;
                continue;
            }
            // Values, not the members' names, which every entity of a kind has.
            for (const std::string& line : document.GetScene().GetComponentLines(entity, component, true)) {
                const size_t space = line.find(' ');
                holds = holds || (space != std::string::npos && Lower(line.substr(space)).find(wanted) != std::string::npos);
            }
        }
        if (holds) {
            found.push_back(entity);
        }
    }
    return found;
}

void AddDocumentCommands(EditorCommands& commands, std::map<std::string, int>& series_number) {
    EditorDocument& document = commands.GetDocument();
    commands.Add({"describe", "Describe", "Lists commands and components, or one of them: arguments, members, ranges, what they are.", CommandKind::Query,
                  {Argument("name", "text", "a command, a beginning of commands (\"entity.\"), a component or Component.member", false, "everything")}, "",
                  [&commands, &document](CommandCall& call, CommandResult& result) {
                      const std::string name = call.Get("name");
                      JsonWriter json;
                      json.BeginObject().Key("commands").BeginArray();
                      bool found = false;
                      for (const Command& command : commands.GetCommands()) {
                          if (name.empty() || command.name == name || (name.back() == '.' && command.name.rfind(name, 0) == 0)) {
                              WriteCommand(json, command);
                              result.message += (result.message.empty() ? "" : "\n") + command.name;
                              for (const CommandParameter& parameter : command.parameters) {
                                  result.message += parameter.required ? " " + parameter.name + "=" : " [" + parameter.name + "=]";
                              }
                              result.message += "  -  " + command.description;
                              found = true;
                          }
                      }
                      json.EndArray().Key("components").BeginArray();
                      const std::string component_name = name.substr(0, name.find('.'));
                      for (const flecs::entity_t component : document.GetScene().GetComponents()) {
                          const std::string own = ComponentName(document, component);
                          if (name.empty() || (own == component_name && (name == own || FindMember(document, component, name.substr(own.size() + 1)) != nullptr))) {
                              WriteComponent(json, document, component);
                              const MemberDescription* description = document.GetScene().FindDescription(own);
                              result.message += (result.message.empty() ? "" : "\n") + own + (description != nullptr ? "  -  " + description->text : "");
                              if (!name.empty()) {
                                  for (const std::string& line : document.GetScene().GetDefaultLines(component)) {
                                      const MemberDescription* member = document.GetScene().FindDescription(line.substr(0, line.find(' ')));
                                      result.message += "\n  " + line + (member != nullptr ? "  -  " + member->text : "");
                                  }
                              }
                              found = true;
                          }
                      }
                      json.EndArray().EndObject();
                      result.data = json.GetText();
                      if (!found) {
                          std::vector<std::string> names = ComponentNames(document);
                          for (const Command& command : commands.GetCommands()) {
                              names.push_back(command.name);
                          }
                          result.message.clear();
                          result.data.clear();
                          result.Fail("nothing named \"" + name + "\"", names);
                          result.error.argument = "name";
                      }
                  }});
    commands.Add({"level.text", "Level as text", "The whole level as its file would hold it.", CommandKind::Query, {}, "", [&document](CommandCall&, CommandResult& result) {
                      result.message = document.GetText();
                      result.data = JsonText(document.GetText());
                  }});
    commands.Add({"level.set_text", "Replace level", "Replaces the whole level by another text, as one step.", CommandKind::Change,
                  {Argument("text", "text", "the level as its file holds it", true)}, "", [&document](CommandCall& call, CommandResult& result) {
                      std::string error;
                      if (!document.ReplaceText(call.Get("text"), error)) {
                          result.Fail(error);
                          result.error.argument = "text";
                          const size_t at = error.find("line ");
                          result.error.line = at == std::string::npos ? 0 : std::atoi(error.c_str() + at + 5);
                      }
                  }});
    AddEntityCommands(commands);
    AddPrefabCommands(commands);
    AddQuestionCommands(commands);
    AddObjectCommands(commands);
    AddSelectionCommands(commands);
    AddHistoryCommands(commands, series_number);
    AddLandCommands(commands);
}

} // namespace poligon
