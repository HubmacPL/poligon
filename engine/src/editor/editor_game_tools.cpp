// Tools for what a game does with a level: the navigation mesh, the keys, the profiler.
#include "editor_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "json_writer.h"
#include "poligon/assets/assets.h"
#include "poligon/core/input.h"
#include "poligon/world/navigation.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;
using R = CommandResult;
using Clock = std::chrono::steady_clock;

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

double Milliseconds(Clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

// A box's triangles in the world.
void AddBox(std::vector<glm::dvec3>& triangles, const WorldTransform& place, const glm::vec3& half) {
    glm::dvec3 corners[8];
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 local((i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z);
        corners[i] = place.position + glm::dvec3(place.rotation * local);
    }
    for (const int i : {2, 6, 7, 2, 7, 3, 0, 1, 5, 0, 5, 4, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 4, 5, 7, 4, 7, 6, 0, 2, 3, 0, 3, 1}) {
        triangles.push_back(corners[i]);
    }
}

void AddModel(std::vector<glm::dvec3>& triangles, const LoadedModel& model, const glm::dvec3& position, const glm::quat& rotation, const glm::vec3& scale) {
    for (const ModelInstance& instance : model.model.instances) {
        const ModelMesh& mesh = model.model.meshes[static_cast<size_t>(instance.mesh_index)];
        for (const std::uint32_t index : mesh.indices) {
            const glm::vec3 local(instance.transform * glm::vec4(mesh.vertices[index].position, 1.0f));
            triangles.push_back(position + glm::dvec3(rotation * (scale * local)));
        }
    }
}

// One action's lines in a bindings' text.
struct ActionBindings {
    std::string action;
    std::vector<std::string> lines;
};

std::vector<ActionBindings> ReadActions(const std::string& text) {
    std::vector<ActionBindings> actions;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) {
        if (line.compare(0, 7, "action ") == 0) {
            actions.push_back({line.substr(7), {}});
        } else if (!actions.empty() && !line.empty()) {
            actions.back().lines.push_back(line);
        }
    }
    return actions;
}

std::string WriteActions(const std::vector<ActionBindings>& actions) {
    std::string text = "poligon-bindings 1\n";
    for (const ActionBindings& action : actions) {
        text += "action " + action.action + "\n";
        for (const std::string& line : action.lines) {
            text += line + "\n";
        }
    }
    return text;
}

} // namespace

// --- The navigation mesh ---

void EditorApp::LoadNavMeshOfLevel() {
    const Level& level = document_.GetLevel();
    document_.GetScene().SetNavMesh(nullptr);
    if (level.nav_mesh.empty() || document_.GetPath().empty()) {
        return;
    }
    auto mesh = std::make_shared<NavMesh>();
    std::string error;
    if (LoadNavMesh((fs::path(document_.GetPath()).parent_path() / level.nav_mesh).lexically_normal().string(), *mesh, error)) {
        document_.GetScene().SetNavMesh(mesh);
    } else {
        Say(error, true);
    }
}

bool EditorApp::BuildLevelNavMesh(const NavMeshSettings& settings, const glm::dvec3* area_low, const glm::dvec3* area_high, NavMesh& mesh, std::string& error) {
    // What stands still: the static bodies' shapes, things put by hand, and the land.
    struct Solid {
        std::vector<glm::dvec3> triangles;
        glm::dvec3 low{0.0};
        glm::dvec3 high{0.0};
    };
    std::vector<Solid> solids;
    const auto add = [&](std::vector<glm::dvec3> triangles) {
        if (triangles.empty()) {
            return;
        }
        Solid solid;
        solid.low = solid.high = triangles[0];
        for (const glm::dvec3& corner : triangles) {
            solid.low = glm::min(solid.low, corner);
            solid.high = glm::max(solid.high, corner);
        }
        solid.triangles = std::move(triangles);
        solids.push_back(std::move(solid));
    };
    Scene& scene = document_.GetScene();
    for (const flecs::entity entity : scene.ListEntities(true)) {
        const RigidBody* body = entity.try_get<RigidBody>();
        const Collider* collider = entity.try_get<Collider>();
        if (body == nullptr || collider == nullptr || body->kind != RigidBodyKind::Static) {
            continue;
        }
        const WorldTransform place = document_.GetWorldTransform(entity);
        const glm::vec3 scale = glm::abs(place.scale);
        const float across = std::max(scale.x, scale.z);
        std::vector<glm::dvec3> triangles;
        switch (collider->shape) {
        case ColliderShape::Box:
            AddBox(triangles, place, collider->half_size * scale);
            break;
        case ColliderShape::Sphere:
            AddBox(triangles, place, glm::vec3(collider->radius * std::max(across, scale.y)));
            break;
        case ColliderShape::Capsule:
            AddBox(triangles, place, {collider->radius * across, collider->half_height * scale.y + collider->radius * across, collider->radius * across});
            break;
        case ColliderShape::Cylinder:
            AddBox(triangles, place, {collider->radius * across, collider->half_height * scale.y, collider->radius * across});
            break;
        case ColliderShape::Mesh:
            if (const LoadedModel* model = scene.GetModel(entity)) {
                AddModel(triangles, *model, place.position, place.rotation, place.scale);
            }
            break;
        }
        add(std::move(triangles));
    }
    for (size_t i = 0; i < document_.GetLevel().objects.size(); ++i) {
        const LoadedModel* model = assets_ != nullptr ? assets_->FindModel(document_.GetLevel().objects[i].asset) : nullptr;
        if (model != nullptr) {
            const Transform place = document_.GetObjectTransform(static_cast<int>(i));
            std::vector<glm::dvec3> triangles;
            AddModel(triangles, *model, place.position, place.rotation, place.scale);
            add(std::move(triangles));
        }
    }
    LevelLand* land = land_.GetLand();
    glm::dvec3 low(1.0e30);
    glm::dvec3 high(-1.0e30);
    for (const Solid& solid : solids) {
        low = glm::min(low, solid.low);
        high = glm::max(high, solid.high);
    }
    if (land != nullptr) {
        const glm::dvec3 origin = land->GetInfo().world_origin;
        low = glm::min(low, glm::dvec3(origin.x, 1.0e30, origin.z));
        high = glm::max(high, glm::dvec3(origin.x + static_cast<double>(land->GetInfo().size_x), -1.0e30, origin.z + static_cast<double>(land->GetInfo().size_z)));
    }
    if (area_low != nullptr) {
        low.x = area_low->x;
        low.z = area_low->z;
        high.x = area_high->x;
        high.z = area_high->z;
    }
    const double step = std::max(0.5, static_cast<double>(settings.cell_size) * 2.0);
    if (land != nullptr) {
        // Heights over the area, coarsely: for the box the mesh lies in.
        for (int i = 0; i <= 64; ++i) {
            for (int k = 0; k <= 64; ++k) {
                const double height = land->GetHeight(low.x + (high.x - low.x) * i / 64.0, low.z + (high.z - low.z) * k / 64.0);
                low.y = std::min(low.y, height - 20.0);
                high.y = std::max(high.y, height + 20.0);
            }
        }
    }
    const auto get_triangles = [&](const glm::dvec3& box_low, const glm::dvec3& box_high, std::vector<glm::dvec3>& triangles) {
        for (const Solid& solid : solids) {
            if (solid.low.x > box_high.x || solid.high.x < box_low.x || solid.low.z > box_high.z || solid.high.z < box_low.z) {
                continue;
            }
            for (size_t i = 0; i < solid.triangles.size(); i += 3) {
                const glm::dvec3 a = glm::min(solid.triangles[i], glm::min(solid.triangles[i + 1], solid.triangles[i + 2]));
                const glm::dvec3 b = glm::max(solid.triangles[i], glm::max(solid.triangles[i + 1], solid.triangles[i + 2]));
                if (a.x <= box_high.x && b.x >= box_low.x && a.z <= box_high.z && b.z >= box_low.z) {
                    triangles.insert(triangles.end(), solid.triangles.begin() + static_cast<std::ptrdiff_t>(i), solid.triangles.begin() + static_cast<std::ptrdiff_t>(i) + 3);
                }
            }
        }
        if (land == nullptr) {
            return;
        }
        // The land as a grid; nothing where the water is too deep to wade.
        const double size_x = static_cast<double>(land->GetInfo().size_x);
        const double size_z = static_cast<double>(land->GetInfo().size_z);
        const glm::dvec3 origin = land->GetInfo().world_origin;
        const int x0 = static_cast<int>(std::floor(std::max(box_low.x - origin.x, 0.0) / step));
        const int z0 = static_cast<int>(std::floor(std::max(box_low.z - origin.z, 0.0) / step));
        const int x1 = static_cast<int>(std::ceil(std::min(box_high.x - origin.x, size_x) / step));
        const int z1 = static_cast<int>(std::ceil(std::min(box_high.z - origin.z, size_z) / step));
        if (x1 <= x0 || z1 <= z0) {
            return;
        }
        const int columns = x1 - x0 + 1;
        std::vector<glm::dvec3> points;
        std::vector<char> wet;
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                const double px = origin.x + std::min(x * step, size_x);
                const double pz = origin.z + std::min(z * step, size_z);
                points.emplace_back(px, land->GetHeight(px, pz), pz);
                wet.push_back(land->GetWaterDepth(px, pz) > 0.7f ? 1 : 0);
            }
        }
        for (int z = 0; z < z1 - z0; ++z) {
            for (int x = 0; x < x1 - x0; ++x) {
                const size_t a = static_cast<size_t>(z) * static_cast<size_t>(columns) + static_cast<size_t>(x);
                const size_t b = a + 1;
                const size_t c = a + static_cast<size_t>(columns);
                const size_t d = c + 1;
                if (wet[a] != 0 || wet[b] != 0 || wet[c] != 0 || wet[d] != 0) {
                    continue;
                }
                for (const size_t corner : {a, c, b, b, c, d}) {
                    triangles.push_back(points[corner]);
                }
            }
        }
    };
    return BuildNavMesh(settings, low, high, get_triangles, mesh, error);
}

// --- The keys ---

// The game's actions with its own bindings, then those of the project's file.
bool EditorApp::ReadGameInput(Input& input, CommandResult& result) {
    if (module_ == nullptr) {
        result.Fail(project_.module.empty() ? "the project has no module whose actions could be read" : "the game's code is not built (build.run)");
        return false;
    }
    Application* game = module_->Get().make_application();
    game->OnSetUpInput(input);
    module_->Get().destroy_application(game);
    std::ifstream file(project_.GetPath(project_.bindings), std::ios::binary);
    if (file) {
        std::ostringstream stream;
        stream << file.rdbuf();
        std::string error;
        if (!input.ReadBindings(stream.str(), error)) {
            result.Fail(project_.bindings + ": " + error);
            result.error.file = project_.GetPath(project_.bindings);
            return false;
        }
    }
    return true;
}

// --- The profiler ---

// The systems' times since the last call, in milliseconds a tick.
std::vector<std::pair<std::string, double>> EditorApp::TakeSystemTimes(int ticks) {
    std::vector<std::pair<std::string, double>> times;
    if (session_ == nullptr) {
        return times;
    }
    flecs::world& world = session_->GetWorld();
    world.query_builder().with(flecs::System).build().each([&](flecs::entity system) {
        const ecs_system_t* data = ecs_system_get(world.c_ptr(), system.id());
        if (data == nullptr) {
            return;
        }
        const double total = static_cast<double>(data->time_spent);
        double& before = system_times_[system.id()];
        const double spent = total - before;
        before = total;
        if (spent > 0.0) {
            times.emplace_back(system.name().c_str(), spent * 1000.0 / std::max(ticks, 1));
        }
    });
    std::sort(times.begin(), times.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return times;
}

void EditorApp::AddGameToolCommands() {
    commands_.Add({"nav.build", "Build navigation mesh", "Builds where characters can walk on the level, from its static bodies, things put by hand and its land, into LEVEL.navmesh, which the level then names.",
                   CommandKind::Change,
                   {Argument("radius", "number", "the walker's, meters", false, "0.4"), Argument("height", "number", "meters", false, "1.8"), Argument("climb", "number", "the highest step, meters", false, "0.4"),
                    Argument("slope", "number", "the steepest ground, degrees", false, "45"), Argument("cell", "number", "the grid it is measured with, meters", false, "0.25"),
                    Argument("low", "position", "only from here (x and z count)", false, "everything"), Argument("high", "position", "to here", false, "everything")},
                   "", [this](CommandCall& call, R& result) {
                       if (document_.GetPath().empty() || document_.IsPrefab()) {
                           result.Fail("the level has no file yet", {"level.save_as"});
                           return;
                       }
                       if (call.Has("low") != call.Has("high")) {
                           result.Fail("low and high go together");
                           return;
                       }
                       NavMeshSettings settings;
                       settings.agent_radius = static_cast<float>(call.GetNumber("radius", 0.4));
                       settings.agent_height = static_cast<float>(call.GetNumber("height", 1.8));
                       settings.agent_climb = static_cast<float>(call.GetNumber("climb", 0.4));
                       settings.agent_slope_degrees = static_cast<float>(call.GetNumber("slope", 45.0));
                       settings.cell_size = static_cast<float>(call.GetNumber("cell", 0.25));
                       settings.cell_height = settings.cell_size * 0.6f;
                       glm::dvec3 low(0.0);
                       glm::dvec3 high(0.0);
                       std::istringstream(call.Get("low")) >> low.x >> low.y >> low.z;
                       std::istringstream(call.Get("high")) >> high.x >> high.y >> high.z;
                       auto mesh = std::make_shared<NavMesh>();
                       std::string error;
                       const Clock::time_point start = Clock::now();
                       if (!BuildLevelNavMesh(settings, call.Has("low") ? &low : nullptr, &high, *mesh, error)) {
                           result.Fail(error);
                           return;
                       }
                       const fs::path path = fs::path(document_.GetPath()).replace_extension(".navmesh");
                       if (!SaveNavMesh(path.string(), *mesh)) {
                           result.Fail("cannot write " + path.string());
                           return;
                       }
                       document_.GetLevel().nav_mesh = path.filename().string();
                       document_.GetScene().SetNavMesh(mesh);
                       marks_.navmesh = true;
                       char text[160];
                       std::snprintf(text, sizeof(text), "%d polygons in %.1f s", mesh->GetPolygonCount(), Milliseconds(Clock::now() - start) / 1000.0);
                       result.message = text;
                       result.data = JsonWriter().BeginObject().Key("polygons").Integer(mesh->GetPolygonCount()).Key("path").Text(path.string()).EndObject().GetText();
                   }});
    commands_.Add({"nav.path", "Way", "The way on the navigation mesh from one place to another.", CommandKind::Query,
                   {Argument("from", "position", "meters", true), Argument("to", "position", "meters", true)}, "", [this](CommandCall& call, R& result) {
                       const NavMesh* mesh = document_.GetScene().GetNavMesh();
                       if (mesh == nullptr) {
                           result.Fail("the level has no navigation mesh", {"nav.build"});
                           return;
                       }
                       glm::dvec3 from(0.0);
                       glm::dvec3 to(0.0);
                       std::istringstream(call.Get("from")) >> from.x >> from.y >> from.z;
                       std::istringstream(call.Get("to")) >> to.x >> to.y >> to.z;
                       std::vector<glm::dvec3> corners;
                       const bool whole = mesh->FindPath(from, to, corners);
                       double length = 0.0;
                       JsonWriter json;
                       json.BeginObject().Key("reachable").Bool(whole).Key("corners").BeginArray();
                       glm::dvec3 before = from;
                       for (const glm::dvec3& corner : corners) {
                           json.BeginArray().Number(corner.x).Number(corner.y).Number(corner.z).EndArray();
                           length += glm::length(corner - before);
                           before = corner;
                       }
                       result.data = json.EndArray().Key("length").Number(length).EndObject().GetText();
                       char text[80];
                       std::snprintf(text, sizeof(text), whole ? "%.1f m, %d corners" : "no whole way; as near as can be: %.1f m, %d corners", length, static_cast<int>(corners.size()));
                       result.message = text;
                   }});

    commands_.Add({"keys.devices", "Controllers", "The gamepads and joysticks connected now, by slot, with a joystick's model (guid), name, axes, buttons and hats.",
                   CommandKind::Query, {}, "", [](CommandCall&, R& result) {
                       const InputDeviceState state = ReadInputDevices();
                       JsonWriter json;
                       json.BeginObject().Key("gamepads").BeginArray();
                       for (int slot = 0; slot < kMaxGamepads; ++slot) {
                           if (state.gamepads[slot].connected) {
                               json.BeginObject().Key("slot").Integer(slot).EndObject();
                               result.message += "gamepad " + std::to_string(slot) + "\n";
                           }
                       }
                       json.EndArray().Key("joysticks").BeginArray();
                       for (int slot = 0; slot < kMaxJoysticks; ++slot) {
                           const JoystickState& stick = state.joysticks[slot];
                           if (!stick.connected) {
                               continue;
                           }
                           json.BeginObject().Key("slot").Integer(slot).Key("name").Text(stick.name).Key("guid").Text(stick.guid);
                           json.Key("axes").Integer(stick.axis_count).Key("buttons").Integer(stick.button_count).Key("hats").Integer(stick.hat_count).EndObject();
                           result.message += "joystick " + std::to_string(slot) + ": " + stick.name + " (" + stick.guid + "), " + std::to_string(stick.axis_count) +
                                             " axes, " + std::to_string(stick.button_count) + " buttons, " + std::to_string(stick.hat_count) + " hats\n";
                       }
                       result.data = json.EndArray().EndObject().GetText();
                       if (result.message.empty()) {
                           result.message = "no gamepad or joystick";
                       }
                   }});

    const CommandParameter action = Argument("action", "text", "the action's name", true);
    commands_.Add({"keys.list", "Keys", "The game's actions with the keys, buttons and mouse motions bound to them.", CommandKind::Query, {}, "", [this](CommandCall&, R& result) {
                       Input input;
                       if (!ReadGameInput(input, result)) {
                           return;
                       }
                       JsonWriter json;
                       json.BeginArray();
                       for (const ActionBindings& one : ReadActions(input.WriteBindings())) {
                           json.BeginObject().Key("action").Text(one.action).Key("bindings").Texts(one.lines).EndObject();
                           result.message += (result.message.empty() ? "" : "\n") + one.action + ":";
                           for (const std::string& line : one.lines) {
                               result.message += " " + line + ";";
                           }
                       }
                       result.data = json.EndArray().GetText();
                   }});
    const auto change = [this](const CommandCall& call, R& result, const std::function<bool(ActionBindings&)>& what) {
        Input input;
        if (!ReadGameInput(input, result)) {
            return;
        }
        std::vector<ActionBindings> actions = ReadActions(input.WriteBindings());
        std::vector<std::string> names;
        for (ActionBindings& one : actions) {
            names.push_back(one.action);
            if (one.action != call.Get("action")) {
                continue;
            }
            if (!what(one)) {
                return;
            }
            const std::string text = WriteActions(actions);
            std::string error;
            if (!input.ReadBindings(text, error)) {
                result.Fail(error.substr(error.find(": ") == std::string::npos ? 0 : error.find(": ") + 2));
                result.error.argument = "key";
                return;
            }
            std::ofstream file(project_.GetPath(project_.bindings), std::ios::binary);
            file << text;
            file.flush();
            if (!file) {
                result.Fail("cannot write " + project_.GetPath(project_.bindings));
                return;
            }
            result.message = "saved " + project_.bindings + " (a running game reads it when it is started again)";
            return;
        }
        result.Fail("the game has no action \"" + call.Get("action") + "\"", names);
        result.error.argument = "action";
    };
    commands_.Add({"keys.bind", "Bind key",
                   "Binds a key (W, Space, LeftShift), mouse:Left, mouse:Right, mouse:Middle, mouse_x, mouse_y, a gamepad's button (gamepad:South) or axis "
                   "(gamepad_axis:LeftX), or a joystick's button (joystick:3), axis (joystick_axis:2) or hat (joystick_hat:0:Up) to an action, in the project's bindings file.",
                   CommandKind::File,
                   {action, Argument("key", "text", "what is bound", true), Argument("value", "number", "what it adds to the action while held; of a motion, times the pixels; of an axis, times its position", false, "1"),
                    Argument("only", "bool", "1: in place of what was bound", false, "0"),
                    Argument("device", "number", "a gamepad's or joystick's slot, 0 to 3 (keys.devices lists them)", false, "any"),
                    Argument("joystick", "text", "a joystick's model: its guid as keys.devices gives it", false, "any"),
                    Argument("dead_zone", "number", "of an axis: what is nearer the middle counts as 0 (0 to below 1)", false, "0.15 for a stick, 0.05 for a trigger, 0 for a joystick")},
                   "", [change](CommandCall& call, R& result) {
                       const std::string key = call.Get("key");
                       char value[40];
                       std::snprintf(value, sizeof(value), "%.9g", call.GetNumber("value", 1.0));
                       const auto after = [&](const char* prefix) {
                           const size_t length = std::strlen(prefix);
                           return key.compare(0, length, prefix) == 0 ? key.substr(length) : std::string();
                       };
                       std::string line;
                       if (key == "mouse_x" || key == "mouse_y") {
                           line = key + " " + value;
                       } else if (!after("mouse:").empty()) {
                           line = "mouse_button " + after("mouse:") + " " + value;
                       } else if (!after("gamepad:").empty()) {
                           line = "gamepad_button " + after("gamepad:") + " " + value;
                       } else if (!after("gamepad_axis:").empty()) {
                           line = "gamepad_axis " + after("gamepad_axis:") + " " + value;
                       } else if (!after("joystick:").empty()) {
                           line = "joystick_button " + after("joystick:") + " " + value;
                       } else if (!after("joystick_axis:").empty()) {
                           line = "joystick_axis " + after("joystick_axis:") + " " + value;
                       } else if (!after("joystick_hat:").empty()) {
                           std::string hat = after("joystick_hat:");
                           std::replace(hat.begin(), hat.end(), ':', ' ');
                           line = "joystick_hat " + hat + " " + value;
                       } else {
                           line = "key " + key + " " + value;
                       }
                       for (const char* option : {"device", "joystick", "dead_zone"}) {
                           if (call.Has(option)) {
                               line += std::string(" ") + option + "=" + call.Get(option);
                           }
                       }
                       change(call, result, [&](ActionBindings& bindings) {
                           if (call.GetBool("only")) {
                               bindings.lines.clear();
                           }
                           if (std::find(bindings.lines.begin(), bindings.lines.end(), line) == bindings.lines.end()) {
                               bindings.lines.push_back(line);
                           }
                           return true;
                       });
                   }});
    commands_.Add({"keys.unbind", "Take binding away", "Takes one binding of an action away, or all of them.", CommandKind::File, {action, Argument("binding", "text", "as keys.list gives it", false, "all")}, "",
                   [change](CommandCall& call, R& result) {
                       change(call, result, [&](ActionBindings& bindings) {
                           if (!call.Has("binding")) {
                               bindings.lines.clear();
                               return true;
                           }
                           const auto found = std::find(bindings.lines.begin(), bindings.lines.end(), call.Get("binding"));
                           if (found == bindings.lines.end()) {
                               result.Fail("it is not bound so", bindings.lines);
                               result.error.argument = "binding";
                               return false;
                           }
                           bindings.lines.erase(found);
                           return true;
                       });
                   }});
    commands_.Add({"keys.reset", "The game's own keys", "Deletes the project's bindings file: the game's own bindings count again.", CommandKind::File, {}, "", [this](CommandCall&, R& result) {
                       std::error_code ec;
                       if (project_.path.empty() || !fs::remove(project_.GetPath(project_.bindings), ec)) {
                           result.Fail("there is no bindings file");
                       }
                   }});

    commands_.Add({"profile.run", "Measure", "Draws frames (and runs ticks of the game that is running) and tells what they cost the processor: milliseconds, the systems, what was drawn.", CommandKind::Query,
                   {Argument("frames", "integer", "how many", false, "30"), Argument("width", "integer", "pixels", false, "1280"), Argument("height", "integer", "pixels", false, "720")}, "",
                   [this](CommandCall& call, R& result) {
                       if (renderer_.IsInFrame()) {
                           result.Fail("a frame is being drawn: from the window there is the Profiler window");
                           return;
                       }
                       const int frames = std::clamp(static_cast<int>(call.GetNumber("frames", 30)), 1, 10000);
                       const int width = std::clamp(static_cast<int>(call.GetNumber("width", 1280)), 16, 8192);
                       const int height = std::clamp(static_cast<int>(call.GetNumber("height", 720)), 16, 8192);
                       if (picture_target_.id == 0) {
                           picture_target_ = renderer_.CreateRenderTarget(width, height);
                       }
                       renderer_.ResizeRenderTarget(picture_target_, width, height);
                       if (session_ != nullptr) {
                           ecs_measure_system_time(session_->GetWorld().c_ptr(), true);
                           TakeSystemTimes(1);
                       }
                       double frame_sum = 0.0;
                       double frame_most = 0.0;
                       double tick_sum = 0.0;
                       double tick_most = 0.0;
                       document_.UpdateWorldTransforms();
                       const Camera camera = GetViewCamera();
                       const Clock::time_point all = Clock::now();
                       for (int i = 0; i < frames; ++i) {
                           if (session_ != nullptr) {
                               const Clock::time_point start = Clock::now();
                               session_->Tick();
                               tick_sum += Milliseconds(Clock::now() - start);
                               tick_most = std::max(tick_most, Milliseconds(Clock::now() - start));
                           }
                           const Clock::time_point start = Clock::now();
                           if (!DrawPlay(camera, picture_target_)) {
                               DrawScene(camera, picture_target_, false);
                           }
                           frame_sum += Milliseconds(Clock::now() - start);
                           frame_most = std::max(frame_most, Milliseconds(Clock::now() - start));
                       }
                       // With the last picture read back the card has done it all.
                       Image picture;
                       renderer_.CaptureRenderTarget(picture_target_, picture);
                       const double whole = Milliseconds(Clock::now() - all) / frames;
                       const FrameStats stats = renderer_.GetFrameStats();
                       JsonWriter json;
                       json.BeginObject().Key("frames").Integer(frames).Key("frame_ms").Number(frame_sum / frames).Key("frame_most_ms").Number(frame_most).Key("whole_ms").Number(whole);
                       json.Key("meshes_drawn").Integer(stats.meshes_drawn).Key("instances_drawn").Integer(stats.instances_drawn).Key("shadow_draws").Integer(stats.shadow_draws);
                       json.Key("lights").Integer(stats.lights_drawn).Key("texture_megabytes").Number(static_cast<double>(stats.texture_bytes) / 1.0e6);
                       json.Key("buffer_megabytes").Number(static_cast<double>(stats.buffer_bytes) / 1.0e6);
                       char text[200];
                       std::snprintf(text, sizeof(text), "%.2f ms a frame with the card (%.2f ms of the processor, at most %.2f)", whole, frame_sum / frames, frame_most);
                       result.message = text;
                       if (session_ != nullptr) {
                           json.Key("tick_ms").Number(tick_sum / frames).Key("tick_most_ms").Number(tick_most).Key("systems").BeginArray();
                           std::snprintf(text, sizeof(text), "\n%.3f ms a tick (at most %.3f)", tick_sum / frames, tick_most);
                           result.message += text;
                           for (const auto& [name, milliseconds] : TakeSystemTimes(frames)) {
                               json.BeginObject().Key("name").Text(name).Key("ms").Number(milliseconds).EndObject();
                               std::snprintf(text, sizeof(text), "\n  %.4f ms  ", milliseconds);
                               result.message += text + name;
                           }
                           json.EndArray();
                       }
                       result.data = json.EndObject().GetText();
                   }});
}

// --- The windows ---

void EditorApp::KeysWindow() {
    Input input;
    CommandResult read;
    if (!ReadGameInput(input, read)) {
        ImGui::TextWrapped("%s", read.error.reason.c_str());
        return;
    }
    ui_.SmallButton("keys.reset");
    const InputDeviceState devices = ReadInputDevices();  // only shown
    for (int slot = 0; slot < kMaxGamepads; ++slot) {
        if (devices.gamepads[slot].connected) {
            ImGui::TextDisabled("gamepad %d", slot);
        }
    }
    for (int slot = 0; slot < kMaxJoysticks; ++slot) {
        if (devices.joysticks[slot].connected) {
            ImGui::TextDisabled("joystick %d: %s", slot, devices.joysticks[slot].name);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s, %d axes, %d buttons, %d hats", devices.joysticks[slot].guid, devices.joysticks[slot].axis_count,
                                  devices.joysticks[slot].button_count, devices.joysticks[slot].hat_count);
            }
        }
    }
    for (const ActionBindings& one : ReadActions(input.WriteBindings())) {
        ImGui::SeparatorText(one.action.c_str());
        ImGui::PushID(one.action.c_str());
        for (const std::string& line : one.lines) {
            ImGui::PushID(line.c_str());
            ImGui::TextUnformatted(line.c_str());
            ImGui::SameLine();
            ui_.SmallButton("keys.unbind", {{"action", one.action}, {"binding", line}}, "x");
            ImGui::PopID();
        }
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::BeginCombo("##bind", "bind...")) {
            for (const char* button : {"mouse:Left", "mouse:Right", "mouse:Middle", "mouse_x", "mouse_y"}) {
                ui_.Selectable("keys.bind", {{"action", one.action}, {"key", button}}, button, false);
            }
            for (int key = 0; key < static_cast<int>(Key::Count); ++key) {
                const char* name = GetKeyName(static_cast<Key>(key));
                ui_.Selectable("keys.bind", {{"action", one.action}, {"key", name}}, name, false);
            }
            std::vector<std::string> controls;
            for (int button = 0; button < static_cast<int>(GamepadButton::Count); ++button) {
                controls.push_back(std::string("gamepad:") + GetGamepadButtonName(static_cast<GamepadButton>(button)));
            }
            for (int axis = 0; axis < static_cast<int>(GamepadAxis::Count); ++axis) {
                controls.push_back(std::string("gamepad_axis:") + GetGamepadAxisName(static_cast<GamepadAxis>(axis)));
            }
            for (int axis = 0; axis < kMaxJoystickAxes; ++axis) {
                controls.push_back("joystick_axis:" + std::to_string(axis));
            }
            for (int direction = 0; direction < static_cast<int>(HatDirection::Count); ++direction) {
                controls.push_back(std::string("joystick_hat:0:") + GetHatDirectionName(static_cast<HatDirection>(direction)));
            }
            for (int button = 0; button < kMaxJoystickButtons; ++button) {
                controls.push_back("joystick:" + std::to_string(button));
            }
            for (const std::string& control : controls) {
                ui_.Selectable("keys.bind", {{"action", one.action}, {"key", control}}, control.c_str(), false);
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ui_.SmallButton("keys.bind", {{"action", one.action}}, "with a value...");
        ImGui::PopID();
    }
}

void EditorApp::ProfilerWindow() {
    // This window's own pictures: whole frames as they go by.
    profile_frames_.push_back(ImGui::GetIO().DeltaTime * 1000.0f);
    if (profile_frames_.size() > 240) {
        profile_frames_.erase(profile_frames_.begin());
    }
    float sum = 0.0f;
    float most = 0.0f;
    for (const float milliseconds : profile_frames_) {
        sum += milliseconds;
        most = std::max(most, milliseconds);
    }
    const FrameStats stats = renderer_.GetFrameStats();
    ImGui::Text("frame %.2f ms (at most %.2f), %.0f a second", static_cast<double>(sum) / static_cast<double>(profile_frames_.size()), static_cast<double>(most),
                1000.0 * static_cast<double>(profile_frames_.size()) / std::max(1.0e-3, static_cast<double>(sum)));
    ImGui::PlotLines("##frames", profile_frames_.data(), static_cast<int>(profile_frames_.size()), 0, nullptr, 0.0f, std::max(33.4f, most), ImVec2(-1.0f, 70.0f));
    ImGui::Text("processor %.2f ms, waiting for the card %.2f ms", static_cast<double>(stats.cpu_milliseconds), static_cast<double>(stats.wait_milliseconds));
    ImGui::Text("meshes %d of %d, instances %d of %d, shadow draws %d", stats.meshes_drawn, stats.meshes_submitted, stats.instances_drawn, stats.instances_submitted, stats.shadow_draws);
    ImGui::Text("lights %d, textures %.0f MB, buffers %.0f MB", stats.lights_drawn, static_cast<double>(stats.texture_bytes) / 1.0e6, static_cast<double>(stats.buffer_bytes) / 1.0e6);
    if (session_ == nullptr) {
        ImGui::TextDisabled("F5: the game's ticks and systems are shown while it runs.");
        return;
    }
    ecs_measure_system_time(session_->GetWorld().c_ptr(), true);
    const std::int64_t tick = session_->GetTickCount();
    if (tick - profile_tick_ >= 30 || tick < profile_tick_) {
        profile_systems_ = TakeSystemTimes(static_cast<int>(std::max<std::int64_t>(tick - profile_tick_, 1)));
        profile_tick_ = tick;
    }
    ImGui::SeparatorText("Systems, ms a tick");
    for (const auto& [name, milliseconds] : profile_systems_) {
        ImGui::Text("%.4f  %s", milliseconds, name.c_str());
    }
}

} // namespace poligon
